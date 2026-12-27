#include "Ground.h"
#include "Jointed.h"
#include "Vehicles.h"

#include <doctest/doctest.h>
#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <memory>
#include <span>
#include <vector>

#include <jettison/core/Hash.h>
#include <jettison/host/Session.h>
#include <jettison/physics/Components.h>
#include <jettison/physics/Flight.h>
#include <jettison/physics/Wheels.h>
#include <jettison/sample/GroundGame.h>
#include <jettison/sim/Controller.h>
#include <jettison/sim/SimWorld.h>
#include <jettison/sim/Snapshot.h>

using namespace Jettison;

namespace
{
constexpr double kStep = 1.0 / 60.0;
constexpr glm::dvec3 kUp{0.0, 1.0, 0.0};
constexpr Sim::Controller kPlayer{Sim::ControllerKind::Player, 0};


Physics::FlightControls Ahead(float share)
{
	Physics::FlightControls controls;
	controls.linear.z = -share;
	return controls;
}


std::uint64_t Fold(std::uint64_t hash, const auto &value)
{
	return Core::Fnv1a64(std::as_bytes(std::span{&value, 1}), hash);
}


// A way the rover is driven, and where to: every bit of where it and any trailer of it are, and how
// they move, at every step.
struct Trace
{
	Trace(const glm::dvec3 &from, double heading)
	{
		world.Registry().get<Sim::Transform>(rover) = {
		    from, glm::angleAxis(glm::radians(heading), kUp)};
	}


	void Drive(float ahead, float left, int steps)
	{
		Physics::FlightControls controls = Ahead(ahead);
		controls.angular.y = left;
		world.Commands().Push(Physics::SetFlightControls{kPlayer, rover, controls});
		for (int step = 0; step < steps; ++step)
		{
			world.Step();
			for (const entt::entity body : {rover, Sample::FindTrailer(world.Registry())})
				if (body != entt::null)
				{
					const auto &at = world.Registry().get<Sim::Transform>(body);
					const auto &moving = world.Registry().get<Physics::Velocity>(body);
					hash = Fold(Fold(hash, at.position), at.orientation);
					hash = Fold(Fold(hash, moving.linear), moving.angular);
				}
		}
	}

	std::unique_ptr<Host::Session> session{std::make_unique<Host::Session>(
	    Host::Options{{{"base", JETTISON_GROUND_COOKED}}, kStep, 1},
	    std::make_unique<Sample::GroundWorld>())};
	Sim::SimWorld &world{session->World()};
	entt::entity rover{Sample::FindRover(world.Registry())};
	std::uint64_t hash{Core::kFnvOffset};
};
} // namespace


// Recorded from the rover's own wheels, as they were in the sample's code before they were the
// engine's and its numbers a definition (J152).
TEST_CASE("Vehicles: the rover drives to the bit as it did before it had a definition")
{
	SUBCASE("on the level: turning, braking, astern, at a crawl and let go")
	{
		Trace trace{{0.0, 0.55, 0.0}, 0.0};
		trace.Drive(1.0f, 0.0f, 200);
		trace.Drive(1.0f, 1.0f, 150);
		trace.Drive(-1.0f, 1.0f, 180);
		trace.Drive(-0.7f, -0.6f, 100);
		trace.Drive(0.2f, -1.0f, 240);
		trace.Drive(1.0f, -0.35f, 90);
		trace.Drive(0.0f, -1.0f, 200);
		CHECK(trace.hash == 0x11253257310ae23ull);
	}
	SUBCASE("over the kerb, the humps and the ramp, too fast")
	{
		Trace trace{{26.0, 0.55, -14.0}, 0.0};
		trace.Drive(1.0f, 0.0f, 700);
		trace.Drive(0.0f, 0.3f, 200);
		CHECK(trace.hash == 0x3066806ef3eb2817ull);
	}
	SUBCASE("up onto the bank, and along it")
	{
		Trace trace{{34.0, 0.55, -40.0}, -90.0};
		trace.Drive(0.4f, 0.0f, 200);
		trace.Drive(0.5f, 1.0f, 200);
		CHECK(trace.hash == 0x9bd0628396dc7420ull);
	}
	SUBCASE("towing, out over the hills, turning at full speed on the grass")
	{
		Trace trace{{-62.0, 1.2, 100.0}, 90.0};
		trace.world.Commands().Push(Sample::TowTrailer{true});
		trace.Drive(0.0f, 0.0f, 60);
		trace.Drive(1.0f, 0.2f, 240);
		trace.Drive(1.0f, -0.4f, 300);
		trace.Drive(-0.5f, 0.3f, 240);
		trace.Drive(0.0f, 0.0f, 120);
		CHECK(trace.hash == 0x58303b722e5c3053ull);
	}
	SUBCASE("up the hill and down its back")
	{
		Trace trace{{-72.0, 0.8, 12.0}, 90.0};
		trace.Drive(1.0f, 0.0f, 700);
		trace.Drive(1.0f, 1.0f, 200);
		trace.Drive(0.0f, 0.0f, 200);
		CHECK(trace.hash == 0xa9bfe337b9296ae7ull);
	}
}


TEST_CASE("Vehicles: a truck on six wheels, by its data alone, drives a course on them")
{
	Trace trace{{0.0, 0.55, 0.0}, 0.0};
	entt::registry &world = trace.world.Registry();
	const entt::entity rover = trace.rover;
	const std::vector<entt::entity> vehicles = Sample::FindVehicles(world);
	REQUIRE(vehicles.size() == 2);
	CHECK(vehicles[0] == rover);
	const entt::entity truck = vehicles[1];
	CHECK(world.get<Physics::Wheels>(truck).definition == "truck");
	const auto at = [&] { return world.get<Sim::Transform>(truck); };
	const auto shown = [&] { return world.get<Physics::WheelsShown>(truck); };
	const auto lean = [&]
	{ return glm::degrees(std::acos(std::min((at().orientation * kUp).y, 1.0))); };

	// It stands level where it is put, and is no one's to drive till it is got into.
	trace.world.Commands().Push(Physics::SetFlightControls{kPlayer, truck, Ahead(1.0f)});
	for (int step = 0; step < 120; ++step)
		trace.world.Step();
	REQUIRE(shown().wheels.size() == 6);
	CHECK(lean() < 0.05);
	CHECK(std::abs(at().position.y - 1.25) < 0.005);
	CHECK(glm::length(glm::dvec3{world.get<Physics::Velocity>(truck).linear}) == 0.0);

	// Got into with the rover under way: the rover stops, and the truck goes.
	trace.Drive(1.0f, 0.0f, 60);
	trace.world.Commands().Push(Sample::Board{{Sim::ControllerKind::Player, 1}, truck});
	trace.world.Step();
	CHECK(Sample::FindDriven(world) == rover);
	trace.world.Commands().Push(Sample::Board{kPlayer, truck});
	trace.world.Step();
	CHECK(Sample::FindDriven(world) == truck);
	CHECK(world.get<Physics::FlightControls>(rover) == Physics::FlightControls{});
	trace.rover = truck;

	// Down the straight, left and right about the grid, along the kerb and over the humps, up on the
	// bank's foot, and stopped.
	struct Leg
	{
		glm::dvec2 to;
		float ahead;
	};
	double most = 0.0;
	double down = 0.0;
	int steps = 0;
	for (const Leg &leg :
	     {Leg{{9.5, -40.0}, 1.0f}, Leg{{-20.0, -70.0}, 0.6f}, Leg{{-40.0, -30.0}, 0.6f},
	      Leg{{-10.0, 25.0}, 0.6f}, Leg{{24.0, 24.0}, 0.5f}, Leg{{31.0, 0.0}, 0.4f},
	      Leg{{30.0, -36.0}, 0.4f}, Leg{{26.0, -72.0}, 0.4f}, Leg{{60.0, -90.0}, 0.6f},
	      Leg{{75.0, -20.0}, 0.8f}})
	{
		CAPTURE(leg.to.x);
		CAPTURE(leg.to.y);
		int legSteps = 0;
		for (; legSteps < 1800; ++legSteps, ++steps)
		{
			const glm::dvec2 to = leg.to - glm::dvec2{at().position.x, at().position.z};
			if (glm::length(to) < 6.0)
				break;
			const glm::dvec3 ahead = at().orientation * glm::dvec3{0.0, 0.0, -1.0};
			const double off =
			    std::atan2((ahead.z * to.x) - (ahead.x * to.y), (ahead.x * to.x) + (ahead.z * to.y));
			trace.Drive(leg.ahead, static_cast<float>(std::clamp(2.0 * off, -1.0, 1.0)), 1);
			most = std::max(most, lean());
			for (const Physics::WheelShown &wheel : shown().wheels)
				down += wheel.drop < 0.4f ? 1.0 : 0.0;
		}
		REQUIRE(legSteps < 1800);
	}
	MESSAGE(
	    "the truck: ", steps, " steps, leant ", most, " degrees at most, its wheels down ",
	    100.0 * down / (6.0 * steps), "%");
	CHECK(most < 10.0);
	CHECK(down > 0.9 * 6.0 * steps);
	trace.Drive(0.0f, 0.0f, 300);
	CHECK(glm::length(glm::dvec3{world.get<Physics::Velocity>(truck).linear}) < 1e-6);
	CHECK(lean() < 0.5);

	// The same in every build.
	CHECK(trace.hash == 0x6716af0ba1e6535ull);
}


TEST_CASE("Vehicles: the truck's tyres hold it less on grass and gravel than on the grid")
{
	const auto stops = [](const glm::dvec3 &from)
	{
		Trace trace{{0.0, 0.55, 0.0}, 0.0};
		entt::registry &world = trace.world.Registry();
		const entt::entity truck = Sample::FindVehicles(world).at(1);
		world.get<Sim::Transform>(truck) = {from};
		world.get<Physics::Velocity>(truck).linear = {8.0f, 0.0f, 0.0f};
		trace.world.Step();
		for (int step = 0; step < 20; ++step)
			trace.world.Step();
		return 8.0 - double{world.get<Physics::Velocity>(truck).linear.x};
	};
	// Sent sideways, it slows by its grip: of 9.81 m/s², nine tenths, and seven tenths of that.
	const double grid = stops({40.0, 1.25, 0.0});
	const double grass = stops({-20.0, 1.25, 60.0});
	MESSAGE("in a third of a second: ", grid, " m/s on the grid, ", grass, " on grass");
	CHECK(grass < 0.85 * grid);
}
