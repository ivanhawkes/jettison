#include "Ground.h"
#include "Vehicles.h"

#include <doctest/doctest.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include <jettison/host/Session.h>
#include <jettison/physics/Components.h>
#include <jettison/physics/Flight.h>
#include <jettison/sample/GroundGame.h>
#include <jettison/sim/Authored.h>
#include <jettison/sim/SimWorld.h>
#include <jettison/sim/Snapshot.h>

using namespace Jettison;

namespace
{
constexpr double kStep = 1.0 / 60.0;


// The sample's world as a server has it, with no shell.
struct Ground
{
	std::unique_ptr<Host::Session> session{std::make_unique<Host::Session>(
	    Host::Options{{{"base", JETTISON_GROUND_COOKED}}, kStep, 1},
	    std::make_unique<Sample::GroundWorld>())};
	Sim::SimWorld &world{session->World()};
	Sim::AuthoredThings &things{
	    dynamic_cast<Sim::AuthoredThings &>(*world.FindService(Sim::AuthoredThings::kServiceName))};


	entt::entity Find(std::string_view step) const
	{
		return things.Find(Sample::kLevel, step);
	}


	const Sim::Transform &At(entt::entity entity) const
	{
		return world.Registry().get<Sim::Transform>(entity);
	}


	void Run(int steps)
	{
		for (int step = 0; step < steps; ++step)
			world.Step();
	}
};
} // namespace


TEST_CASE("Ground: a save from before the walker's steps were changed has them as they are now")
{
	// The level as it was: its first step a metre along, no ramp, and a block since taken away.
	Ground before;
	const std::vector<Sim::AuthoredThing> now = Sample::WalkerSteps();
	std::vector<Sim::AuthoredThing> old = now;
	const auto moved = std::ranges::find(old, "step-1", &Sim::AuthoredThing::name);
	REQUIRE(moved != old.end());
	moved->make = [make = moved->make](entt::registry &registry, entt::entity entity)
	{
		make(registry, entity);
		registry.get<Sim::Transform>(entity).position.x += 1.0;
	};
	Sim::AuthoredThing block = *moved;
	block.name = "block";
	old.push_back(block);
	std::erase_if(old, [](const Sim::AuthoredThing &step) { return step.name == "ramp"; });
	before.things.Reconcile(Sample::kLevel, old);

	// Played: the rover driven off and stopped, and the landing destroyed.
	const entt::entity rover = Sample::FindRover(before.world.Registry());
	Physics::FlightControls ahead;
	ahead.linear.z = -1.0f;
	before.world.Commands().Push(Physics::SetFlightControls{{}, rover, ahead});
	before.Run(120);
	before.world.Commands().Push(Physics::SetFlightControls{{}, rover, {}});
	before.Run(240);
	before.world.Registry().destroy(before.Find("landing"));
	before.Run(1);
	const std::vector<std::byte> save = before.world.Save();
	const glm::dvec3 left = before.At(rover).position;
	REQUIRE(left.z < -5.0);

	const Ground fresh;
	std::vector<std::uint64_t> loads;
	std::vector<std::uint64_t> steps;
	for (int load = 0; load < 2; ++load)
	{
		Ground after;
		after.world.Load(save);
		REQUIRE(after.At(after.Find("step-1")).position.x == doctest::Approx(4.0));
		Sample::MendGround(after.world);
		loads.push_back(after.world.StateHash());
		CHECK(after.At(rover).position == left);
		after.Run(60);
		for (const std::string_view step : {"step-1", "step-2", "ramp"})
		{
			CAPTURE(step);
			REQUIRE(after.Find(step) != entt::null);
			CHECK(after.At(after.Find(step)).position == fresh.At(fresh.Find(step)).position);
		}
		CHECK(after.Find("block") == entt::null);
		CHECK(after.Find("landing") == entt::null);
		CHECK(after.things.Destroyed(Sample::kLevel) == std::vector<std::string>{"landing"});
		CHECK(glm::distance(after.At(rover).position, left) < 1.0e-3);
		steps.push_back(after.world.StateHash());

		// Once mended, there is nothing left to mend.
		Sample::MendGround(after.world);
		CHECK(after.world.StateHash() == steps.back());
	}
	CHECK(loads[0] == loads[1]);
	CHECK(steps[0] == steps[1]);
}
