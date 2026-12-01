#include "Ground.h"

#include <glm/gtc/constants.hpp>
#include <glm/gtc/quaternion.hpp>

#include <memory>
#include <string>
#include <string_view>

#include <jettison/physics/Character.h>
#include <jettison/physics/Components.h>
#include <jettison/physics/Flight.h>
#include <jettison/physics/PhysicsWorld.h>
#include <jettison/physics/Shape.h>
#include <jettison/sim/SimWorld.h>
#include <jettison/sim/Snapshot.h>

namespace Jettison::Sample
{
namespace
{
constexpr glm::vec3 kGroundHalfExtents{200.0f, 0.5f, 200.0f};

// The ground's shape, by the name its body gives it.
constexpr std::string_view kGroundShape = "ground";

constexpr std::string_view kWalkerShape = "walker";

// Where the walker starts: beside the rover's line and behind the chase camera, which looks ahead
// from 9 m behind the rover, so the sample opens on the rover alone, as its reference frame holds.
constexpr glm::dvec3 kWalkerStart{3.0, kWalkerHalfHeight + kWalkerRadius, 14.0};

// A person's mass, in kilograms, which is what it pushes with.
constexpr float kWalkerMass = 70.0f;

// The stroll's moments, in seconds, and its speeds in metres a second: the walk's and the run's.
constexpr double kStrollWalks = 1.0;
constexpr double kStrollRuns = 4.0;
constexpr double kStrollStops = 7.0;
constexpr double kStrollSits = 7.5;
constexpr float kWalkSpeed = 1.2f;
constexpr float kRunSpeed = 3.5f;

class GroundModel final : public Physics::FrameModel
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
		return [](const glm::dvec3 &) { return glm::dvec3{0.0, -9.81, 0.0}; };
	}
};
} // namespace


std::uint64_t GroundFrame()
{
	return Sim::FrameId("ground");
}


void DefineGround(Physics::PhysicsWorld &physics)
{
	Physics::ShapeDefinition box;
	box.halfExtents = kGroundHalfExtents;
	physics.DefineShape(std::string{kGroundShape}, box);
	box.halfExtents = kRoverHalfExtents;
	physics.DefineShape("rover", box);
	Physics::ShapeDefinition capsule;
	capsule.kind = Physics::ShapeKind::Capsule;
	capsule.radius = kWalkerRadius;
	capsule.halfHeight = kWalkerHalfHeight;
	physics.DefineShape(std::string{kWalkerShape}, capsule);
	physics.DefineFrame(GroundFrame(), std::make_unique<GroundModel>());
}


entt::entity MakeGround(Sim::SimWorld &world, Sim::Controller player)
{
	entt::registry &registry = world.Registry();
	const entt::entity ground = registry.create();
	registry.emplace<Sim::Transform>(ground, Sim::Transform{{0.0, -kGroundHalfExtents.y, 0.0}});
	registry.emplace<Sim::InFrame>(ground, GroundFrame());
	registry.emplace<Physics::Body>(
	    ground, Physics::Body{Physics::BodyKind::Static, std::string{kGroundShape}});

	const entt::entity rover = registry.create();
	registry.emplace<Sim::Transform>(rover, Sim::Transform{{0.0, kRoverHalfExtents.y, 0.0}});
	registry.emplace<Sim::InFrame>(rover, GroundFrame());
	Physics::Body body{Physics::BodyKind::Dynamic, "rover"};
	body.mass = 800.0f;
	registry.emplace<Physics::Body>(rover, body);
	registry.emplace<Physics::Velocity>(rover);

	// Driven ahead and astern and turned, never lifted or rolled: gravity and the ground hold the
	// rest. The ground's grip resists a turn, so 2 rad/s² turned it not at all, and 8 does.
	registry.emplace<Physics::Handling>(
	    rover, Physics::Handling{
	               .forward = 6.0f,
	               .reverse = 3.0f,
	               .lateral = 0.0f,
	               .vertical = 0.0f,
	               .angularAcceleration = {0.0f, 8.0f, 0.0f},
	               .maxSpeed = 12.0f,
	               .maxAngularRate = {0.0f, 1.0f, 0.0f}});
	registry.emplace<Physics::FlightControls>(rover);
	registry.emplace<Sim::Helm>(rover, player);

	// Turned about, so its forward, its -Z, is the world's +Z, away from the rover.
	const entt::entity walker = registry.create();
	registry.emplace<Sim::Transform>(
	    walker,
	    Sim::Transform{kWalkerStart, glm::angleAxis(glm::pi<double>(), glm::dvec3{0.0, 1.0, 0.0})});
	registry.emplace<Sim::InFrame>(walker, GroundFrame());
	registry.emplace<Physics::Body>(
	    walker, Physics::Body{Physics::BodyKind::Character, std::string{kWalkerShape}, kWalkerMass});
	return rover;
}


Stroll StrollAt(double seconds)
{
	if (seconds < kStrollWalks)
		return {};
	if (seconds < kStrollRuns)
		return {{0.0f, 0.0f, -kWalkSpeed}, false};
	if (seconds < kStrollStops)
		return {{0.0f, 0.0f, -kRunSpeed}, false};
	return {{}, seconds >= kStrollSits};
}


entt::entity FindRover(const entt::registry &world)
{
	const auto rovers = world.view<const Physics::Handling>();
	return rovers.empty() ? entt::entity{entt::null} : rovers.front();
}


entt::entity FindWalker(const entt::registry &world)
{
	for (const auto [entity, body] : world.view<const Physics::Body>().each())
		if (body.kind == Physics::BodyKind::Character)
			return entity;
	return entt::null;
}


entt::entity FindGround(const entt::registry &world)
{
	for (const auto [entity, body] : world.view<const Physics::Body>().each())
		if (body.kind == Physics::BodyKind::Static && body.shape == kGroundShape)
			return entity;
	return entt::null;
}
} // namespace Jettison::Sample
