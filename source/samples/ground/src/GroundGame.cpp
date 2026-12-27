#include <jettison/sample/GroundGame.h>

#include <glm/gtc/constants.hpp>
#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <cmath>
#include <format>
#include <map>
#include <stdexcept>

#include <jettison/animation/Components.h>
#include <jettison/animation/Playback.h>
#include <jettison/animation/Rig.h>
#include <jettison/app/PoseParts.h>
#include <jettison/app/SmokeSequence.h>
#include <jettison/audio/DrivenSounds.h>
#include <jettison/console/Console.h>
#include <jettison/core/Log.h>
#include <jettison/core/Text.h>
#include <jettison/cues/Tags.h>
#include <jettison/ecs/Scheduler.h>
#include <jettison/physics/Components.h>
#include <jettison/physics/Joint.h>
#include <jettison/physics/Parts.h>
#include <jettison/physics/PhysicsWorld.h>
#include <jettison/reflect/Reflect.h>
#include <jettison/resource/ResourceManager.h>
#include <jettison/scene/CameraRigs.h>
#include <jettison/scene/Components.h>
#include <jettison/scene/Scene.h>
#include <jettison/scene/Terrain.h>
#include <jettison/sim/DefinitionRegistry.h>
#include <jettison/sim/SaveGame.h>
#include <jettison/sim/SimWorld.h>
#include <jettison/sim/Snapshot.h>
#include <jettison/ui/DataModel.h>
#include <jettison/ui/StringTable.h>
#include <jettison/ui/UiSystem.h>

#include "Course.h"
#include "Ground.h"
#include "Jointed.h"
#include "Rover.h"
#include "Wheels.h"

namespace Jettison::Sample
{
namespace
{
constexpr Core::Category kGround{"ground"};

// What the render test's piloting stages wait for the rover to show: driven past this speed, then
// turned past this far from where it faced.
constexpr double kSmokeSpeed = 1.0;
constexpr double kSmokeTurnDegrees = 10.0;

// The detail that marks a save as the ground sample's.
constexpr std::string_view kSaveDetail = "ground";

// The walker's model, made in Blender, and the control file that plays it.
constexpr std::string_view kWalkerModel = "models/person.glb";
constexpr std::string_view kWalkerControl = "animations/walker.control.yaml";

// The lander's, whose clips gear and hatch show its parts.
constexpr std::string_view kLanderModel = "models/lander.glb";

// The rover's engine, a driven sound's definition.
constexpr std::string_view kRoverEngine = "rover";

constexpr glm::vec3 kHullColour{0.8f, 0.45f, 0.15f};
constexpr glm::vec3 kTyreColour{0.05f, 0.05f, 0.055f};
constexpr glm::vec3 kStripeColour{0.85f, 0.85f, 0.8f};
constexpr glm::vec3 kGateColour{0.85f, 0.2f, 0.15f};
constexpr glm::vec3 kPostColour{0.8f, 0.8f, 0.8f};
constexpr glm::vec3 kTrailerColour{0.25f, 0.4f, 0.55f};

// Where an axle is below its wheel's mount as the rover stands, before a step has said, and what lays a
// cylinder, which stands along Y, along it: its own Y then to the rover's left.
constexpr glm::dvec3 kAxleDrop{0.0, double{kWheelRadius} - kRoverStands, 0.0};
constexpr glm::vec3 kWheelTurn{0.0f, 0.0f, glm::half_pi<float>()};

// A stripe across each wheel, through its axle, over both its sides and its tread, by which it is seen
// to roll: a box, half its sides as shares of the wheel's radius and half width, proud of it by a hair.
constexpr glm::vec3 kStripe{1.01f, 1.02f, 0.1f};

// The tag that sits the walker.
constexpr std::string_view kSeatedTag = "body.seated";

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


entt::entity MakeProxy(entt::registry &scene, entt::entity simEntity)
{
	const entt::entity proxy = scene.create();
	scene.emplace<Scene::BuiltComponent>(proxy);
	scene.emplace<Scene::TransformComponent>(proxy);
	scene.emplace<Scene::SimProxyComponent>(proxy, simEntity);
	return proxy;
}


// A vehicle's proxy, its hull and its wheels on children, the proxy unscaled, or the hull's scale would
// skew a wheel turned.
entt::entity DrawVehicle(
    entt::registry &scene, entt::entity vehicle, const glm::vec3 &colour, const glm::vec3 &halfExtents,
    std::span<const glm::dvec3> mounts, RollingWheels &wheels)
{
	const entt::entity proxy = MakeProxy(scene, vehicle);
	Draw(scene, proxy, Scene::Shape::Box, colour, {{}, {}, halfExtents});
	wheels = {};
	for (const glm::dvec3 &mount : mounts)
	{
		const entt::entity wheel = Draw(
		    scene, proxy, Scene::Shape::Cylinder, kTyreColour,
		    {mount + kAxleDrop, kWheelTurn, {kWheelRadius, kWheelHalfWidth, kWheelRadius}});
		scene.emplace<Animation::RotationAnimationComponent>(wheel).rotationSpeed = 0.0f;
		Draw(scene, wheel, Scene::Shape::Box, kStripeColour, {{}, {}, kStripe});
		wheels.drawn.push_back(wheel);
	}
	return proxy;
}


// The vehicle's wheels put where its springs have them and rolled by the ground each has covered along
// its way since they last were, those ahead of its middle turned by an angle.
void RollWheels(
    entt::registry &scene, const App::Shell &shell, entt::entity vehicle,
    std::span<const glm::dvec3> mounts, double turned, RollingWheels &wheels)
{
	const std::optional<Sim::Transform> drawn =
	    Sim::Interpolate(shell.Previous(), shell.Snapshot(), vehicle, shell.Alpha());
	const auto *hung = shell.Snapshot().Get<WheelDrops>(vehicle);
	const auto *before = shell.Previous().Get<WheelDrops>(vehicle);
	std::vector<glm::dvec3> at;
	for (std::size_t wheel = 0; wheel < wheels.drawn.size(); ++wheel)
	{
		auto &transform = scene.get<Scene::TransformComponent>(wheels.drawn[wheel]);
		const bool steers = mounts[wheel].z < 0.0;
		if (steers)
			transform.rotation.y = static_cast<float>(turned);
		if (hung != nullptr)
			transform.translation.y = -std::lerp(
			    double{(before != nullptr ? before : hung)->drops[wheel]}, double{hung->drops[wheel]},
			    shell.Alpha());
		if (!drawn)
			continue;
		at.push_back(drawn->position + drawn->orientation * mounts[wheel]);
		const glm::dvec3 ahead = drawn->orientation *
		                         glm::angleAxis(steers ? turned : 0.0, glm::dvec3{0.0, 1.0, 0.0}) *
		                         glm::dvec3{0.0, 0.0, -1.0};
		if (wheels.at.empty())
			continue;
		float &angle = scene.get<Animation::RotationAnimationComponent>(wheels.drawn[wheel]).angle;
		angle = static_cast<float>(std::remainder(
		    double{angle} + glm::dot(at[wheel] - wheels.at[wheel], ahead) / double{kWheelRadius},
		    glm::two_pi<double>()));
	}
	if (drawn)
		wheels.at = std::move(at);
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
}


GroundWorld::GroundWorld() = default;

GroundWorld::~GroundWorld() = default;


void GroundWorld::LoadContent(
    const Vfs::FileSystem &files, std::span<const Host::Package> /*packages*/,
    Sim::DefinitionRegistry &definitions)
{
	m_pHills = std::make_unique<const Hills>(ReadHills(files, definitions));
	definitions.Load<Physics::PartsDefinition>(
	    Physics::kPartsDirectory, Serialise::FormatVersion{Physics::kPartsVersion});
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
	DefineGround(physics, *m_pHills);
	Physics::VehicleParts &parts = Physics::VehicleParts::Attach(world, physics);
	parts.Define(definitions);
	m_pParts = &parts;
	Sim::AuthoredThings::Attach(world);
	world.ShowInSnapshots<WheelDrops>();
	Ecs::SystemDescription rover{
	    "ground.rover",
	    Ecs::TickPhase::Simulation,
	    Ecs::Access::Of<Sim::InFrame, Sim::Helm, Physics::Body, Physics::FlightControls>()
	        .Writing<Sim::Transform, Physics::Velocity>(),
	    {std::string{Physics::kFlightSystemName}},
	    [&physics, &world](entt::registry &registry, double fixedStep)
	    {
		    StepRover(registry, physics, world.Clock().Now(), fixedStep);
		    StepTrailer(registry, physics, world.Clock().Now(), fixedStep);
	    }};
	rover.before = {std::string{Physics::PhysicsWorld::kSystemName}};
	world.RegisterSystem(std::move(rover));
	world.RegisterSystem(
	    {"ground.wheel-drops",
	     Ecs::TickPhase::Simulation,
	     Ecs::Access::Of<Sim::InFrame, Sim::Helm, Sim::Transform, Physics::Body>()
	         .Writing<WheelDrops>(),
	     {std::string{Physics::PhysicsWorld::kSystemName}},
	     [&physics](entt::registry &registry, double /*fixedStep*/)
	     {
		     if (const entt::entity rover = FindRover(registry); rover != entt::null)
			     HangWheels(registry, physics, rover, kWheelMounts);
		     if (const entt::entity trailer = FindTrailer(registry); trailer != entt::null)
			     HangWheels(registry, physics, trailer, kTrailerMounts);
	     }});
}


void GroundWorld::CreateInitialState(Sim::SimWorld &world)
{
	MakeGround(world, *m_pParts, m_pHills->index, App::kLocalPlayer);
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
	    "drive",
	    "Holds the rover's controls, each from -1 to 1, or gives them back to the keys: "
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
	            Animation::LocomotionComponent, Cues::TagsComponent, Animation::PoseTargetsComponent>(),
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
	    [this, &shell](entt::registry &scene, double /*deltaTime*/) { TurnWheels(scene, shell); }};
	wheels.before = {"scene.update"};
	frame.Register(std::move(wheels));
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
	const auto *controls =
	    m_rover != entt::null ? world.try_get<Physics::FlightControls>(m_rover) : nullptr;
	m_sent = controls != nullptr ? *controls : Physics::FlightControls{};
	m_steeredAt.reset();
	m_wheels.at.clear();
	m_trailerWheels.at.clear();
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
	m_rover = FindRover(shell.World().Registry());
	m_ground = FindGround(shell.World().Registry());
	m_walker = FindWalker(shell.World().Registry());
	m_lander = FindLander(shell.World().Registry());
	entt::registry &scene = shell.Scene().Registry();
	const auto proxies = scene.view<Scene::SimProxyComponent>();
	if (!proxies.empty())
	{
		proxies.get<Scene::SimProxyComponent>(m_roverProxy).simEntity = m_rover;
		proxies.get<Scene::SimProxyComponent>(m_walkerProxy).simEntity = m_walker;
		proxies.get<Scene::SimProxyComponent>(m_landerProxy).simEntity = m_lander;
		proxies.get<Scene::SimProxyComponent>(m_gateProxy).simEntity =
		    FindGate(shell.World().Registry());
		BindCones(scene, m_cones, shell.World().Registry());
		KeepTrailer(shell);
		return;
	}
	Sim::DefinitionRegistry definitions{shell.Assets()};
	Scene::AddTerrain(shell.Scene(), ReadHillsIndex(definitions), shell.Resources());
	m_cones = DrawCourse(scene);
	BindCones(scene, m_cones, shell.World().Registry());
	for (const glm::dvec3 &post : kPosts)
		Draw(scene, entt::null, Scene::Shape::Box, kPostColour, {post, {}, kPostHalfExtents});
	m_gateProxy = MakeProxy(scene, FindGate(shell.World().Registry()));
	Draw(scene, m_gateProxy, Scene::Shape::Box, kGateColour, {{}, {}, kGateHalfExtents});
	m_trailer = entt::null;
	m_trailerDrawn.clear();
	KeepTrailer(shell);

	// Built, not authored: the proxy's transform is the rover's, which the scene writer leaves out, so
	// a scene saved while the rover drives is the file that was loaded.
	m_roverProxy = DrawVehicle(scene, m_rover, kHullColour, kRoverHalfExtents, kWheelMounts, m_wheels);
	scene.emplace<Audio::DrivenSoundComponent>(m_roverProxy).sound = kRoverEngine;

	// The walker's likewise, its model on a child, from its feet, turned to face its way.
	m_walkerProxy = scene.create();
	scene.emplace<Scene::BuiltComponent>(m_walkerProxy);
	scene.emplace<Scene::TransformComponent>(m_walkerProxy);
	scene.emplace<Scene::SimProxyComponent>(m_walkerProxy, m_walker);

	// By their ids the walker and the lander are roles of the sample's sequences (cinematics/moves).
	scene.emplace<Scene::SceneEntityId>(m_walkerProxy, "walker");
	m_walkerModel = scene.create();
	scene.emplace<Scene::BuiltComponent>(m_walkerModel);
	scene.emplace<Scene::TransformComponent>(m_walkerModel, kWalkerModelPlace, kWalkerModelTurn);
	scene.emplace<Scene::ParentComponent>(m_walkerModel, m_walkerProxy);
	Scene::MeshComponent model;
	model.model = kWalkerModel;
	scene.emplace<Scene::RigComponent>(
	    m_walkerModel, shell.Resources().Load<Animation::Rig>(model.model));
	scene.emplace<Scene::MeshComponent>(m_walkerModel, std::move(model));
	scene.emplace<Animation::AnimationControlComponent>(m_walkerModel).file = kWalkerControl;
	m_seated = false;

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


void GroundGame::AnimateWalker(entt::registry &scene, const App::Shell &shell)
{
	if (!scene.valid(m_walkerModel))
		return;
	const Sim::Snapshot &snapshot = shell.Snapshot();
	const auto *state = snapshot.Get<Physics::CharacterState>(m_walker);
	const glm::vec3 locomotion = state != nullptr ? state->locomotion : glm::vec3{0.0f};
	scene.get_or_emplace<Animation::LocomotionComponent>(m_walkerModel).velocity =
	    glm::vec3{-locomotion.x, locomotion.y, -locomotion.z};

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
	const bool seated = StrollAt(snapshot.time).seated;
	if (seated == m_seated)
		return;
	if (seated)
		Cues::HoldTag(scene, m_walkerModel, kSeatedTag);
	else
		Cues::ReleaseTag(scene, m_walkerModel, kSeatedTag);
	m_seated = seated;
}


void GroundGame::DriveEngine(entt::registry &scene) const
{
	if (!scene.valid(m_roverProxy))
		return;
	const std::optional<glm::dvec3> &velocity =
	    scene.get<Scene::SimProxyComponent>(m_roverProxy).velocity;
	scene.get<Audio::DrivenSoundComponent>(m_roverProxy).drive =
	    velocity ? static_cast<float>(glm::length(*velocity)) / kRoverTopSpeed : 0.0f;
}


void GroundGame::TurnWheels(entt::registry &scene, const App::Shell &shell)
{
	if (!scene.valid(m_roverProxy))
		return;
	const std::optional<glm::dvec3> &velocity =
	    scene.get<Scene::SimProxyComponent>(m_roverProxy).velocity;
	const double steer = SteerOf(double{m_sent.angular.y}, velocity ? glm::length(*velocity) : 0.0);
	RollWheels(scene, shell, m_rover, kWheelMounts, std::atan(steer), m_wheels);
	if (m_trailer != entt::null)
		RollWheels(scene, shell, m_trailer, kTrailerMounts, 0.0, m_trailerWheels);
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
	const entt::entity proxy = DrawVehicle(
	    scene, trailer, kTrailerColour, kTrailerHalfExtents, kTrailerMounts, m_trailerWheels);
	const entt::entity drawbar = MakeProxy(scene, FindDrawbar(world));
	Draw(scene, drawbar, Scene::Shape::Box, kPostColour, {{}, {}, kDrawbarHalfExtents});

	// The proxies and all that is drawn on them, for when it goes.
	m_trailerDrawn = {proxy, drawbar};
	for (std::size_t parent = 0; parent < m_trailerDrawn.size(); ++parent)
		for (const auto [part, on] : scene.view<const Scene::ParentComponent>().each())
			if (on.entity == m_trailerDrawn[parent])
				m_trailerDrawn.push_back(part);
}


void GroundGame::PollInput(const Input::InputSystem &input, App::Shell &shell)
{
	KeepTrailer(shell);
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
	if (m_rover == entt::null)
		return;
	const double shown = std::lerp(shell.Previous().time, shell.Snapshot().time, shell.Alpha());
	const double passed = std::max(shown - m_steeredAt.value_or(shown), 0.0);
	m_steeredAt = shown;
	Physics::FlightControls controls;
	if (m_smokeControls)
		controls = *m_smokeControls;
	else
	{
		controls = m_input->Read(input);
		controls.angular.y =
		    EaseSteer(m_sent.angular.y, controls.angular.y, static_cast<float>(passed));
	}
	if (controls == m_sent)
		return;
	m_sent = controls;
	shell.World().Commands().Push(Physics::SetFlightControls{shell.Player(), m_rover, controls});
}


void GroundGame::PlaceCamera(entt::registry &scene, App::Shell &shell, double deltaTime)
{
	const entt::entity camera = shell.ActiveCamera();
	const std::optional<Sim::Transform> rover =
	    Sim::Interpolate(shell.Previous(), shell.Snapshot(), m_rover, shell.Alpha());
	if (camera == entt::null || !rover)
		return;
	m_camera.SetTarget({rover->position, rover->orientation});
	const Scene::CameraPose pose = m_camera.Update(deltaTime);
	scene.emplace_or_replace<Scene::CameraPoseComponent>(
	    camera, pose.position, pose.orientation, 0.0f, m_roverProxy);
}


bool GroundGame::Hears(const Sim::SimEvent &event) const
{
	const entt::entity vehicle = App::EventEntity(event, "vehicle");
	return vehicle != entt::null && vehicle == m_rover;
}


std::optional<std::string> GroundGame::Describe(entt::entity entity) const
{
	if (entity == entt::null)
		return std::nullopt;
	if (entity == m_rover)
		return "the rover";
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
		return m_rover != entt::null;
	};
	actions.piloting = [this, &shell]
	{
		const entt::registry &world = shell.World().Registry();
		const auto *rover = world.try_get<Sim::Transform>(m_rover);
		const auto *velocity = world.try_get<Physics::Velocity>(m_rover);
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
