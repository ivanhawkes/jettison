#include "Ground.h"

#include <glm/gtc/constants.hpp>
#include <glm/gtc/quaternion.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <format>
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>

#include <jettison/physics/Character.h>
#include <jettison/physics/CollisionFile.h>
#include <jettison/physics/Components.h>
#include <jettison/physics/Flight.h>
#include <jettison/physics/Layer.h>
#include <jettison/physics/Parts.h>
#include <jettison/physics/PhysicsWorld.h>
#include <jettison/physics/Shape.h>
#include <jettison/sim/DefinitionRegistry.h>
#include <jettison/sim/SimWorld.h>
#include <jettison/sim/Snapshot.h>

#include "Course.h"
#include "Jointed.h"
#include "Vehicles.h"
#include "Wood.h"

namespace Jettison::Sample
{
namespace
{
// The hills, by their index's name (defs/terrain), and the layer their bodies are in, which steering
// does not go round.
constexpr std::string_view kHills = "hills";
constexpr std::string_view kGroundLayer = "ground";

constexpr std::string_view kWalkerShape = "walker";

// Where the walker starts: beside the rover's line and behind the chase camera, which looks ahead
// from 9 m behind the rover, so the sample opens on the rover alone, as its reference frame holds.
constexpr glm::dvec3 kWalkerStart{3.0, kWalkerHalfHeight + kWalkerRadius, 14.0};

// The walker's ground grid, of cells of the default 10 cm: across its two feet, and along a run's
// stride.
constexpr std::uint32_t kWalkerGridColumns = 4;
constexpr std::uint32_t kWalkerGridRows = 13;

// A box the walker walks over, static, as the scene draws it (assets/scene/main.yaml): its shape's
// name, half its sides, its middle, its turn about X, in radians, and what it is of, for a step's sound
// (assets/defs/sounds): the ramp's has none of its own.
struct Tread
{
	std::string_view shape;
	glm::vec3 halfExtents;
	glm::dvec3 centre;
	double slope;
	std::string_view surface;
};

// Two steps of 12 cm and a landing a third up, across the walker's way from a metre before it, and a
// ramp 1.5 m long down from the landing.
constexpr std::array<Tread, 4> kTreads{{
    {"step-1", {0.8f, 0.06f, 0.175f}, {3.0, 0.06, 15.175}, 0.0, "metal"},
    {"step-2", {0.8f, 0.12f, 0.175f}, {3.0, 0.12, 15.525}, 0.0, "metal"},
    {"landing", {0.8f, 0.18f, 0.5f}, {3.0, 0.18, 16.2}, 0.0, "metal"},
    {"ramp", {0.8f, 0.05f, 0.7713f}, {3.0, 0.13138, 17.43833}, 0.235545, "rubber"},
}};

// The lander's shape and its parts' definition, by the one name, and its pad, beside the walker's steps
// and behind their camera's view and the chase camera's, so neither reference frame has it.
constexpr std::string_view kLander = "lander";
constexpr std::string_view kPadShape = "pad";
constexpr glm::vec3 kPadHalfExtents{2.5f, 0.1f, 3.0f};
constexpr glm::dvec3 kPadPlace{-12.0, 0.1, 16.0};

// The lander's mass in kilograms, its thrust up and down, which lifts it against gravity, and the most
// its assist lets it climb or sink.
constexpr float kLanderMass = 4000.0f;
constexpr float kLanderThrust = 15.0f;
constexpr float kLanderSpeed = 2.0f;

// The shares of that speed it climbs and sinks at, and the one that holds it: what gravity takes in a
// step, which its thrust gives back before each.
constexpr float kClimb = 0.6f;
constexpr float kSink = -0.3f;
constexpr float kGravity = 9.81f;
constexpr float kStepsASecond = 60.0f;
constexpr float kHold = kGravity / kStepsASecond / kLanderSpeed;

// How far above where it stands its thrust is cut, in metres: a little over what physics rests it at.
constexpr double kTouchdown = 0.02;

// A person's mass, in kilograms, which is what it pushes with.
constexpr float kWalkerMass = 70.0f;

// The stroll's moments, in seconds, and its speeds in metres a second: the walk's and the run's.
constexpr double kStrollWalks = 1.0;
constexpr double kStrollRuns = 4.0;
constexpr double kStrollLeaps = 5.9;
constexpr double kStrollStops = 7.0;
constexpr double kStrollHops = 7.5;
constexpr double kStrollSits = 9.0;
constexpr float kWalkSpeed = 1.2f;
constexpr float kRunSpeed = 3.5f;

// How fast its two jumps leave the ground, in metres a second, half a metre high under the sample's
// gravity; and how long each is asked for, in seconds: less than it is in the air, where asking does
// nothing, and longer than a slow machine's frame, or the asking would fall between two.
constexpr float kJumpSpeed = 3.0f;
constexpr double kJumpAsked = 0.5;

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
		return [](const glm::dvec3 &) { return glm::dvec3{0.0, -double{kGravity}, 0.0}; };
	}
};
} // namespace


std::uint64_t GroundFrame()
{
	return Sim::FrameId("ground");
}


Geometry::TerrainIndex ReadHillsIndex(Sim::DefinitionRegistry &definitions)
{
	Geometry::RegisterTerrainTypes();
	definitions.Load<Geometry::TerrainIndex>(
	    Geometry::kTerrainDirectory, Serialise::FormatVersion{Geometry::kTerrainIndexVersion});
	const auto *pIndex = definitions.Find<Geometry::TerrainIndex>(kHills);
	if (pIndex == nullptr)
		throw std::runtime_error(
		    std::format("no {}/{}.yaml: content not cooked", Geometry::kTerrainDirectory, kHills));
	return *pIndex;
}


Hills ReadHills(const Vfs::FileSystem &files, Sim::DefinitionRegistry &definitions)
{
	Hills hills{ReadHillsIndex(definitions), {}};
	for (const Geometry::TerrainCluster &cluster : hills.index.clusters)
		hills.shapes.push_back(Physics::ReadCollisionFile(files, cluster.collision));
	return hills;
}


void DefineGround(
    Physics::PhysicsWorld &physics, const Hills &hills, const Sim::DefinitionRegistry &definitions)
{
	physics.DefineLayers({{std::string{kGroundLayer}, {.meets = {}, .steeredRound = false}}});
	for (std::size_t cluster = 0; cluster < hills.shapes.size(); ++cluster)
		physics.DefineShape(hills.index.clusters[cluster].collision, hills.shapes[cluster]);
	DefineVehicles(physics, definitions);
	Physics::ShapeDefinition box;
	box.halfExtents = kLanderHalfExtents;
	physics.DefineShape(std::string{kLander}, box);
	box.halfExtents = kPadHalfExtents;
	physics.DefineShape(std::string{kPadShape}, box);
	Physics::ShapeDefinition capsule;
	capsule.kind = Physics::ShapeKind::Capsule;
	capsule.radius = kWalkerRadius;
	capsule.halfHeight = kWalkerHalfHeight;
	physics.DefineShape(std::string{kWalkerShape}, capsule);
	for (const Tread &tread : kTreads)
	{
		box.halfExtents = tread.halfExtents;
		box.surface = tread.surface;
		physics.DefineShape(std::string{tread.shape}, box);
	}
	DefineCourse(physics);
	DefineJointed(physics);
	DefineWood(physics, hills);
	physics.DefineFrame(GroundFrame(), std::make_unique<GroundModel>());
}


void MakeGround(
    Sim::SimWorld &world, const Physics::VehicleParts &parts, const Geometry::TerrainIndex &hills,
    const Sim::DefinitionRegistry &definitions, Sim::Controller player)
{
	entt::registry &registry = world.Registry();
	for (const Geometry::TerrainCluster &cluster : hills.clusters)
	{
		const entt::entity ground = registry.create();
		registry.emplace<Sim::Transform>(ground, Sim::Transform{Geometry::PlaceOf(hills, cluster)});
		registry.emplace<Sim::InFrame>(ground, GroundFrame());
		Physics::Body body{Physics::BodyKind::Static, cluster.collision};
		body.layer = kGroundLayer;
		registry.emplace<Physics::Body>(ground, body);
	}

	registry.emplace<Sim::Helm>(MakeVehicle(registry, definitions, std::string{kRover}), player);

	// Turned about, so its forward, its -Z, is the world's +Z, away from the rover.
	const entt::entity walker = registry.create();
	registry.emplace<Sim::Transform>(
	    walker,
	    Sim::Transform{kWalkerStart, glm::angleAxis(glm::pi<double>(), glm::dvec3{0.0, 1.0, 0.0})});
	registry.emplace<Sim::InFrame>(walker, GroundFrame());
	registry.emplace<Physics::Body>(
	    walker, Physics::Body{Physics::BodyKind::Character, std::string{kWalkerShape}, kWalkerMass});
	registry.emplace<Physics::Character>(
	    walker, Physics::Character{.gridColumns = kWalkerGridColumns, .gridRows = kWalkerGridRows});
	MendGround(world);

	const entt::entity pad = registry.create();
	registry.emplace<Sim::Transform>(pad, Sim::Transform{kPadPlace});
	registry.emplace<Sim::InFrame>(pad, GroundFrame());
	registry.emplace<Physics::Body>(
	    pad, Physics::Body{Physics::BodyKind::Static, std::string{kPadShape}});
	const entt::entity lander = registry.create();
	registry.emplace<Sim::Transform>(lander, Sim::Transform{{kPadPlace.x, kLanderStands, kPadPlace.z}});
	registry.emplace<Sim::InFrame>(lander, GroundFrame());
	registry.emplace<Physics::Body>(
	    lander, Physics::Body{Physics::BodyKind::Dynamic, std::string{kLander}, kLanderMass});
	registry.emplace<Physics::Velocity>(lander);
	registry.emplace<Physics::Handling>(
	    lander, Physics::Handling{.vertical = kLanderThrust, .maxSpeed = kLanderSpeed});
	registry.emplace<Physics::FlightControls>(lander, LanderControls(false, kLanderStands, true));
	Physics::Parts &landers = registry.emplace<Physics::Parts>(lander, parts.Stowed(kLander));
	for (Physics::Part &part : landers.parts)
		if (part.name == kGear)
			part.position = part.target = 1.0;
	MakeCourse(registry);
	MakeGate(registry);
	for (const std::string &name : definitions.Names<VehicleDefinition>())
		if (name != kRover)
			MakeVehicle(registry, definitions, name);
}


std::vector<Sim::AuthoredThing> WalkerSteps()
{
	std::vector<Sim::AuthoredThing> steps;
	for (const Tread &tread : kTreads)
		steps.push_back(
		    {std::string{tread.shape}, true, [&tread](entt::registry &registry, entt::entity entity)
		     {
			     registry.emplace<Sim::Transform>(
			         entity, Sim::Transform{
			                     tread.centre, glm::angleAxis(tread.slope, glm::dvec3{1.0, 0.0, 0.0})});
			     registry.emplace<Sim::InFrame>(entity, GroundFrame());
			     registry.emplace<Physics::Body>(
			         entity, Physics::Body{Physics::BodyKind::Static, std::string{tread.shape}});
		     }});
	return steps;
}


void MendGround(Sim::SimWorld &world)
{
	dynamic_cast<Sim::AuthoredThings &>(*world.FindService(Sim::AuthoredThings::kServiceName))
	    .Reconcile(kLevel, WalkerSteps());
}


Physics::FlightControls LanderControls(bool fly, double height, bool gearOut)
{
	Physics::FlightControls controls;
	if (fly)
		controls.linear.y = height < kLanderHovers ? kClimb : kHold;
	else if (height > (gearOut ? kLanderStands : kLanderLies) + kTouchdown)
		controls.linear.y = kSink;
	else
		controls.assist = false;
	return controls;
}


Stroll StrollAt(double seconds)
{
	if (seconds < kStrollWalks)
		return {};
	if (seconds < kStrollRuns)
		return {{0.0f, 0.0f, -kWalkSpeed}, false};
	const auto jump = [seconds](double from)
	{ return seconds >= from && seconds < from + kJumpAsked ? kJumpSpeed : 0.0f; };
	if (seconds < kStrollStops)
		return {{0.0f, jump(kStrollLeaps), -kRunSpeed}, false};
	return {{0.0f, jump(kStrollHops), 0.0f}, seconds >= kStrollSits};
}


entt::entity FindWalker(const entt::registry &world)
{
	for (const auto [entity, body] : world.view<const Physics::Body>().each())
		if (body.kind == Physics::BodyKind::Character)
			return entity;
	return entt::null;
}


entt::entity FindLander(const entt::registry &world)
{
	const auto landers = world.view<const Physics::Parts>();
	return landers.empty() ? entt::entity{entt::null} : landers.front();
}


std::vector<entt::entity> FindGround(const entt::registry &world)
{
	std::vector<entt::entity> ground;
	for (const auto [entity, body] : world.view<const Physics::Body>().each())
		if (body.layer == kGroundLayer)
			ground.push_back(entity);
	return ground;
}
} // namespace Jettison::Sample
