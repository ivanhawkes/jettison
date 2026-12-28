#pragma once

#include <entt/entt.hpp>
#include <glm/vec3.hpp>

#include <cstdint>
#include <string_view>
#include <vector>

#include <jettison/geometry/Terrain.h>
#include <jettison/physics/Flight.h>
#include <jettison/physics/Keepers.h>
#include <jettison/sim/Authored.h>
#include <jettison/sim/Controller.h>

namespace Jettison::Physics
{
class PhysicsWorld;
class VehicleParts;
} // namespace Jettison::Physics
namespace Jettison::Sim
{
class DefinitionRegistry;
class SimWorld;
} // namespace Jettison::Sim
namespace Jettison::Vfs
{
class FileSystem;
}

namespace Jettison::Sample
{
// The ground sample's world (docs/sample-game.md): one frame under a planet's gravity, hills in it with
// level ground among them, a rover and a truck on that (Vehicles.h), a walker, a character, behind
// them, before the walker steps up to a landing and a ramp down from it, to one side a lander on its
// pad, a vehicle with gear and a hatch (Physics::Parts), and ahead a proving ground to drive on
// (Course.h).

// The walker's capsule, 1.7 m tall as its model is (models/person.glb): its radius, and half its
// cylinder's length; its centre stands 85 cm up.
inline constexpr float kWalkerRadius = 0.2f;
inline constexpr float kWalkerHalfHeight = 0.65f;

// Its shape's name, and a person's mass, in kilograms, which is what it pushes with.
inline constexpr std::string_view kWalkerShape = "walker";
inline constexpr float kWalkerMass = 70.0f;

// The layer the hills' bodies are in, which steering does not go round.
inline constexpr std::string_view kGroundLayer = "ground";

// Half of each side of the lander's hull, which its model has too (scripts/make-test-models.py).
inline constexpr glm::vec3 kLanderHalfExtents{1.5f, 0.6f, 2.0f};

// The lander's parts, by the names its definition (defs/parts/lander.yaml) and its clips give them.
inline constexpr std::string_view kGear = "gear";
inline constexpr std::string_view kHatch = "hatch";

// How high the lander's middle is as it stands on its pad, on its gear and on its hull, and as it
// hovers, in metres.
inline constexpr double kLanderStands = 1.6;
inline constexpr double kLanderLies = 0.8;
inline constexpr double kLanderHovers = 3.6;

// The lander's controls, for its height and whether its gear is out: up to its hover and held there
// while it is to fly, else down to its pad, where its thrust is cut.
Physics::FlightControls LanderControls(bool fly, double height, bool gearOut);

// What the walker is set to do at a time on the simulation's clock: its velocity in its own axes
// (forward along -Z), and whether it sits.
struct Stroll
{
	glm::vec3 velocity{0.0f};
	bool seated{false};
};

// The walker's stroll: it stands for a second, walks at the walk's speed, up the steps and on to the
// ramp, to the fourth, runs at the
// run's to the seventh, with a jump on the way, then stops, jumps where it stands, and sits from the
// ninth, for good; the speeds are its model's clips' (scripts/make-test-models.py).
Stroll StrollAt(double seconds);

// The frame's identifier (Sim::FrameId("ground")).
std::uint64_t GroundFrame();

// The hills the cook made of terrain/hills.terrain.yaml. Throws std::runtime_error for content that has
// none.
Geometry::TerrainIndex ReadHillsIndex(Sim::DefinitionRegistry &definitions);

// How near the player's vehicle the hills are held, and how far they are let go (docs/physics.md,
// "Keepers"), in metres.
inline constexpr Physics::Keeper kPlayersKeeper{256.0, 320.0};

// The ground's and the vehicles' shapes and the frame's gravity, as the world is made: a save names
// them, and the world it is loaded into has them. The hills are pieces, a cluster each, read from the
// files as keepers come near them, so the files outlive the world. Throws std::runtime_error for a
// cluster whose file is not there.
void DefineGround(
    Sim::SimWorld &world, Physics::PhysicsWorld &physics, const Vfs::FileSystem &files,
    const Geometry::TerrainIndex &hills, const Sim::DefinitionRegistry &definitions);

// The ground, a piece a cluster, the rover at rest on it, the player at its helm, the walker standing
// behind it, facing away, to the steps, the lander standing on its gear, its hatch shut, the proving
// ground (Course.h) with its gate shut (Jointed.h), and every other vehicle defined (Vehicles.h).
void MakeGround(
    Sim::SimWorld &world, const Physics::VehicleParts &parts, const Geometry::TerrainIndex &hills,
    const Sim::DefinitionRegistry &definitions, Sim::Controller player);

// The content the sample's things are named in (Sim::Authored): it has the one piece.
inline constexpr std::string_view kLevel = "ground";

// The walker's steps, its landing and its ramp as the content has them now, each still.
std::vector<Sim::AuthoredThing> WalkerSteps();

// Brings the world's steps to the content's: makes them at its start, and for what loads a save of it,
// once it has, puts them as they are now.
void MendGround(Sim::SimWorld &world);

// The ground's bodies, one a cluster.
std::vector<entt::entity> FindGround(const entt::registry &world);

// The walker, the one character the world has whose feet find the ground (Physics::Character), or null
// for none.
entt::entity FindWalker(const entt::registry &world);

// The lander, the one vehicle the world has with Physics::Parts, or null for none.
entt::entity FindLander(const entt::registry &world);
} // namespace Jettison::Sample
