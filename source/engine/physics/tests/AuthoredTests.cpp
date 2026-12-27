#include "Fixture.h"

#include <doctest/doctest.h>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#include <jettison/physics/Components.h>
#include <jettison/physics/Joint.h>
#include <jettison/physics/PhysicsWorld.h>
#include <jettison/serialise/Archive.h>
#include <jettison/sim/Authored.h>
#include <jettison/sim/Events.h>
#include <jettison/sim/SimWorld.h>
#include <jettison/sim/Snapshot.h>

using namespace Jettison;
using namespace Jettison::PhysicsTests;

namespace
{
const std::uint64_t kRoom = Sim::FrameId("room");
constexpr std::string_view kHall = "hall";


class RoomModel final : public Physics::FrameModel
{
  public:
	bool HasBody(std::string_view /*body*/) const override
	{
		return false;
	}


	Sim::Transform BodyAt(std::string_view /*body*/, double /*simSeconds*/) const override
	{
		return {};
	}


	std::function<glm::dvec3(const glm::dvec3 &)> GravityAt(double /*simSeconds*/) const override
	{
		return [](const glm::dvec3 &) { return kGravity; };
	}
};


// A room of the shapes the content has.
struct Hall
{
	Sim::SimWorld world{kStep, 7};
	Physics::PhysicsWorld *physics{nullptr};
	Sim::AuthoredThings *things{nullptr};


	explicit Hall(const std::vector<std::string> &shapes)
	{
		Prepare(world);
		physics = &Physics::PhysicsWorld::Attach(world);
		physics->AttachJoints(world);
		physics->DefineFrame(kRoom, std::make_unique<RoomModel>());
		things = &Sim::AuthoredThings::Attach(world);
		for (const std::string &shape : shapes)
			physics->DefineShape(shape, Box({1.0f, 0.5f, 1.0f}));
	}


	double Height(entt::entity entity) const
	{
		return world.Registry().get<Sim::Transform>(entity).position.y;
	}
};


void Give(
    entt::registry &registry, entt::entity entity, const std::string &shape, const glm::dvec3 &at,
    Physics::BodyKind kind)
{
	registry.emplace<Sim::Transform>(entity, Sim::Transform{at});
	registry.emplace<Sim::InFrame>(entity, kRoom);
	registry.emplace<Physics::Body>(entity, Physics::Body{kind, shape, 10.0f});
}


Sim::AuthoredThing Slab(const std::string &shape, const glm::dvec3 &at)
{
	return {
	    shape, true, [shape, at](entt::registry &registry, entt::entity entity)
	    { Give(registry, entity, shape, at, Physics::BodyKind::Static); }};
}
} // namespace


// The slab's shape is gone from the content with the slab, as its collision file would be.
TEST_CASE("Authored: a save loads whose still body the content has dropped, shape and all")
{
	Hall before{{"near", "far", "crate"}};
	before.things->Reconcile(
	    kHall,
	    std::vector{Slab("near", {0.0, -0.5, 0.0}), Slab("far", {10.0, -0.5, 0.0})});
	entt::registry &registry = before.world.Registry();
	const entt::entity left = registry.create();
	Give(registry, left, "crate", {0.0, 0.5, 0.0}, Physics::BodyKind::Dynamic);
	const entt::entity over = registry.create();
	Give(registry, over, "crate", {10.0, 0.5, 0.0}, Physics::BodyKind::Dynamic);

	// And one end of a joint is the slab that goes.
	const entt::entity hung = registry.create();
	Give(registry, hung, "crate", {14.0, 5.0, 0.0}, Physics::BodyKind::Dynamic);
	const entt::entity rope = registry.create();
	Physics::Joint joint;
	joint.kind = Physics::JointKind::Fixed;
	joint.first.body = before.things->Find(kHall, "far");
	joint.second.body = hung;
	registry.emplace<Physics::Joint>(rope, joint);
	Run(before.world, 2.0);
	CHECK(before.Height(over) == doctest::Approx(0.5).epsilon(0.05));
	const std::vector<std::byte> save = before.world.Save();

	std::vector<std::uint64_t> hashes;
	for (int load = 0; load < 2; ++load)
	{
		Hall after{{"near", "crate"}};
		after.world.Load(save);
		const entt::entity slab = after.things->Find(kHall, "far");
		after.things->Reconcile(kHall, std::vector{Slab("near", {0.0, -1.5, 0.0})});
		Run(after.world, 1.0);
		CHECK_FALSE(after.world.Registry().valid(slab));

		// The crate the near slab was lowered from under stands on it again, and the far one's falls
		// on.
		CHECK(after.Height(left) == doctest::Approx(-0.5).epsilon(0.05));
		CHECK(after.Height(over) < -3.0);
		CHECK(after.Height(hung) < 1.0);
		int broken = 0;
		for (const Sim::SimEvent &event : after.world.Events().Take())
			if (const auto *found = event.event.try_cast<const Physics::JointBroken>())
				broken += found->reason == Physics::JointBreak::EndGone ? 1 : 0;
		CHECK(broken == 1);
		hashes.push_back(after.world.StateHash());
	}
	CHECK(hashes[0] == hashes[1]);

	// Not mended, the next step says what is missing.
	Hall kept{{"near", "crate"}};
	kept.world.Load(save);
	CHECK_THROWS_WITH_AS(
	    kept.world.Step(), doctest::Contains("names shape 'far', which is not defined"),
	    std::invalid_argument);

	// A body that no content made still needs its shape for the save to load.
	Hall crateless{{"near", "far"}};
	CHECK_THROWS_WITH_AS(
	    crateless.world.Load(save), doctest::Contains("names shape 'crate', which is not defined"),
	    Serialise::FormatError);
}
