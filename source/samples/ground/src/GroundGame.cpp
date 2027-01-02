#include <jettison/sample/GroundGame.h>

#include <glm/gtc/constants.hpp>
#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <format>
#include <map>
#include <memory>
#include <ranges>
#include <span>
#include <stdexcept>
#include <utility>
#include <vector>

#include <jettison/ai/Types.h>
#include <jettison/animation/Components.h>
#include <jettison/animation/Playback.h>
#include <jettison/animation/Rig.h>
#include <jettison/app/PoseParts.h>
#include <jettison/app/SmokeSequence.h>
#include <jettison/audio/DrivenSounds.h>
#include <jettison/console/Console.h>
#include <jettison/core/Log.h>
#include <jettison/core/Text.h>
#include <jettison/cues/CueQueue.h>
#include <jettison/cues/Tags.h>
#include <jettison/ecs/Scheduler.h>
#include <jettison/geometry/Terrain.h>
#include <jettison/physics/Components.h>
#include <jettison/physics/Joint.h>
#include <jettison/physics/Parts.h>
#include <jettison/physics/PhysicsWorld.h>
#include <jettison/physics/Wheels.h>
#include <jettison/reflect/Reflect.h>
#include <jettison/resource/ResourceManager.h>
#include <jettison/scene/CameraRigs.h>
#include <jettison/scene/Components.h>
#include <jettison/scene/Scene.h>
#include <jettison/scene/SceneSystems.h>
#include <jettison/scene/Terrain.h>
#include <jettison/sim/DefinitionRegistry.h>
#include <jettison/sim/SaveGame.h>
#include <jettison/sim/SimWorld.h>
#include <jettison/sim/Snapshot.h>
#include <jettison/spatial/FrameIndices.h>
#include <jettison/ui/DataModel.h>
#include <jettison/ui/Published.h>
#include <jettison/ui/StringTable.h>
#include <jettison/ui/UiSystem.h>

#include "Course.h"
#include "Ground.h"
#include "Jointed.h"
#include "Ramblers.h"
#include "Vehicles.h"
#include "Wood.h"

namespace Jettison::Sample
{
namespace
{
constexpr Core::Category kGround{"ground"};

// What the render test's piloting stages wait for the vehicle to show: driven past this speed, then
// turned past this far from where it faced.
constexpr double kSmokeSpeed = 1.0;
constexpr double kSmokeTurnDegrees = 10.0;

// The detail that marks a save as the ground sample's.
constexpr std::string_view kSaveDetail = "ground";

// How many drive with the console's players 2.
constexpr std::size_t kPlayers = 2;

// The mist's light in nits, near the sky's by the horizon; the share it stops a metre on the level
// ground; and the metres it thins by e over.
constexpr glm::vec3 kMistLight{420.0f, 450.0f, 490.0f};
constexpr float kMistDensity = 0.02f;
constexpr float kMistHeight = 6.0f;

// The waters of the hills, by their order in their terrain: each a box as wide as its bounds whose top
// is its surface.
constexpr std::size_t kLake = 0;
constexpr std::size_t kPool = 1;

// What lies or stands in a water, by its place from the middle of the surface.
struct WaterPiece
{
	const char *model{};
	glm::dvec3 place{0.0};
	float turn{0.0f};
	float scale{1.0f};
};

// How one is drawn: its surface; half its box's depth, as deep as the dip where an eye can be in the
// water, for the water is what the box holds; what it does to the ground at its edge, a decal as wide
// laid from above, whose middle is so far over the surface and which reaches so far up and down from
// there; and its pieces.
struct WaterLook
{
	const char *surface{};
	float halfDepth{0.0f};
	const char *edge{};
	double edgeMiddle{0.0};
	float edgeReach{0.0f};
	std::span<const WaterPiece> pieces;
};

constexpr std::array kLakeBoulders{
    WaterPiece{"models/landforms/boulder-2.glb", {-1.0, -0.3, 21.5}, 0.6f, 1.4f},
    WaterPiece{"models/landforms/boulder-1.glb", {9.0, 0.0, 22.5}, 2.1f, 1.0f},
    WaterPiece{"models/landforms/boulder-2.glb", {-8.0, -0.3, 22.0}, 3.9f, 0.8f},
};
constexpr WaterLook kLakeLook{"materials/lake.material.yaml",
                              2.75f,
                              "materials/lake-edge.material.yaml",
                              -0.6,
                              2.3f,
                              kLakeBoulders};

constexpr const char *kStalks = "models/plants/dead-stalks.glb";
constexpr std::array kPoolStalks{
    WaterPiece{kStalks, {11.3, 0.12, -4.2}, 6.1f, 1.0f},
    WaterPiece{kStalks, {-8.6, -0.01, -6.9}, 5.0f, 1.0f},
    WaterPiece{kStalks, {8.5, -0.12, -8.9}, 5.6f, 1.5f},
    WaterPiece{kStalks, {5.6, 0.39, 11.6}, 4.4f, 2.0f},
    WaterPiece{kStalks, {-11.9, 0.43, 0.2}, 3.1f, 2.0f},
    WaterPiece{kStalks, {-13.0, 0.71, -1.8}, 5.8f, 1.5f},
    WaterPiece{kStalks, {-1.7, 0.64, 15.3}, 3.0f, 1.7f},
    WaterPiece{kStalks, {-9.6, 0.05, 1.5}, 4.3f, 1.8f},
    WaterPiece{kStalks, {4.2, -0.00, 10.9}, 2.2f, 1.0f},
    WaterPiece{kStalks, {10.6, 0.16, -6.3}, 5.1f, 1.2f},
    WaterPiece{kStalks, {-7.7, -0.01, 7.6}, 6.0f, 1.4f},
    WaterPiece{kStalks, {-5.1, 0.62, 13.5}, 0.7f, 1.4f},
    WaterPiece{kStalks, {3.0, 0.15, -12.6}, 1.5f, 1.5f},
    WaterPiece{kStalks, {12.3, 0.22, 5.9}, 3.3f, 1.7f},
};
constexpr WaterLook kPoolLook{
    "materials/pool-sludge.material.yaml",
    0.01f,
    "materials/pool-crust.material.yaml",
    0.0,
    0.9f,
    kPoolStalks};

// How often ground that has been edited is looked for, in seconds.
constexpr double kWatchSeconds = 0.5;

// The walker's model, made in Blender, and the control file that plays it.
constexpr std::string_view kWalkerModel = "models/person.glb";
constexpr std::string_view kWalkerControl = "animations/walker.control.yaml";

// The lander's, whose clips gear and hatch show its parts.
constexpr std::string_view kLanderModel = "models/lander.glb";

constexpr std::string_view kTreeModel = "models/trees/beech.glb";

constexpr glm::vec3 kTyreColour{0.05f, 0.05f, 0.055f};
constexpr glm::vec3 kStripeColour{0.85f, 0.85f, 0.8f};
constexpr glm::vec3 kGateColour{0.85f, 0.2f, 0.15f};
constexpr glm::vec3 kPostColour{0.8f, 0.8f, 0.8f};
constexpr glm::vec3 kTrailerColour{0.25f, 0.4f, 0.55f};

// What lays a cylinder, which stands along Y, along an axle: its own Y then to the vehicle's left.
constexpr glm::vec3 kWheelTurn{0.0f, 0.0f, glm::half_pi<float>()};

// A stripe across each wheel, through its axle, over both its sides and its tread, by which it is seen
// to roll: a box, half its sides as shares of the wheel's radius and half width, proud of it by a hair.
constexpr glm::vec3 kStripe{1.01f, 1.02f, 0.1f};

// What the walker's control file is told: the tags that it sits and that nothing holds it up, and how
// fast it rises, in metres a second.
constexpr std::string_view kSeatedTag = "body.seated";
constexpr std::string_view kAirborneTag = "body.airborne";
constexpr std::string_view kRiseValue = "rise";

// The value of a jolt's cue that names its vehicle, and the one that says how hard it was.
constexpr std::string_view kJoltVehicle = "vehicle";
constexpr std::string_view kJoltPull = "pull";

// How hard a vehicle is thrown before its driver feels it, in metres a second squared: past what its
// tyres and its engine do on level ground. And for how long one jolt stands for those after it that are
// no harder, in seconds, so that one landing is not a jolt a step.
constexpr double kLeastJolt = 15.0;
constexpr double kJoltSeconds = 0.15;

// The model faces +Z, as glTF has it, and the walker forward along its -Z: the model's child is turned
// half about, which also turns the walker's locomotion into the model's axes.
constexpr glm::vec3 kWalkerModelTurn{0.0f, glm::pi<float>(), 0.0f};

// The model's place on the walker: from its feet.
constexpr glm::dvec3 kWalkerModelPlace{0.0, -(kWalkerHalfHeight + kWalkerRadius), 0.0};


// A shape drawn on a parent, or on none, built rather than authored, so the scene writer leaves it out.
entt::entity Draw(
    entt::registry &scene, entt::entity parent, Scene::Shape shape, const glm::vec3 &colour,
    const Scene::TransformComponent &transform)
{
	const entt::entity part = scene.create();
	scene.emplace<Scene::BuiltComponent>(part);
	scene.emplace<Scene::TransformComponent>(part, transform);
	if (parent != entt::null)
		scene.emplace<Scene::ParentComponent>(part, parent);
	Scene::MeshComponent mesh;
	mesh.shape = shape;
	mesh.color = colour;
	scene.emplace<Scene::MeshComponent>(part, std::move(mesh));
	return part;
}


// The lake or the sludge pool (docs/sample-game.md, "The lake").
entt::entity DrawWater(
    entt::registry &scene, const Geometry::TerrainWater &water, const WaterLook &look,
    Resource::ResourceManager &resources)
{
	const glm::vec2 half{water.size * 0.5};
	const entt::entity drawn = scene.create();
	scene.emplace<Scene::BuiltComponent>(drawn);
	scene.emplace<Scene::TransformComponent>(
	    drawn, glm::dvec3{water.middle.x, water.height, water.middle.y});
	const entt::entity surface = Draw(
	    scene, drawn, Scene::Shape::Box, glm::vec3{1.0f},
	    {{0.0, -double{look.halfDepth}, 0.0}, {}, glm::vec3{half.x, look.halfDepth, half.y}});
	scene.get<Scene::MeshComponent>(surface).material = look.surface;

	const entt::entity edge = scene.create();
	scene.emplace<Scene::BuiltComponent>(edge);
	scene.emplace<Scene::TransformComponent>(
	    edge, glm::dvec3{0.0, look.edgeMiddle, 0.0}, glm::vec3{-glm::half_pi<float>(), 0.0f, 0.0f},
	    glm::vec3{half.x, half.y, look.edgeReach});
	scene.emplace<Scene::ParentComponent>(edge, drawn);
	scene.emplace<Scene::DecalComponent>(edge).material = look.edge;
	for (const WaterPiece &piece : look.pieces)
	{
		const entt::entity stood = Draw(
		    scene, drawn, Scene::Shape::Box, glm::vec3{1.0f},
		    {piece.place, {0.0f, piece.turn, 0.0f}, glm::vec3{piece.scale}});
		Scene::MeshComponent &mesh = scene.get<Scene::MeshComponent>(stood);
		mesh.shape.reset();
		mesh.model = piece.model;
		scene.emplace<Scene::RigComponent>(stood, resources.Load<Animation::Rig>(piece.model));
	}
	return drawn;
}


// The morning's mist (docs/sample-game.md, "The mist"), thickest on the level ground.
entt::entity DrawMist(entt::registry &scene)
{
	const entt::entity mist = scene.create();
	scene.emplace<Scene::BuiltComponent>(mist);
	scene.emplace<Scene::TransformComponent>(mist);
	scene.emplace<Scene::HazeComponent>(
	    mist,
	    Scene::HazeComponent{.color = kMistLight, .density = kMistDensity, .height = kMistHeight});
	return mist;
}


// A wood, one entity for all its trees.
entt::entity DrawWood(
    entt::registry &scene, std::span<const WoodTree> trees, Resource::ResourceManager &resources)
{
	std::vector<Scene::StillPlace> places;
	places.reserve(trees.size());

	// From the last: the light under trees is a sum in float over the draws, by whose order it moves in
	// its last bits, and the reference views were made with the last drawn first.
	for (const WoodTree &tree : std::views::reverse(trees))
		places.push_back(
		    Scene::StillPlaceOf({tree.foot, {0.0f, tree.turn, 0.0f}, glm::vec3{tree.scale}}));
	const entt::entity drawn = scene.create();
	scene.emplace<Scene::BuiltComponent>(drawn);
	scene.emplace<Scene::TransformComponent>(drawn);
	scene.emplace<Scene::StillThingsComponent>(drawn).models.push_back(
	    {.model = std::string{kTreeModel},
	     .rig = resources.Load<Animation::Rig>(kTreeModel),
	     .places = std::make_shared<const std::vector<Scene::StillPlace>>(std::move(places)),
	     .pose = {}});
	return drawn;
}


// A person's model, on the proxy of one who walks.
entt::entity DrawPerson(entt::registry &scene, entt::entity proxy, Resource::ResourceManager &resources)
{
	const entt::entity drawn = scene.create();
	scene.emplace<Scene::BuiltComponent>(drawn);
	scene.emplace<Scene::TransformComponent>(drawn, kWalkerModelPlace, kWalkerModelTurn);
	scene.emplace<Scene::ParentComponent>(drawn, proxy);
	Scene::MeshComponent model;
	model.model = kWalkerModel;
	scene.emplace<Scene::RigComponent>(drawn, resources.Load<Animation::Rig>(model.model));
	scene.emplace<Scene::MeshComponent>(drawn, std::move(model));
	scene.emplace<Animation::AnimationControlComponent>(drawn).file = kWalkerControl;
	scene.emplace<Animation::ValuesComponent>(drawn).values.emplace(kRiseValue, 0.0f);
	return drawn;
}


// How a character walks, in its model's axes.
glm::vec3 ModelLocomotion(const Physics::CharacterState *pState)
{
	const glm::vec3 locomotion = pState != nullptr ? pState->locomotion : glm::vec3{0.0f};
	return {-locomotion.x, locomotion.y, -locomotion.z};
}


entt::entity MakeProxy(entt::registry &scene, entt::entity simEntity)
{
	const entt::entity proxy = scene.create();
	scene.emplace<Scene::BuiltComponent>(proxy);
	scene.emplace<Scene::TransformComponent>(proxy);
	scene.emplace<Scene::SimProxyComponent>(proxy, simEntity);
	return proxy;
}


// How a kind of thing on wheels goes: the world's definition, and not its state.
const Physics::WheelsDefinition &KindOf(App::Shell &shell, std::string_view name)
{
	const auto &wheels = dynamic_cast<const Physics::WheeledVehicles &>(
	    *shell.World().FindService(Physics::WheeledVehicles::kServiceName));
	const Physics::WheelsDefinition *kind = wheels.Find(name);
	if (kind == nullptr)
		throw std::runtime_error(std::format("no {}/{}.yaml", Physics::kWheelsDirectory, name));
	return *kind;
}


// A kind's wheels, on children of what is drawn on them, which is unscaled, or its scale would skew a
// wheel turned; each where its axle is as the vehicle stands, until a step has said.
std::vector<entt::entity> DrawWheels(
    entt::registry &scene, entt::entity proxy, const Physics::WheelsDefinition &kind)
{
	std::vector<entt::entity> wheels;
	for (const Physics::WheelDefinition &wheel : kind.wheels)
	{
		const auto radius = static_cast<float>(wheel.radius);
		const entt::entity drawn = Draw(
		    scene, proxy, Scene::Shape::Cylinder, kTyreColour,
		    {wheel.mount + glm::dvec3{0.0, wheel.radius - wheel.stands, 0.0},
		     kWheelTurn,
		     {radius, static_cast<float>(wheel.width / 2.0), radius}});
		scene.emplace<Animation::RotationAnimationComponent>(drawn).rotationSpeed = 0.0f;
		Draw(scene, drawn, Scene::Shape::Box, kStripeColour, {{}, {}, kStripe});
		wheels.push_back(drawn);
	}
	return wheels;
}


// A vehicle's wheels put where its springs have them, turned as they are steered, and rolled for the
// seconds given.
void RollWheels(
    entt::registry &scene, App::Shell &shell, entt::entity vehicle, std::string_view kind,
    std::span<const entt::entity> wheels, double seconds)
{
	const auto *shown = shell.Snapshot().Get<Physics::WheelsShown>(vehicle);
	if (shown == nullptr || shown->wheels.size() != wheels.size())
		return;
	const auto *before = shell.Previous().Get<Physics::WheelsShown>(vehicle);
	if (before == nullptr || before->wheels.size() != wheels.size())
		before = shown;
	const Physics::WheelsDefinition &definition = KindOf(shell, kind);
	for (std::size_t wheel = 0; wheel < wheels.size(); ++wheel)
	{
		const Physics::WheelShown &now = shown->wheels[wheel];
		const Physics::WheelShown &was = before->wheels[wheel];
		auto &transform = scene.get<Scene::TransformComponent>(wheels[wheel]);
		transform.translation.y = definition.wheels[wheel].mount.y -
		                          std::lerp(double{was.drop}, double{now.drop}, shell.Alpha());
		transform.rotation.y = std::lerp(was.steer, now.steer, static_cast<float>(shell.Alpha()));
		float &angle = scene.get<Animation::RotationAnimationComponent>(wheels[wheel]).angle;
		angle = static_cast<float>(
		    std::remainder(double{angle} + double{now.turning} * seconds, glm::two_pi<double>()));
	}
}


glm::dmat4 Matrix(const Sim::Transform &transform)
{
	return glm::translate(glm::dmat4{1.0}, transform.position) * glm::mat4_cast(transform.orientation);
}
} // namespace


void GroundWorld::RegisterTypes()
{
	Physics::RegisterTypes();
	RegisterJointedTypes();
	RegisterVehicleTypes();
	RegisterWoodTypes();
	RegisterRamblerTypes();
	Ai::RegisterTypes();
}


GroundWorld::GroundWorld() = default;

GroundWorld::~GroundWorld() = default;


void GroundWorld::LoadContent(
    const Vfs::FileSystem &files, std::span<const Host::Package> /*packages*/,
    Sim::DefinitionRegistry &definitions)
{
	m_pFiles = &files;
	m_hills = ReadHillsIndex(definitions);
	definitions.Load<Physics::PartsDefinition>(
	    Physics::kPartsDirectory, Serialise::FormatVersion{Physics::kPartsVersion});
	LoadVehicles(definitions);
	m_pieced.clear();
	m_meshes = Ai::LoadNavigation(files, definitions, &m_pieced);
}


// In the order the shell registered its own before a game's, so a save from before the session reads.
void GroundWorld::RegisterWorld(Sim::SimWorld &world, const Sim::DefinitionRegistry &definitions)
{
	Physics::PhysicsWorld &physics = Physics::ComposePhysicalWorld(world);
	world.RegisterComponent<Sim::Helm>();
	physics.AttachCharacters(world);
	physics.AttachJoints(world);
	world.RegisterCommand<TowTrailer>([](Sim::SimWorld &target, const TowTrailer &command)
	                                  { Tow(target.Registry(), command.on); });
	world.RegisterCommand<Board>(TakeWheel);
	world.RegisterCommand<GrowWood>([](Sim::SimWorld &target, const GrowWood &command)
	                                { Grow(target.Registry(), command.on); });
	m_pDefinitions = &definitions;
	DefineGround(world, physics, *m_pFiles, m_hills, definitions);
	Physics::VehicleParts &parts = Physics::VehicleParts::Attach(world, physics);
	parts.Define(definitions);
	m_pParts = &parts;
	Sim::AuthoredThings::Attach(world);
	Physics::WheeledVehicles::Attach(world, physics).Define(definitions);
	AttachRamblers(world, physics, Spatial::FrameIndices::Attach(world), m_meshes, m_pieced);
}


void GroundWorld::CreateInitialState(Sim::SimWorld &world)
{
	MakeGround(world, *m_pParts, m_hills, *m_pDefinitions, App::kLocalPlayer);
	dynamic_cast<Physics::PhysicsWorld &>(*world.FindService(Physics::PhysicsWorld::kServiceName))
	    .ReadKept(world);
}


GroundGame::GroundGame()
{
	static const bool registered = []
	{
		Reflect::RegisterType<ChoiceRow>("Ground.ChoiceRow")
		    .Field<&ChoiceRow::value>("value")
		    .Field<&ChoiceRow::text>("text")
		    .Field<&ChoiceRow::chosen>("chosen")
		    .Field<&ChoiceRow::refused>("refused");
		RegisterDrillTypes();
		Reflect::RegisterType<SettingRow>("Ground.SettingRow")
		    .Field<&SettingRow::key>("key")
		    .Field<&SettingRow::name>("name")
		    .Field<&SettingRow::note>("note")
		    .Field<&SettingRow::choices>("choices");
		return true;
	}();
	(void)registered;
}


void GroundGame::Register(App::Shell &shell)
{
	m_input.emplace(shell.Input());
	m_padLamp.Listen(shell);
}


void GroundGame::AddCommands(Console::Console &console, App::Shell &shell)
{
	console.RegisterCommand(
	    "lander", "Flies the lander up to hover, or down onto its pad: lander up|down",
	    [this](Console::Console &, std::span<const std::string> arguments)
	    {
		    if (arguments.size() != 1 || (arguments[0] != "up" && arguments[0] != "down"))
			    throw std::invalid_argument{"takes up or down"};
		    m_landerFlies = arguments[0] == "up";
	    });
	console.RegisterCommand(
	    "part",
	    "Drives a moving part of the lander, from 0, stowed, to 1, out: part gear|hatch <position>",
	    [this, &shell](Console::Console &, std::span<const std::string> arguments)
	    {
		    const std::optional<double> position =
		        arguments.size() == 2 ? Core::ParseNumber<double>(arguments[1]) : std::nullopt;
		    if (!position)
			    throw std::invalid_argument{"takes gear or hatch, and a position from 0 to 1"};
		    shell.World().Commands().Push(Physics::DrivePart{{}, m_lander, arguments[0], *position});
	    });
	console.RegisterCommand(
	    "gate", "Opens the gate, or lets its motor pull it shut: gate open|shut",
	    [&shell](Console::Console &, std::span<const std::string> arguments)
	    {
		    if (arguments.size() != 1 || (arguments[0] != "open" && arguments[0] != "shut"))
			    throw std::invalid_argument{"takes open or shut"};
		    const float target = arguments[0] == "open" ? kGateOpen : 0.0f;
		    shell.World().Commands().Push(
		        Physics::DriveJoint{
		            shell.Player(),
		            FindGateHinge(shell.World().Registry()),
		            {Physics::JointAim::Position, target}});
	    });
	console.RegisterCommand(
	    "trailer", "Hitches a trailer behind the rover, or takes it away: trailer on|off",
	    [&shell](Console::Console &, std::span<const std::string> arguments)
	    {
		    if (arguments.size() != 1 || (arguments[0] != "on" && arguments[0] != "off"))
			    throw std::invalid_argument{"takes on or off"};
		    shell.World().Commands().Push(TowTrailer{arguments[0] == "on"});
	    });
	console.RegisterCommand(
	    "wood",
	    "Has a wood of a thousand trees stand north-west of the start, or takes it away: wood on|off",
	    [&shell](Console::Console &, std::span<const std::string> arguments)
	    {
		    if (arguments.size() != 1 || (arguments[0] != "on" && arguments[0] != "off"))
			    throw std::invalid_argument{"takes on or off"};
		    shell.World().Commands().Push(GrowWood{arguments[0] == "on"});
	    });
	console.RegisterCommand(
	    "mist", "Has a morning's mist lie on the ground, or takes it away: mist on|off",
	    [this, &shell](Console::Console &, std::span<const std::string> arguments)
	    {
		    if (arguments.size() != 1 || (arguments[0] != "on" && arguments[0] != "off"))
			    throw std::invalid_argument{"takes on or off"};
		    if (m_mist != entt::null)
			    shell.Scene().Destroy(m_mist);
		    m_mist = arguments[0] == "on" ? DrawMist(shell.Scene().Registry()) : entt::null;
	    });
	console.RegisterCommand(
	    "lake",
	    "Fills the dip in the hills with its lake, or drains it, and what grows in it stands in the "
	    "dry: lake on|off",
	    [this, &shell](Console::Console &, std::span<const std::string> arguments)
	    {
		    if (arguments.size() != 1 || (arguments[0] != "on" && arguments[0] != "off"))
			    throw std::invalid_argument{"takes on or off"};
		    if (m_lake != entt::null)
			    shell.Scene().DestroyTree(m_lake);
		    m_lake = entt::null;
		    if (arguments[0] == "off")
			    return;
		    Sim::DefinitionRegistry definitions{shell.Assets()};
		    m_lake = DrawWater(
		        shell.Scene().Registry(), ReadHillsIndex(definitions).water.at(kLake), kLakeLook,
		        shell.Resources());
	    });
	console.RegisterCommand(
	    "ramblers",
	    "Sends twenty people from the start round the hills, over the bridge and through the tunnel, "
	    "or "
	    "takes them away: ramblers on|off",
	    [&shell](Console::Console &, std::span<const std::string> arguments)
	    {
		    if (arguments.size() != 1 || (arguments[0] != "on" && arguments[0] != "off"))
			    throw std::invalid_argument{"takes on or off"};
		    shell.World().Commands().Push(SendRamblers{arguments[0] == "on"});
	    });
	console.RegisterCommand(
	    "drill",
	    "Sets the pretend fight that mods' displays are tried on: drill "
	    "rest|hurt|low|ready|waits|group|raid|play",
	    [this, &shell](Console::Console &, std::span<const std::string> arguments)
	    {
		    m_drill.Set(
		        arguments.size() == 1 ? arguments[0] : std::string{}, shell.World().Clock().Now());
	    });
	console.RegisterCommand(
	    "board", "Gets into a vehicle, by name: board rover|truck",
	    [this, &shell](Console::Console &, std::span<const std::string> arguments)
	    {
		    const auto named = arguments.size() == 1
		                           ? std::ranges::find(m_vehicles, arguments[0], &DrawnVehicle::kind)
		                           : m_vehicles.end();
		    if (named == m_vehicles.end())
			    throw std::invalid_argument{"takes the name of a vehicle"};
		    GetInto(shell, named->vehicle);
	    });
	console.RegisterCommand(
	    "players",
	    "Has two drive, a vehicle and a gamepad or the keyboard each: the first to press A, or Space, "
	    "has the vehicle driven, in the window's left half, and the second the next, in its right. Or "
	    "one again: players 1|2",
	    [this, &shell](Console::Console &, std::span<const std::string> arguments)
	    {
		    if (arguments.size() != 1 || (arguments[0] != "1" && arguments[0] != "2"))
			    throw std::invalid_argument{"takes 1 or 2"};
		    m_players.reset();
		    if (arguments[0] == "2")
			    m_players.emplace();
		    StartEngine(shell.Scene().Registry());
	    });
	console.RegisterCommand(
	    "drive",
	    "Holds the controls of the vehicle driven, each from -1 to 1, or gives them back to the keys: "
	    "drive <ahead> <left>|off",
	    [this](Console::Console &, std::span<const std::string> arguments)
	    {
		    if (arguments.size() == 1 && arguments[0] == "off")
		    {
			    m_smokeControls.reset();
			    return;
		    }
		    const std::optional<float> ahead =
		        arguments.size() == 2 ? Core::ParseNumber<float>(arguments[0]) : std::nullopt;
		    const std::optional<float> left =
		        arguments.size() == 2 ? Core::ParseNumber<float>(arguments[1]) : std::nullopt;
		    if (!ahead || !left || !(std::abs(*ahead) <= 1.0f) || !(std::abs(*left) <= 1.0f))
			    throw std::invalid_argument{"takes how far ahead and left, from -1 to 1, or off"};
		    m_smokeControls.emplace();
		    m_smokeControls->linear.z = -*ahead;
		    m_smokeControls->angular.y = *left;
	    });
}


void GroundGame::RegisterFrame(Ecs::Scheduler &frame, App::Shell &shell)
{
	Ecs::SystemDescription camera{
	    "ground.camera",
	    Ecs::TickPhase::Presentation,
	    Ecs::Access::Of<>().Writing<Scene::CameraPoseComponent>(),
	    {"camera.rig"},
	    [this, &shell](entt::registry &scene, double deltaTime)
	    { PlaceCamera(scene, shell, deltaTime); }};
	camera.before = {"camera.sequence"};
	frame.Register(std::move(camera));
	Ecs::SystemDescription walker{
	    "ground.walker",
	    Ecs::TickPhase::Presentation,
	    Ecs::Access::Of<>()
	        .Writing<
	            Animation::LocomotionComponent, Animation::ValuesComponent, Cues::TagsComponent,
	            Animation::PoseTargetsComponent>(),
	    {},
	    [this, &shell](entt::registry &scene, double /*deltaTime*/) { AnimateWalker(scene, shell); }};
	walker.before = {"scene.update"};
	frame.Register(std::move(walker));
	Ecs::SystemDescription lander{
	    "ground.lander",
	    Ecs::TickPhase::Presentation,
	    Ecs::Access::Of<Scene::RigComponent>().Writing<Animation::AnimationLayersComponent>(),
	    {},
	    [this, &shell](entt::registry &scene, double /*deltaTime*/)
	    {
		    App::PoseParts(
		        scene, m_landerProxy, shell.Resources(), shell.Previous(), shell.Snapshot(),
		        shell.Alpha(), m_lander);
	    }};
	lander.before = {"scene.update"};
	frame.Register(std::move(lander));
	Ecs::SystemDescription landing{
	    "ground.landing",
	    Ecs::TickPhase::Presentation,
	    Ecs::Access::Of<>().Writing<Scene::LightComponent, Scene::TransformComponent>(),
	    {},
	    [this, &shell](entt::registry &scene, double deltaTime)
	    { m_padLamp.Update(scene, shell, m_lander, deltaTime); }};
	landing.before = {"scene.update"};
	frame.Register(std::move(landing));
	Ecs::SystemDescription engine{
	    "ground.engine",
	    Ecs::TickPhase::Presentation,
	    Ecs::Access::Of<Scene::SimProxyComponent>().Writing<Audio::DrivenSoundComponent>(),
	    {},
	    [this](entt::registry &scene, double /*deltaTime*/) { DriveEngine(scene); }};
	engine.before = {"audio.update"};
	frame.Register(std::move(engine));
	Ecs::SystemDescription wheels{
	    "ground.wheels",
	    Ecs::TickPhase::Presentation,
	    Ecs::Access::Of<Scene::SimProxyComponent>()
	        .Writing<Scene::TransformComponent, Animation::RotationAnimationComponent>(),
	    {},
	    [this, &shell](entt::registry &scene, double /*deltaTime*/)
	    {
		    TurnWheels(scene, shell);
		    SendJolts(scene, shell);
	    }};
	wheels.before = {"scene.update"};
	frame.Register(std::move(wheels));

	// Edited ground, in a development build.
	if constexpr (Resource::ResourceOptions{}.hotReload)
		frame.Register(
		    {"ground.edits",
		     Ecs::TickPhase::Presentation,
		     Ecs::Access::Of<>(),
		     {},
		     [this, &shell](entt::registry & /*scene*/, double deltaTime)
		     { WatchGround(shell, deltaTime); }});
}


void GroundGame::WatchGround(App::Shell &shell, double deltaTime)
{
	m_unwatched += deltaTime;
	if (m_unwatched < kWatchSeconds)
		return;
	m_unwatched = 0.0;
	if (!m_watch)
	{
		// Not as the systems are registered, when no content is mounted yet.
		Sim::DefinitionRegistry definitions{shell.Assets()};
		Ai::PiecedMeshes pieced;
		Ai::LoadNavigation(shell.Assets(), definitions, &pieced);
		m_watch.emplace(
		    shell.Assets(),
		    [pieced = std::move(pieced)](const std::string &piece)
		    {
			    std::vector<std::string> files{piece};
			    for (const auto &[name, mesh] : pieced)
				    files.push_back(mesh.file(piece));
			    return files;
		    });
	}
	Sim::SimWorld &world = shell.World();
	m_watch->RereadChanged(
	    world,
	    dynamic_cast<Physics::PhysicsWorld &>(*world.FindService(Physics::PhysicsWorld::kServiceName)));
}


void GroundGame::SceneLoaded(App::Shell &shell)
{
	BindProxy(shell);
	shell.SetGameContext(RoverInput::kContext);
}


void GroundGame::Loaded(App::Shell &shell)
{
	MendGround(shell.World());
	BindProxy(shell);
	const entt::registry &world = shell.World().Registry();
	m_steeredAt.reset();
	m_rolledAt.reset();
	for (DrawnVehicle &drawn : m_vehicles)
	{
		drawn.velocity.reset();
		drawn.joltUntil = 0.0;
	}
	const auto *walking =
	    m_walker != entt::null ? world.try_get<Physics::CharacterControls>(m_walker) : nullptr;
	m_walkerSent = walking != nullptr ? *walking : Physics::CharacterControls{};
	const auto *flown =
	    m_lander != entt::null ? world.try_get<Physics::FlightControls>(m_lander) : nullptr;
	m_landerSent = flown != nullptr ? *flown : Physics::FlightControls{};
}


void GroundGame::WriteSave(Sim::SaveGame &save, App::Shell & /*shell*/)
{
	save.info.details.push_back({std::string{kSaveDetail}, "rover"});
}


void GroundGame::ReadSave(const Sim::SaveGame &save, App::Shell & /*shell*/)
{
	if (save.info.Detail(kSaveDetail).empty())
		throw std::runtime_error("the save is not the ground sample's");
}


void GroundGame::Publish(Ui::Published &values)
{
	m_pPublished = &values;
	values.Bind("speed", &m_shownSpeed, "How fast the vehicle driven goes, in kilometres an hour");
	m_drill.Publish(values);
}


void GroundGame::OpenUi(Ui::UiSystem &ui, App::Shell &shell)
{
	m_palette = shell.Palette();
	Ui::DataModel &settings = ui.CreateDataModel("settings");
	m_pUi = &ui;
	m_pSettings = &settings;
	settings.Bind("palette", &m_palette);
	settings.Bind("display", &m_display);
	settings.BindEvent(
	    "set",
	    [this, &shell](const Rml::VariantList &arguments)
	    {
		    try
		    {
			    shell.SetDisplaySetting(
			        arguments.at(0).Get<std::string>(), arguments.at(1).Get<std::string>());
		    }
		    catch (const std::invalid_argument &error)
		    {
			    // A choice shown as refused, clicked all the same: the row says why.
			    Core::Log(Core::Severity::Info, kGround, "{}", error.what());
		    }
		    ShowDisplay(shell);
	    });
	ShowDisplay(shell);
	settings.BindEvent(
	    "choose",
	    [this, &settings, &shell](const Rml::VariantList &arguments)
	    {
		    shell.SetPalette(arguments.at(0).Get<std::string>());
		    m_palette = shell.Palette();
		    settings.Changed("palette");
	    });
}


void GroundGame::UpdateUi(App::Shell &shell)
{
	if (m_pUi->Strings().Language() != m_displayLanguage)
		ShowDisplay(shell);
	if (m_pPublished == nullptr)
		return;
	constexpr double kKilometresAnHour = 3.6;
	const DrawnVehicle *pDriven = Driven();
	const auto *pProxy =
	    pDriven != nullptr ? shell.Scene().Registry().try_get<Scene::SimProxyComponent>(pDriven->proxy)
	                       : nullptr;
	Ui::Amount speed;
	if (pProxy != nullptr && pProxy->velocity)
		speed.now = glm::length(*pProxy->velocity) * kKilometresAnHour;
	if (pDriven != nullptr)
		speed.most = pDriven->topSpeed * kKilometresAnHour;
	if (std::exchange(m_shownSpeed, speed) != speed)
		m_pPublished->Changed("speed");
	m_drill.Update(shell.World().Clock().Now());
}


void GroundGame::ShowDisplay(const App::Shell &shell)
{
	const Ui::StringTable &strings = m_pUi->Strings();
	m_displayLanguage = strings.Language();
	m_display.clear();
	for (const App::DisplaySetting &setting : shell.DisplaySettings())
	{
		SettingRow &row = m_display.emplace_back();
		row.key = setting.key;
		row.name = strings.Text(setting.name);
		std::string now = setting.current;

		// The choices each reason keeps from this run, but the one said of the setting itself.
		std::map<std::string, std::string> refused;
		for (const App::DisplayChoice &choice : setting.choices)
		{
			const std::string text = strings.Format(choice.text, choice.value);
			row.choices.push_back(
			    {choice.value, text, choice.value == setting.value, !choice.why.empty()});
			if (choice.value == setting.current)
				now = text;
			if (!choice.why.empty() && choice.why != setting.why)
			{
				std::string &texts = refused[choice.why];
				texts += (texts.empty() ? "" : ", ") + text;
			}
		}
		if (!setting.why.empty())
			row.note = strings.Format("display.now", now, strings.Text(setting.why));
		else if (setting.restart)
			row.note = strings.Text("display.restart");
		for (const auto &[why, texts] : refused)
			row.note += (row.note.empty() ? "" : ". ") +
			            strings.Format("display.refused", texts, strings.Text(why));
	}
	m_pSettings->Changed("display");
}


void GroundGame::BindProxy(App::Shell &shell)
{
	m_ground = FindGround(shell.World().Registry());
	m_walker = FindWalker(shell.World().Registry());
	m_lander = FindLander(shell.World().Registry());
	entt::registry &scene = shell.Scene().Registry();
	const auto proxies = scene.view<Scene::SimProxyComponent>();
	if (!proxies.empty())
	{
		proxies.get<Scene::SimProxyComponent>(m_walkerProxy).simEntity = m_walker;
		proxies.get<Scene::SimProxyComponent>(m_landerProxy).simEntity = m_lander;
		proxies.get<Scene::SimProxyComponent>(m_gateProxy).simEntity =
		    FindGate(shell.World().Registry());
		BindCones(scene, m_cones, shell.World().Registry());
		KeepTrailer(shell);
		KeepWood(shell);
		KeepRamblers(shell);
		BindVehicles(shell);
		return;
	}
	Sim::DefinitionRegistry definitions{shell.Assets()};
	const Geometry::TerrainIndex hills = ReadHillsIndex(definitions);
	Scene::AddTerrain(shell.Scene(), hills, shell.Resources());
	m_cones = DrawCourse(scene);
	BindCones(scene, m_cones, shell.World().Registry());
	for (const glm::dvec3 &post : kPosts)
		Draw(scene, entt::null, Scene::Shape::Box, kPostColour, {post, {}, kPostHalfExtents});
	m_gateProxy = MakeProxy(scene, FindGate(shell.World().Registry()));
	Draw(scene, m_gateProxy, Scene::Shape::Box, kGateColour, {{}, {}, kGateHalfExtents});
	m_trailer = entt::null;
	m_trailerDrawn.clear();
	KeepTrailer(shell);
	m_woodDrawn = entt::null;
	KeepWood(shell);
	m_mist = entt::null;
	m_lake = DrawWater(scene, hills.water.at(kLake), kLakeLook, shell.Resources());
	DrawWater(scene, hills.water.at(kPool), kPoolLook, shell.Resources());
	m_ramblers.clear();
	KeepRamblers(shell);
	m_vehicles.clear();
	BindVehicles(shell);

	// Built, not authored, as the vehicles' are: the proxy's transform is the walker's, which the scene
	// writer leaves out, so a scene saved while it walks is the file that was loaded. The walker's, its
	// model on a child, from its feet, turned to face its way.
	m_walkerProxy = scene.create();
	scene.emplace<Scene::BuiltComponent>(m_walkerProxy);
	scene.emplace<Scene::TransformComponent>(m_walkerProxy);
	scene.emplace<Scene::SimProxyComponent>(m_walkerProxy, m_walker);

	// By their ids the walker and the lander are roles of the sample's sequences (cinematics/moves).
	scene.emplace<Scene::SceneEntityId>(m_walkerProxy, "walker");
	m_walkerModel = DrawPerson(scene, m_walkerProxy, shell.Resources());
	scene.emplace<Scene::SceneEntityId>(m_walkerModel, "walker-model");
	m_seated = false;
	m_airborne = false;

	// The lander's, its model in its own axes.
	m_landerProxy = scene.create();
	scene.emplace<Scene::BuiltComponent>(m_landerProxy);
	scene.emplace<Scene::TransformComponent>(m_landerProxy);
	scene.emplace<Scene::SimProxyComponent>(m_landerProxy, m_lander);
	scene.emplace<Scene::SceneEntityId>(m_landerProxy, "lander");
	Scene::MeshComponent lander;
	lander.model = kLanderModel;
	scene.emplace<Scene::RigComponent>(
	    m_landerProxy, shell.Resources().Load<Animation::Rig>(lander.model));
	scene.emplace<Scene::MeshComponent>(m_landerProxy, std::move(lander));
}


void GroundGame::BindVehicles(App::Shell &shell)
{
	const entt::registry &world = shell.World().Registry();
	entt::registry &scene = shell.Scene().Registry();
	const std::vector<entt::entity> vehicles = FindVehicles(world);
	const auto kindOf = [&world](entt::entity vehicle) -> const std::string &
	{ return world.get<Physics::Wheels>(vehicle).definition; };
	m_driven = FindDriven(world);
	if (!std::ranges::equal(vehicles, m_vehicles, {}, kindOf, &DrawnVehicle::kind))
	{
		for (const DrawnVehicle &drawn : m_vehicles)
			shell.Scene().DestroyTree(drawn.proxy);
		m_vehicles.clear();
		Sim::DefinitionRegistry definitions{shell.Assets()};
		LoadVehicles(definitions);
		for (const entt::entity vehicle : vehicles)
		{
			const std::string &name = kindOf(vehicle);
			const VehicleDefinition &definition = VehicleNamed(definitions, name);
			const Physics::WheelsDefinition &kind = KindOf(shell, name);
			const entt::entity proxy = shell.Scene().AddGroup(name, definition.model);
			scene.emplace<Scene::SimProxyComponent>(proxy);
			m_vehicles.push_back(
			    {name,
			     vehicle,
			     proxy,
			     DrawWheels(scene, proxy, kind),
			     definition.sound,
			     kind.topSpeed,
			     kind.steering,
			     {}});
		}
	}
	for (std::size_t index = 0; index < vehicles.size(); ++index)
	{
		m_vehicles[index].vehicle = vehicles[index];
		m_vehicles[index].sent = world.get<Physics::FlightControls>(vehicles[index]);
		scene.get<Scene::SimProxyComponent>(m_vehicles[index].proxy).simEntity = vehicles[index];
	}
	StartEngine(scene);
}


void GroundGame::StartEngine(entt::registry &scene)
{
	for (const DrawnVehicle &drawn : m_vehicles)
		if (HasPlayer(drawn.vehicle) && !drawn.sound.empty())
			scene.get_or_emplace<Audio::DrivenSoundComponent>(drawn.proxy).sound = drawn.sound;
		else
			scene.remove<Audio::DrivenSoundComponent>(drawn.proxy);
}


bool GroundGame::HasPlayer(entt::entity vehicle) const
{
	return vehicle != entt::null && (vehicle == m_driven || (m_players && vehicle == NextVehicle()));
}


const DrawnVehicle *GroundGame::Driven() const
{
	const auto found = std::ranges::find(m_vehicles, m_driven, &DrawnVehicle::vehicle);
	return found == m_vehicles.end() ? nullptr : &*found;
}


entt::entity GroundGame::NextVehicle() const
{
	if (m_vehicles.empty())
		return entt::null;
	const auto driven = std::ranges::find(m_vehicles, m_driven, &DrawnVehicle::vehicle);
	const auto next = driven == m_vehicles.end() ? driven : std::next(driven);
	return (next == m_vehicles.end() ? m_vehicles.begin() : next)->vehicle;
}


std::optional<Input::PlayerDevice> GroundGame::DriverOf(entt::entity vehicle) const
{
	if (!m_players)
		return vehicle == m_driven ? std::optional{Input::PlayerDevice::All} : std::nullopt;
	const std::array<entt::entity, kPlayers> driven{m_driven, NextVehicle()};
	const auto player = static_cast<std::size_t>(std::ranges::find(driven, vehicle) - driven.begin());
	return player < m_players->size() ? std::optional{(*m_players)[player]} : std::nullopt;
}


void GroundGame::TakePlayers(const Input::InputSystem &input)
{
	if (!m_players)
		return;
	std::vector<Input::PlayerDevice> devices = input.ConnectedPads();
	devices.push_back(Input::PlayerDevice::KeyboardMouse);
	for (const Input::PlayerDevice device : devices)
		if (m_players->size() < kPlayers && m_input->Joins(input, device) &&
		    std::ranges::find(*m_players, device) == m_players->end())
		{
			m_players->push_back(device);
			Core::Log(
			    Core::Severity::Info, kGround, "Player {} drives, on {}", m_players->size(),
			    device == Input::PlayerDevice::KeyboardMouse ? "the keyboard" : "a gamepad");
		}
}


void GroundGame::GetInto(App::Shell &shell, entt::entity vehicle)
{
	if (m_driven == entt::null || vehicle == m_driven)
		return;
	shell.World().Commands().Push(Board{shell.Player(), vehicle});

	// Board lets go of the controls of the one left.
	for (DrawnVehicle &drawn : m_vehicles)
		if (drawn.vehicle == m_driven)
			drawn.sent = {};
	m_driven = vehicle;
	StartEngine(shell.Scene().Registry());
}


void GroundGame::AnimateWalker(entt::registry &scene, const App::Shell &shell)
{
	if (!scene.valid(m_walkerModel))
		return;
	const Sim::Snapshot &snapshot = shell.Snapshot();
	const auto *state = snapshot.Get<Physics::CharacterState>(m_walker);
	scene.get_or_emplace<Animation::LocomotionComponent>(m_walkerModel).velocity =
	    ModelLocomotion(state);

	// Its feet on the ground physics found about it, from where the last step left it to where it is
	// drawn, between that step and the one before.
	auto &targets = scene.get_or_emplace<Animation::PoseTargetsComponent>(m_walkerModel);
	const auto *ground = snapshot.Get<Physics::CharacterGround>(m_walker);
	const Sim::Transform *stepped = snapshot.Find(m_walker);
	const std::optional<Sim::Transform> drawn =
	    Sim::Interpolate(shell.Previous(), snapshot, m_walker, shell.Alpha());
	if (ground != nullptr && stepped != nullptr && drawn && state != nullptr &&
	    state->ground == Physics::GroundState::OnGround)
	{
		const glm::dmat4 model = glm::rotate(
		    glm::translate(Matrix(*drawn), kWalkerModelPlace), double{kWalkerModelTurn.y},
		    glm::dvec3{0.0, 1.0, 0.0});
		targets.ground = {
		    ground->grid, glm::mat4{glm::inverse(model) * Matrix(*stepped)},
		    static_cast<float>(drawn->position.y)};
	}
	else
		targets.ground.reset();
	const std::optional<glm::dvec3> &velocity =
	    scene.get<Scene::SimProxyComponent>(m_walkerProxy).velocity;
	scene.get_or_emplace<Animation::ValuesComponent>(m_walkerModel)
	    .values.insert_or_assign(
	        std::string{kRiseValue}, velocity ? static_cast<float>(velocity->y) : 0.0f);
	const auto hold = [&](bool now, std::string_view tag, bool &held)
	{
		if (now == held)
			return;
		if (now)
			Cues::HoldTag(scene, m_walkerModel, tag);
		else
			Cues::ReleaseTag(scene, m_walkerModel, tag);
		held = now;
	};
	hold(StrollAt(snapshot.time).seated, kSeatedTag, m_seated);
	hold(
	    state != nullptr && state->ground != Physics::GroundState::OnGround &&
	        state->ground != Physics::GroundState::OnSteepGround,
	    kAirborneTag, m_airborne);
}


void GroundGame::DriveEngine(entt::registry &scene) const
{
	for (const DrawnVehicle &drawn : m_vehicles)
	{
		auto *engine = scene.valid(drawn.proxy)
		                   ? scene.try_get<Audio::DrivenSoundComponent>(drawn.proxy)
		                   : nullptr;
		if (engine == nullptr)
			continue;
		const std::optional<glm::dvec3> &velocity =
		    scene.get<Scene::SimProxyComponent>(drawn.proxy).velocity;
		engine->drive = velocity ? static_cast<float>(glm::length(*velocity) / drawn.topSpeed) : 0.0f;
	}
}


void GroundGame::TurnWheels(entt::registry &scene, App::Shell &shell)
{
	const double shown = std::lerp(shell.Previous().time, shell.Snapshot().time, shell.Alpha());
	const double passed = std::max(shown - m_rolledAt.value_or(shown), 0.0);
	m_rolledAt = shown;
	for (const DrawnVehicle &drawn : m_vehicles)
		if (scene.valid(drawn.proxy))
			RollWheels(scene, shell, drawn.vehicle, drawn.kind, drawn.wheels, passed);
	if (m_trailer != entt::null)
		RollWheels(scene, shell, m_trailer, kTrailer, m_trailerWheels, passed);
}


void GroundGame::SendJolts(const entt::registry &scene, App::Shell &shell)
{
	const double now = shell.Snapshot().time;
	for (DrawnVehicle &drawn : m_vehicles)
	{
		if (!scene.valid(drawn.proxy) || now == drawn.velocityAt)
			continue;
		const double seconds = now - std::exchange(drawn.velocityAt, now);
		const std::optional<glm::dvec3> was =
		    std::exchange(drawn.velocity, scene.get<Scene::SimProxyComponent>(drawn.proxy).velocity);
		if (!was || !drawn.velocity)
			continue;
		const double pull = glm::length(*drawn.velocity - *was) / seconds;
		if (pull < (now < drawn.joltUntil ? drawn.jolt : kLeastJolt))
			continue;
		drawn.jolt = pull;
		drawn.joltUntil = now + kJoltSeconds;
		Cues::Cue jolt{.name = kJoltCue, .entity = drawn.proxy};
		jolt.Add(kJoltVehicle, drawn.vehicle);
		jolt.Add(kJoltPull, pull);
		shell.Cues().Send(jolt);
	}
}


void GroundGame::KeepTrailer(App::Shell &shell)
{
	const entt::registry &world = shell.World().Registry();
	const entt::entity trailer = FindTrailer(world);
	if (trailer == m_trailer)
		return;
	entt::registry &scene = shell.Scene().Registry();
	for (const entt::entity drawn : m_trailerDrawn)
		scene.destroy(drawn);
	m_trailerDrawn.clear();
	m_trailer = trailer;
	if (trailer == entt::null)
		return;
	const Physics::WheelsDefinition &kind = KindOf(shell, kTrailer);
	const entt::entity proxy = MakeProxy(scene, trailer);
	Draw(scene, proxy, Scene::Shape::Box, kTrailerColour, {{}, {}, kind.chassis});
	m_trailerWheels = DrawWheels(scene, proxy, kind);
	const entt::entity drawbar = MakeProxy(scene, FindDrawbar(world));
	Draw(scene, drawbar, Scene::Shape::Box, kPostColour, {{}, {}, kDrawbarHalfExtents});

	// The proxies and all that is drawn on them, for when it goes.
	m_trailerDrawn = {proxy, drawbar};
	for (std::size_t parent = 0; parent < m_trailerDrawn.size(); ++parent)
		for (const auto [part, on] : scene.view<const Scene::ParentComponent>().each())
			if (on.entity == m_trailerDrawn[parent])
				m_trailerDrawn.push_back(part);
}


void GroundGame::KeepWood(App::Shell &shell)
{
	const bool stands = FindWood(shell.World().Registry()) != entt::null;
	if (stands == (m_woodDrawn != entt::null))
		return;
	if (!stands)
	{
		shell.Scene().Destroy(m_woodDrawn);
		m_woodDrawn = entt::null;
		return;
	}
	Sim::DefinitionRegistry definitions{shell.Assets()};
	m_woodDrawn = DrawWood(
	    shell.Scene().Registry(), Wood(shell.Assets(), ReadHillsIndex(definitions)), shell.Resources());
}


void GroundGame::KeepRamblers(App::Shell &shell)
{
	entt::registry &scene = shell.Scene().Registry();
	const std::vector<entt::entity> ramblers = FindRamblers(shell.World().Registry());
	if (!std::ranges::equal(ramblers, m_ramblers, {}, {}, &DrawnRambler::rambler))
	{
		for (const DrawnRambler &drawn : m_ramblers)
		{
			scene.destroy(drawn.model);
			scene.destroy(drawn.proxy);
		}
		m_ramblers.clear();
		for (const entt::entity rambler : ramblers)
		{
			const entt::entity proxy = MakeProxy(scene, rambler);
			m_ramblers.push_back({rambler, proxy, DrawPerson(scene, proxy, shell.Resources())});
		}
	}
	for (const DrawnRambler &drawn : m_ramblers)
		scene.get_or_emplace<Animation::LocomotionComponent>(drawn.model).velocity =
		    ModelLocomotion(shell.Snapshot().Get<Physics::CharacterState>(drawn.rambler));
}


void GroundGame::PollInput(const Input::InputSystem &input, App::Shell &shell)
{
	KeepTrailer(shell);
	KeepWood(shell);
	KeepRamblers(shell);
	KeepHalf(shell.Scene().Registry());
	if (m_walker != entt::null)
	{
		const Physics::CharacterControls walking{StrollAt(shell.Snapshot().time).velocity};
		if (walking != m_walkerSent)
		{
			m_walkerSent = walking;
			shell.World().Commands().Push(Physics::SetCharacterControls{{}, m_walker, walking});
		}
	}
	const Sim::Transform *lander = shell.Snapshot().Find(m_lander);
	const auto *parts = shell.Snapshot().Get<Physics::Parts>(m_lander);
	if (lander != nullptr && parts != nullptr)
	{
		const Physics::Part *gear = Physics::FindPart(*parts, kGear);
		const Physics::FlightControls flown = LanderControls(
		    m_landerFlies, lander->position.y,
		    gear != nullptr && Physics::StateOf(*gear) == Physics::PartState::Out);
		if (flown != m_landerSent)
		{
			m_landerSent = flown;
			shell.World().Commands().Push(Physics::SetFlightControls{{}, m_lander, flown});
		}
	}
	// With two players the next vehicle is the other's.
	if (!m_players && m_input->Boards(input) && !m_vehicles.empty())
		GetInto(shell, NextVehicle());
	TakePlayers(input);
	if (Driven() == nullptr)
		return;
	const double shown = std::lerp(shell.Previous().time, shell.Snapshot().time, shell.Alpha());
	const double passed = std::max(shown - m_steeredAt.value_or(shown), 0.0);
	m_steeredAt = shown;
	for (DrawnVehicle &drawn : m_vehicles)
	{
		const bool helmed = drawn.vehicle == m_driven;
		Physics::FlightControls controls;
		if (helmed && m_smokeControls)
			controls = *m_smokeControls;
		else if (const std::optional<Input::PlayerDevice> device = DriverOf(drawn.vehicle))
		{
			controls = m_input->Read(input, *device);
			controls.angular.y = Physics::EaseSteer(
			    drawn.steering, drawn.sent.angular.y, controls.angular.y, static_cast<float>(passed));
		}
		if (controls == drawn.sent)
			continue;
		drawn.sent = controls;

		// The one helm is the shell's player's: the second's vehicle is the game's to drive.
		shell.World().Commands().Push(
		    Physics::SetFlightControls{
		        helmed ? shell.Player() : Sim::Controller{}, drawn.vehicle, controls});
	}
}


void GroundGame::KeepHalf(entt::registry &scene)
{
	const bool drawn = scene.valid(m_halfCamera);
	if (drawn == m_players.has_value())
		return;
	if (drawn)
	{
		scene.destroy(m_halfCamera);
		return;
	}
	m_halfCamera = scene.create();
	scene.emplace<Scene::CameraComponent>(m_halfCamera).active = false;
	scene.emplace<Scene::HalfCameraComponent>(m_halfCamera);
	m_secondCamera = Scene::ChaseCamera{kChase};
}


void GroundGame::PlaceCamera(entt::registry &scene, App::Shell &shell, double deltaTime)
{
	const auto follow = [&](entt::entity camera, Scene::ChaseCamera &chase, entt::entity vehicle)
	{
		const auto drawn = std::ranges::find(m_vehicles, vehicle, &DrawnVehicle::vehicle);
		const std::optional<Sim::Transform> at =
		    Sim::Interpolate(shell.Previous(), shell.Snapshot(), vehicle, shell.Alpha());
		if (!scene.valid(camera) || drawn == m_vehicles.end() || !at)
			return;
		chase.SetTarget({at->position, at->orientation});
		const Scene::CameraPose pose = chase.Update(deltaTime);
		scene.emplace_or_replace<Scene::CameraPoseComponent>(
		    camera, pose.position, pose.orientation, 0.0f, drawn->proxy);
	};
	follow(shell.ActiveCamera(), m_camera, m_driven);
	follow(m_halfCamera, m_secondCamera, NextVehicle());
}


bool GroundGame::Hears(const Sim::SimEvent &event) const
{
	const entt::entity vehicle = App::EventEntity(event, "vehicle");
	return HasPlayer(vehicle);
}


std::optional<Input::PlayerDevice> GroundGame::Feels(const Cues::Cue &cue) const
{
	const auto *pVehicle = cue.Get<entt::entity>(kJoltVehicle);
	return DriverOf(pVehicle != nullptr ? *pVehicle : m_driven);
}


std::optional<std::string> GroundGame::Describe(entt::entity entity) const
{
	if (entity == entt::null)
		return std::nullopt;
	const auto vehicle = std::ranges::find(m_vehicles, entity, &DrawnVehicle::vehicle);
	if (vehicle != m_vehicles.end())
		return std::format("the {}", vehicle->kind);
	if (std::ranges::find(m_ground, entity) != m_ground.end())
		return "the ground";
	if (entity == m_lander)
		return "the lander";
	return std::nullopt;
}


std::optional<App::PickSpace> GroundGame::PickIn(const App::Shell & /*shell*/) const
{
	return App::PickSpace{GroundFrame()};
}


void GroundGame::DriveSmoke(App::SmokeActions &actions, App::Shell &shell)
{
	actions.pilot = [this](bool turning)
	{
		Physics::FlightControls controls;
		controls.linear.z = -1.0f;
		controls.angular.y = turning ? 1.0f : 0.0f;
		m_smokeControls = controls;
		return m_driven != entt::null;
	};
	actions.piloting = [this, &shell]
	{
		const entt::registry &world = shell.World().Registry();
		const auto *rover = world.try_get<Sim::Transform>(m_driven);
		const auto *velocity = world.try_get<Physics::Velocity>(m_driven);
		if (rover == nullptr || velocity == nullptr)
			return true;
		const double speed = glm::length(glm::dvec3{velocity->linear});

		// It starts facing -Z, so a turn left is towards -X.
		const glm::dvec3 ahead = rover->orientation * glm::dvec3{0.0, 0.0, -1.0};
		const double turned = std::atan2(-ahead.x, -ahead.z) * 180.0 / glm::pi<double>();
		const bool turning = m_smokeControls && m_smokeControls->angular.y != 0.0f;
		if (turning ? turned < kSmokeTurnDegrees : speed < kSmokeSpeed)
			return true;
		Core::Log(
		    Core::Severity::Info, kGround, "The rover {}, at {:.1f} m/s and {:.0f} degrees",
		    turning ? "turned" : "drove", speed, turned);
		return false;
	};
}
} // namespace Jettison::Sample
