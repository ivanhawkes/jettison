#pragma once

#include <jettison/physics/Components.h>
#include <jettison/physics/PhysicsWorld.h>
#include <jettison/sim/SimWorld.h>
#include <jettison/sim/Snapshot.h>

#include <glm/gtc/quaternion.hpp>

#include <cstdint>
#include <memory>
#include <string_view>

// What the transit suites share: a world with physics and a car's shape, a harbour whose ferry moves
// along x, and cars, as a game of no star system has them.
namespace Jettison::TransitTests
{
inline constexpr double kStep = 1.0 / 60.0;
inline const std::uint64_t kBuilding = Sim::FrameId("Building");
inline const std::uint64_t kHarbour = Sim::FrameId("Harbour");

// The ferry's speed along x, from the harbour's origin at the start.
inline constexpr double kFerrySpeed = 3.0;

class Harbour final : public Physics::FrameModel
{
  public:
	bool HasBody(std::string_view body) const override
	{
		return body == "ferry";
	}


	Sim::Transform BodyAt(std::string_view /*body*/, double simSeconds) const override
	{
		return {{kFerrySpeed * simSeconds, 0.0, 0.0}, glm::dquat{1.0, 0.0, 0.0, 0.0}};
	}
};


// Physics attached to the world, with the car's shape and the harbour's frame.
inline Physics::PhysicsWorld &Setup(Sim::SimWorld &world)
{
	Sim::RegisterTypes();
	world.RegisterComponent<Sim::Transform>();
	world.RegisterComponent<Sim::InFrame>();
	Physics::PhysicsWorld &physics = Physics::PhysicsWorld::Attach(world);
	Physics::ShapeDefinition car;
	car.halfExtents = {1.0f, 1.2f, 1.0f};
	physics.DefineShape("car", car);
	physics.DefineFrame(kHarbour, std::make_unique<Harbour>());
	return physics;
}


// A car of 800 kg in the frame, at rest.
inline entt::entity Car(
    entt::registry &registry, std::uint64_t frame, const glm::dvec3 &at, Physics::BodyKind kind)
{
	const entt::entity car = registry.create();
	registry.emplace<Sim::Transform>(car, Sim::Transform{at, glm::dquat{1.0, 0.0, 0.0, 0.0}});
	registry.emplace<Sim::InFrame>(car, frame);
	Physics::Body body;
	body.kind = kind;
	body.shape = "car";
	body.mass = 800.0f;
	registry.emplace<Physics::Body>(car, body);
	registry.emplace<Physics::Velocity>(car);
	return car;
}
} // namespace Jettison::TransitTests
