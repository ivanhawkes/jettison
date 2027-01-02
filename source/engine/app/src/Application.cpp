#include "Application.h"
#include "Description.h"

// The window's input and size; the renderer behind IRenderer owns the window itself.
#include <GLFW/glfw3.h>
#include <RmlUi/Core/Context.h>
#include <glm/gtc/constants.hpp>
#include <glm/gtc/quaternion.hpp>
#include <imgui.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <format>
#include <fstream>
#include <functional>
#include <iostream>
#include <iterator>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#include <jettison/ai/Types.h>
#include <jettison/ai/Walking.h>
#include <jettison/animation/BlendSpace.h>
#include <jettison/animation/ClipFile.h>
#include <jettison/animation/ClothFile.h>
#include <jettison/animation/Components.h>
#include <jettison/animation/ControlFile.h>
#include <jettison/animation/ControlRig.h>
#include <jettison/animation/Garments.h>
#include <jettison/animation/RigLoader.h>
#include <jettison/core/Assert.h>
#include <jettison/core/Bytes.h>
#include <jettison/core/File.h>
#include <jettison/core/Log.h>
#include <jettison/core/Text.h>
#include <jettison/core/Version.h>
#include <jettison/cues/Tags.h>
#include <jettison/geometry/Material.h>
#include <jettison/host/WorldContent.h>
#include <jettison/jobs/IoWorker.h>
#include <jettison/jobs/WorkerPool.h>
#include <jettison/math/Bounds.h>
#include <jettison/math/Vector.h>
#include <jettison/physics/Components.h>
#include <jettison/physics/PhysicsWorld.h>
#include <jettison/physics/SnapshotPicker.h>
#include <jettison/platform/Crash.h>
#include <jettison/profile/FrameEvents.h>
#include <jettison/profile/Profile.h>
#include <jettison/render/Camera.h>
#include <jettison/render/IRenderer.h>
#include <jettison/render/Overlay.h>
#include <jettison/render/SceneView.h>
#include <jettison/resource/ResourceManager.h>
#include <jettison/scene/Components.h>
#include <jettison/scene/Decals.h>
#include <jettison/scene/EventCue.h>
#include <jettison/scene/Scene.h>
#include <jettison/scene/SimProxies.h>
#include <jettison/scene/Terrain.h>
#include <jettison/sim/Controller.h>
#include <jettison/sim/SaveGame.h>
#include <jettison/sim/SimWorld.h>
#include <jettison/sim/Snapshot.h>

#include "RunLog.h"
#include "Saves.h"
#include "TellCommands.h"
#include <jettison/app/Fonts.h>
#include <jettison/app/Footing.h>
#include <jettison/app/Game.h>
#include <jettison/app/HeadSettings.h>
#include <jettison/app/Mounts.h>
#include <jettison/app/Obstruction.h>
#include <jettison/audio/DuckRules.h>
#include <jettison/audio/LightSounds.h>
#include <jettison/audio/MusicPieces.h>
#include <jettison/audio/Rooms.h>
#include <jettison/audio/SoundRanks.h>
#include <jettison/audio/Structures.h>
#include <jettison/audio/SurfaceSounds.h>

namespace Jettison::App
{

namespace
{
// Software rendering is fill-rate bound, and the window opens at 1920x1080. The headless sequence
// is eleven stages of a handful of frames, so it starts on a small window: every frame after this
// costs a quarter of what the opening size costs, and the resize stages still change the size.
constexpr std::uint32_t kSmokeWindowWidth = 640;
constexpr std::uint32_t kSmokeWindowHeight = 480;

// Frames a benchmark draws before it times any, once nothing is loading: the textures' uploads and the
// driver's own warming up are not the frame it is measuring.
constexpr std::uint32_t kBenchmarkWarmUp = 60;

// How long an offscreen frame pauses while content loads (J106). With nothing presenting, the loop
// draws back to back, some 500 frames a second; on the card that drives the monitor, a load of seconds
// so kept the compositor out until the driver killed the context (Xid 109, driver 615.78.08), where 2
// ms a frame let it in every time. Nothing loading is shown, and a benchmark's timed frames are not
// paused.
constexpr std::chrono::milliseconds kOffscreenLoadingPause{2};

// How long the world stands still before the game is taken to be paused, and gamepads stop shaking:
// past the odd frame in which a client's world waits for its server's.
constexpr double kPausedSeconds = 0.1;

// How long a frame finishes loads for, so that one with hundreds read is not held up by all of them: a
// quarter of a frame at 60 Hz, a best guess, in which some hundred textures are placed. A scene held
// behind its fade takes no limit.
constexpr std::chrono::milliseconds kFinishingAFrame{4};

// The pixels a level of detail's error may cover in a run at its best (--best): with a picture of many
// samples, each off by a part of a pixel, a quarter is past what any of them shows.
constexpr float kBestLodThreshold = 0.25f;
constexpr Core::Category kShell{"shell"};

// The lines of the frames that took too long, at debug.
constexpr Core::Category kFrames{"frames"};
constexpr double kMillisecondsASecond = 1000.0;

// The slowest frames a benchmark says: the worst, and enough beside it to tell one freeze from many.
constexpr std::size_t kSlowestFramesSaid = 3;


// The locale the messages are in, by the variables in POSIX's order; empty for none.
std::string_view MessagesLocale()
{
	for (const char *variable : {"LC_ALL", "LC_MESSAGES", "LANG"})
		if (const char *value = std::getenv(variable); value != nullptr && *value != '\0')
			return value;
	return {};
}


// The shell's own world, where no game gives one: what the shell draws and picks, physics alone.
class EngineWorld final : public Host::Game
{
  public:
	void RegisterTypes() override
	{
		Sim::RegisterTypes();
	}


	void RegisterWorld(Sim::SimWorld &world, const Sim::DefinitionRegistry & /*definitions*/) override
	{
		Physics::ComposePhysicalWorld(world);
	}
};


// The game's world with what the shell reads beside it: the physics components a pick and a reason
// read in the snapshots. The world itself is the game's alone, so it is the one the game's server
// starts.
class ShellComposition final : public Host::Game
{
  public:
	explicit ShellComposition(std::unique_ptr<Host::Game> game) : m_pGame{std::move(game)}
	{
	}


	void RegisterTypes() override
	{
		Sim::RegisterTypes();
		m_pGame->RegisterTypes();
	}


	void LoadContent(
	    const Vfs::FileSystem &files, std::span<const Host::Package> packages,
	    Sim::DefinitionRegistry &definitions) override
	{
		m_pGame->LoadContent(files, packages, definitions);
	}


	void RegisterWorld(Sim::SimWorld &world, const Sim::DefinitionRegistry &definitions) override
	{
		m_pGame->RegisterWorld(world, definitions);
		if (world.FindService(Physics::PhysicsWorld::kServiceName) == nullptr)
			return;
		ShowOnce<Physics::LocalFrame>(world);
		ShowOnce<Physics::Body>(world);
	}


	Script::ScriptHost::Sender ScriptSender() override
	{
		return m_pGame->ScriptSender();
	}


	void CreateInitialState(Sim::SimWorld &world) override
	{
		m_pGame->CreateInitialState(world);
	}

  private:
	// For the frame an entity's physics is in, which a game's presentation reads, and for what a pick
	// against the snapshots meets: each body and its shape's name. Unless the game's world shows it
	// already.
	template <typename T> static void ShowOnce(Sim::SimWorld &world)
	{
		if (!world.Shows(entt::type_hash<T>::value()))
			world.ShowInSnapshots<T>();
	}

	std::unique_ptr<Host::Game> m_pGame;
};


// The definitions the shell's sound reads, their types registered in InitResources.
void LoadSoundDefinitions(Sim::DefinitionRegistry &definitions)
{
	definitions.Load<Audio::DuckRule>(
	    Audio::kDuckRuleDirectory, Serialise::FormatVersion{Audio::kDuckRuleVersion});
	definitions.Load<Audio::MusicPiece>(
	    Audio::kMusicPieceDirectory, Serialise::FormatVersion{Audio::kMusicPieceVersion});
	definitions.Load<Audio::SoundRanks>(
	    Audio::kSoundRanksDirectory, Serialise::FormatVersion{Audio::kSoundRanksVersion});
	definitions.Load<Audio::HelmetSound>(
	    Audio::kHelmetDirectory, Serialise::FormatVersion{Audio::kHelmetVersion});
	definitions.Load<Audio::SurfaceSound>(
	    Audio::kSurfaceSoundDirectory, Serialise::FormatVersion{Audio::kSurfaceSoundVersion});
	definitions.Load<Audio::EventSound>(
	    Audio::kEventSoundDirectory, Serialise::FormatVersion{Audio::kEventSoundVersion});
	definitions.Load<Audio::DrivenSound>(
	    Audio::kDrivenSoundDirectory, Serialise::FormatVersion{Audio::kDrivenSoundVersion});
	definitions.Load<Audio::RoomDefinition>(
	    Audio::kRoomDirectory, Serialise::FormatVersion{Audio::kRoomVersion});
	definitions.Load<Audio::StructureSound>(
	    Audio::kStructureDirectory, Serialise::FormatVersion{Audio::kStructureVersion});
}


// How far a pick reaches: past any platform a vehicle is flown by.
constexpr double kPickDistance = 50000.0;

// What the camera command takes for an entity to have the UI show the screen.
constexpr std::string_view kUiPlaces = "-";

// How deep a decal the console lays is, against its breadth: enough for a bulge, and not for what a
// door it was laid on slides behind.
constexpr float kLaidDecalDepth = 0.25f;

// The overlays the shell lays over the picture (ViewList), as the console has them.
constexpr std::string_view kLightsOverlay = "lights";
constexpr std::string_view kBodiesOverlay = "bodies";
constexpr std::string_view kNavigationOverlay = "navigation";
constexpr std::string_view kRoomsOverlay = "rooms";
constexpr std::string_view kPickedOverlay = "picked";
constexpr std::string_view kHeldOverlay = "held-culling";

// How far from where the culling is held its view's edges are drawn, in metres, unless it is set: past
// most of what is in a room or a yard.
constexpr float kHeldDrawnTo = 30.0f;
constexpr float kHeldDrawnMost = 1'000.0f;

// How far off bodies' lines are drawn, in metres, unless it is turned down: past any body a game
// shows the shapes of.
constexpr float kBodiesDrawnTo = 100'000.0f;

// The Views panel's, in the settings: the sets, whether the last views are back at the next start, and
// what they are.
constexpr std::string_view kViewSetsKey = "views.sets";
constexpr std::string_view kViewsAgainKey = "views.again";
constexpr std::string_view kLastViewsKey = "views.last";

// The shell's music, played from the content where it has it.
constexpr std::string_view kMusic = "audio/music/drift.flac";

// How long "music on" and "music off" fade the music in and out: heard as a fade, and still an
// answer to the command.
constexpr float kMusicFadeSeconds = 1.0f;

// The language the screens are in (StringTable), in the settings.
constexpr std::string_view kLanguageKey = "ui.language";

// The player's palette (Shell::SetPalette), in the settings.
constexpr std::string_view kPaletteKey = "ui.palette";

// Core::ParseLogLevels' text, the player's to set by hand.
constexpr std::string_view kLogLevelKey = "log.level";

std::optional<DevTools::Palette> PaletteNamed(std::string_view name)
{
	for (const DevTools::Palette palette : DevTools::PaletteVariants())
		if (DevTools::PaletteName(palette) == name)
			return palette;
	return std::nullopt;
}

// What the volume of the rooms' rings goes by, beside the buses' names.
constexpr std::string_view kRoomsVolume = "rooms";

// The setting of how many sounds the walls give back.
constexpr std::string_view kReflectionsSetting = "audio.reflections";

// Whether the player listens with headphones, off when unset.
constexpr std::string_view kHeadphonesSetting = "audio.headphones";

// What sound goes out by: the machine's device, unless it is kJackOutput.
constexpr std::string_view kOutputSetting = "audio.output";
constexpr std::string_view kJackOutput = "jack";


// A bus's volume in the settings, or the rooms': audio.master, audio.music, ...
std::string VolumeKey(std::string_view name)
{
	return std::format("audio.{}", name);
}


// Minimizing is X11's and the offscreen null platform's: on Wayland a minimized surface leaves the
// frame loop parked in DeviceContext::WaitOnWindowResized until the window is restored, and a headless
// run cannot arrange the restore from inside the loop it is parked in. The Debug presets build
// GLFW's X11 backend, so the gated run takes the stage.
bool CanIconifyWindow()
{
	return glfwGetPlatform() == GLFW_PLATFORM_X11 || glfwGetPlatform() == GLFW_PLATFORM_NULL;
}


// A light's reach: a point light's range as a sphere, and a spot's cone out to its range, the
// outer angle's edge drawn as the circle where the cone meets the range's sphere.
void DrawLight(
    Render::DebugDraw &draw, const Scene::LightComponent &light, const glm::dvec3 &origin,
    const glm::dvec3 &direction)
{
	const glm::vec4 color{light.color, 0.6f};
	draw.Sphere(origin, 0.15, {1.0f, 0.9f, 0.4f, 1.0f});
	if (light.type != Scene::LightType::Spot)
	{
		draw.Sphere(origin, light.range, color);
		return;
	}
	const double along = light.range * std::cos(double{light.outerConeAngle});
	const double across = light.range * std::sin(double{light.outerConeAngle});
	const glm::dvec3 center = origin + direction * along;
	draw.Circle(center, direction, across, color, 32);
	const glm::dvec3 side = Math::AnyPerpendicular(direction);
	const glm::dvec3 up = glm::cross(direction, side);
	for (const glm::dvec3 &edge : {side, -side, up, -up})
		draw.Line(origin, center + edge * across, color);
}


// A body's shape as the dev tools draw it, by what moves it: the ground and walls grey, what the
// game moves amber, what physics moves green, a character cyan, and a sensor, which meets nothing,
// violet.
constexpr glm::vec4 kStaticBody{0.55f, 0.6f, 0.65f, 1.0f};
constexpr glm::vec4 kKinematicBody{1.0f, 0.65f, 0.15f, 1.0f};
constexpr glm::vec4 kDynamicBody{0.3f, 1.0f, 0.4f, 1.0f};
constexpr glm::vec4 kCharacterBody{0.3f, 0.85f, 1.0f, 1.0f};
constexpr glm::vec4 kSensorBody{0.75f, 0.4f, 1.0f, 1.0f};

// And rooms' boxes and doors', for the console's rooms.
constexpr glm::vec4 kRoomBox{0.3f, 1.0f, 0.9f, 1.0f};
constexpr glm::vec4 kDoorBox{1.0f, 0.5f, 0.9f, 1.0f};
constexpr glm::vec4 kHeldView{1.0f, 0.55f, 0.1f, 1.0f};


// Each box, by the corners of one from -1 to 1 on each axis: from each, the edge along each axis that
// goes up from it.
void DrawBoxes(Render::DebugDraw &draw, std::span<const Audio::RoomBox> boxes, const glm::vec4 &color)
{
	for (const Audio::RoomBox &box : boxes)
		for (unsigned corner = 0; corner < 8; ++corner)
			for (unsigned axis = 0; axis < 3; ++axis)
			{
				if ((corner >> axis & 1u) != 0)
					continue;
				const auto at = [&box](unsigned of)
				{
					const glm::dvec4 local{
					    (of & 1u) != 0 ? 1.0 : -1.0, (of & 2u) != 0 ? 1.0 : -1.0,
					    (of & 4u) != 0 ? 1.0 : -1.0, 1.0};
					return glm::dvec3{box.world * local};
				};
				draw.Line(at(corner), at(corner | 1u << axis), color, Render::DebugDepth::Overlay);
			}
}


// The edges of the view the culling is held by, to so far off, seen through what is in front of them.
void DrawHeldView(Render::DebugDraw &draw, const Render::HeldCulling &held, double reach)
{
	const double up = reach * Render::TanHalfFov(held.camera);
	const double across = up * held.aspect;
	const auto corner = [&](double x, double y)
	{ return held.camera.position + held.camera.orientation * glm::dvec3{x * across, y * up, -reach}; };
	const std::array<glm::dvec3, 4> corners{
	    corner(-1.0, -1.0), corner(1.0, -1.0), corner(1.0, 1.0), corner(-1.0, 1.0)};
	for (std::size_t index = 0; index < corners.size(); ++index)
	{
		draw.Line(held.camera.position, corners[index], kHeldView, Render::DebugDepth::Overlay);
		draw.Line(
		    corners[index], corners[(index + 1) % corners.size()], kHeldView,
		    Render::DebugDepth::Overlay);
	}
}


// A mesh's lines, by their kind (Ai::NavigationMesh::Line), a walker's way, and how far off the ground
// they are drawn, in metres.
constexpr std::array<glm::vec4, 3> kNavigationLines{{
    {0.1f, 0.9f, 1.0f, 1.0f},
    {0.1f, 0.35f, 0.75f, 0.6f},
    {1.0f, 0.8f, 0.1f, 1.0f},
}};
constexpr glm::vec4 kNavigationWay{1.0f, 1.0f, 1.0f, 1.0f};
constexpr glm::vec4 kPickedBounds{1.0f, 0.8f, 0.2f, 1.0f};
constexpr double kNavigationLift = 0.05;

// Up to how much the Renderer panel's sliders go of what the water's materials say.
constexpr float kMostTunedRipples = 3.0f;

// What a command that tunes water by eye was given there, if it was, into what it had.
void ReadWaterScale(std::span<const std::string> arguments, std::size_t index, float least, float &into)
{
	if (index >= arguments.size())
		return;
	const std::optional<float> value = Core::ParseNumber<float>(arguments[index]);
	if (!(value && *value >= least && *value <= Render::kMostRipples))
		throw std::invalid_argument{std::format(
		    "'{}' is not a number from {} to {}", arguments[index], least, Render::kMostRipples)};
	into = *value;
}


glm::vec4 BodyColour(const Physics::Body &body)
{
	if (body.sensor)
		return kSensorBody;
	switch (body.kind)
	{
		case Physics::BodyKind::Static: return kStaticBody;
		case Physics::BodyKind::Kinematic: return kKinematicBody;
		case Physics::BodyKind::Dynamic: return kDynamicBody;
		case Physics::BodyKind::Character: return kCharacterBody;
	}
	return kDynamicBody;
}
} // namespace

namespace
{
// The console's crash: a write through a null pointer, a failed assertion, or an exception thrown on
// a thread of its own, where nothing catches it. Each reaches the crash handler by its own path: the
// signal itself, the abort the assertion ends in, and std::terminate's.
void Crash(std::span<const std::string> arguments)
{
	const std::string_view how = arguments.empty() ? std::string_view{} : arguments[0];
	if (how == "fault")
	{
		Core::Log(Core::Severity::Warning, kShell, "Crashing: a write through a null pointer");
		volatile int *volatile pTarget = nullptr;
		*pTarget = 1;
	}
	else if (how == "assert")
	{
		Core::Log(Core::Severity::Warning, kShell, "Crashing: an assertion that fails");
		JETTISON_VERIFY(how == "a defect");
	}
	else if (how == "exception")
	{
		Core::Log(Core::Severity::Warning, kShell, "Crashing: an exception nothing catches");
		std::thread{[] { throw std::runtime_error{"the console asked for a crash"}; }}.join();
	}
	else
		Core::Log(Core::Severity::Warning, kShell, "crash takes fault, assert or exception");
}
} // namespace


Application::Application(
    AppArguments arguments, std::string windowTitle, Game *game, std::unique_ptr<Host::Game> world)
    : m_arguments{std::move(arguments)}, m_windowTitle{std::move(windowTitle)},
      m_pGame{game != nullptr ? game : &m_noGame},
      m_pWorldGame{world ? std::move(world) : std::make_unique<EngineWorld>()}
{
	m_actions = Input::DefineShellActions(m_input);
	m_input.PushContext(Input::kModContext);
	m_input.PushContext("shell");

	m_console.CaptureLog();
	m_console.RegisterCommand(
	    "quit", "Closes the window and ends the run",
	    [this](Console::Console &, std::span<const std::string>) { RequestClose(); });
	m_console.RegisterCommand(
	    "language",
	    "Says the language the screens are in and those there are tables for, or reads them in "
	    "another, "
	    "kept in the settings: language [tag]",
	    [this](Console::Console &console, std::span<const std::string> arguments)
	    { SetLanguage(console, arguments); });
	m_console.RegisterCommand(
	    "log",
	    "Says the log levels, or sets the general one or a category's for this run: log [severity] | "
	    "log <category> <severity or off>",
	    [](Console::Console &console, std::span<const std::string> arguments)
	    {
		    if (arguments.size() > 2)
			    throw std::invalid_argument{"takes a severity, or a category and a severity or off"};
		    if (arguments.size() == 2 && arguments[1] == "off")
			    Core::ResetLogLevel(arguments[0]);
		    else if (!arguments.empty())
			    for (const Core::LogLevel &level : Core::ParseLogLevels(
			             arguments.size() == 2 ? arguments[0] + "=" + arguments[1] : arguments[0]))
				    Core::SetLogLevel(level.category, level.minimum);
		    console.Print(
		        std::format(
		            "Logging at {} (levels: {})", Core::DescribeLogLevels(), Core::kSeverityNames));
	    });
	m_console.RegisterCommand(
	    "crash",
	    "Ends the shell as a defect would, to see the crash report it writes: crash fault | assert | "
	    "exception",
	    [](Console::Console &, std::span<const std::string> arguments) { Crash(arguments); });
	m_console.RegisterCommand(
	    "scripts",
	    "Says which mods' scripts are loaded, how often each was called, the fuel its calls used, "
	    "how it trapped, and what they offer other mods' scripts",
	    [this](Console::Console &console, std::span<const std::string>)
	    {
		    const std::vector<Script::ScriptStatus> scripts = Scripts().Scripts();
		    if (scripts.empty())
			    console.Print("No scripts are loaded");
		    for (const Script::ScriptStatus &script : scripts)
			    console.Print(
			        std::format(
			            "{}: {} call(s), {} trap(s), fuel {} last call and {} the most{}{}",
			            script.name, script.calls, script.traps, script.lastFuel, script.mostFuel,
			            script.stopped ? ", stopped" : "",
			            script.lastTrap.empty() ? "" : std::format(" (last: {})", script.lastTrap)));
		    for (const Script::ScriptOffer &offer : Scripts().Offers())
			    console.Print(
			        std::format("{} offers other mods {}", offer.script, DescribeOffer(offer)));
	    });
	m_console.RegisterCommand(
	    "mod_screens",
	    "Lists the documents the mods' scripts have open, or does what the player's keys do: closes "
	    "the "
	    "front window, gives it the keyboard or gives that back, or presses something by its name for "
	    "a "
	    "script to hear, as its own window would: mod_screens [close | take | return | press <script> "
	    "<name> [value...]]",
	    [this](Console::Console &console, std::span<const std::string> arguments)
	    { ModScreensCommand(console, arguments); });
	m_console.RegisterCommand(
	    "mod_midi",
	    "Lists the MIDI ports the game lets mods have, and what each of their scripts has open and "
	    "waits "
	    "to send: mod_midi",
	    [this](Console::Console &console, std::span<const std::string> arguments)
	    {
		    if (!arguments.empty())
			    throw std::invalid_argument{"takes nothing"};
		    if (!m_modMidi)
			    throw std::invalid_argument{"the game gives its mods no MIDI"};
		    const std::vector<std::string> lines = m_modMidi->Describe();
		    if (lines.empty())
			    console.Print("There are no MIDI ports");
		    for (const std::string &line : lines)
			    console.Print(line);
	    });
	m_console.RegisterCommand(
	    "mods",
	    "Lists the player's mods in order, each on or off, loaded or not and why not, or turns one on "
	    "(with all that it needs), or off, moves it in the order, or turns all off at once and back "
	    "on, "
	    "at once for one that is only screens and at the next start for any other, or shows their "
	    "screen, or says how far one may go: mods [on <name> [needs] | off <name> | up <name> | down "
	    "<name> | all off | all back | show | hide | allow <name> <area> <nothing, look or act> | "
	    "keyboard <name> <on or off> | seen <name> | copy <name> | paste [text]]",
	    [this](Console::Console &console, std::span<const std::string> arguments)
	    {
		    if (arguments.size() == 1 && (arguments[0] == "show" || arguments[0] == "hide"))
		    {
			    if (!m_pModsScreen)
				    throw std::invalid_argument{"there is no UI yet"};
			    ShowMods(arguments[0] == "show");
			    console.Print(ModsShown() ? "The screen of the mods is shown" : "It is hidden");
			    return;
		    }
		    if (!arguments.empty() && arguments.size() <= 2 &&
		        (arguments[0] == "paste" || (arguments[0] == "copy" && arguments.size() == 2)))
		    {
			    if (!m_pModsScreen)
				    throw std::invalid_argument{"there is no UI yet"};
			    ShowMods(true);
			    console.Print(
			        arguments[0] == "copy"
			            ? m_pModsScreen->Copy(arguments[1])
			            : m_pModsScreen->Paste(
			                  arguments.size() == 2 ? arguments[1] : m_pUi->ClipboardText()));
			    return;
		    }
		    RunModsCommand(
		        console, arguments, m_modList, WaysOfMods(), m_pUi ? &m_pUi->Strings() : nullptr);
	    });
	m_console.RegisterCommand(
	    "panels",
	    "Lists the HUD's panels, a mod's or the game's that it allows, or arranges them as the player "
	    "does, across and down from 0 to 1 and sizes in density-independent pixels: panels [arrange | "
	    "done | move <panel> <across> <down> | size <panel> <width> <height> | hide <panel> | show "
	    "<panel> | reset <panel>]; what changes is kept in the settings",
	    [this](Console::Console &console, std::span<const std::string> arguments)
	    {
		    if (!m_pPanels)
			    throw std::invalid_argument{"there is no UI yet"};
		    m_pPanels->Command(arguments);
		    const std::vector<std::string> panels = m_pPanels->Describe();
		    if (panels.empty())
			    console.Print("The HUD has no panels");
		    for (const std::string &line : panels)
			    console.Print(line);
	    });
	m_console.RegisterCommand(
	    "script_bindings",
	    "Writes the bindings a mod's scripts are built against, from this build's types, into a "
	    "directory: jettison_script.h for C and jettison_script.rs for Rust, jettison_midi.h and "
	    "jettison_midi.rs for what makers do to MIDI's data, and the same by the name of each mod "
	    "loaded that offers others something: script_bindings <directory>",
	    [this](Console::Console &console, std::span<const std::string> arguments)
	    {
		    if (arguments.size() != 1)
			    throw std::invalid_argument{"takes the directory to write into"};
		    const std::filesystem::path directory{arguments[0]};
		    std::filesystem::create_directories(directory);
		    std::vector<std::pair<std::string, std::string>> files{
		        {"jettison_script.h", Scripts().WriteHeader()},
		        {"jettison_script.rs", Scripts().WriteRustModule()}};
		    for (const char *name : {"jettison_midi.h", "jettison_midi.rs"})
			    if (const auto text = m_assets.Read(std::format("bindings/{}", name)))
				    files.emplace_back(
				        name, std::string{reinterpret_cast<const char *>(text->data()), text->size()});
		    for (Script::LibraryBindings &library : Scripts().WriteLibraries())
		    {
			    files.emplace_back(library.mod + ".h", std::move(library.header));
			    files.emplace_back(library.mod + ".rs", std::move(library.rust));
		    }
		    for (const auto &[name, text] : files)
		    {
			    std::ofstream file{directory / name, std::ios::binary};
			    file << text;
			    if (!file)
				    throw std::runtime_error{
				        std::format("could not write {}", (directory / name).string())};
		    }
		    console.Print(
		        std::format(
		            "Wrote {} into {}",
		            Core::Join(
		                files, ", ", [](const auto &file) { return std::string_view{file.first}; }),
		            directory.string()));
	    });

	m_console.RegisterCommand(
	    "bind",
	    "Binds an action and saves the settings, or says what it is bound to, or what every action is, "
	    "a "
	    "context's or all, the mods' last: bind [<context> [<action> [bindings...]]], as Key.W/Key.S "
	    "or "
	    "y:GamepadAxis.LeftY*-1~0.15; a mod's are bind mods <mod>.<action>, and take no input the game "
	    "or "
	    "another mod has",
	    [this](Console::Console &console, std::span<const std::string> arguments)
	    {
		    if (arguments.size() < 2)
		    {
			    for (const std::string &line :
			         ListBindings(m_input, arguments.empty() ? std::string_view{} : arguments.front()))
				    console.Print(line);
			    return;
		    }
		    const BindResult result = Bind(m_input, arguments);
		    if (result.changed)
			    SaveSettings();
		    console.Print(result.message);
	    });
	m_console.RegisterCommand(
	    "unbind", "Puts an action back to its default bindings: unbind <context> <action>",
	    [this](Console::Console &console, std::span<const std::string> arguments)
	    {
		    const BindResult result = Unbind(m_input, arguments);
		    SaveSettings();
		    console.Print(result.message);
	    });
	m_console.RegisterCommand(
	    "save", "Saves the game: save [name], quicksave when none is given",
	    [this](Console::Console &, std::span<const std::string> arguments)
	    { Save(arguments.empty() ? "quicksave" : arguments[0]); });
	m_console.RegisterCommand(
	    "load", "Loads a saved game: load [name], quicksave when none is given",
	    [this](Console::Console &, std::span<const std::string> arguments)
	    { Load(arguments.empty() ? "quicksave" : arguments[0]); });
	m_console.RegisterCommand(
	    "hash", "Logs the world's state hash and its step",
	    [this](Console::Console &, std::span<const std::string>)
	    {
		    Sim::SimWorld &world = World();
		    Core::Log(
		        Core::Severity::Info, kShell, "The world's state hash is {:#018x} at step {}",
		        world.StateHash(), world.Clock().Step());
	    });
	m_console.RegisterCommand(
	    "saves", "Lists the saved games, or shows or hides their screen: saves [on|off]",
	    [this](Console::Console &console, std::span<const std::string> arguments)
	    {
		    if (!arguments.empty())
		    {
			    const std::optional<bool> on = Core::ParseSwitch(arguments[0]);
			    if (!on)
				    throw std::invalid_argument{"takes on or off"};
			    ShowSaves(*on);
			    return;
		    }
		    for (const std::string &name : ListSaves(m_assets))
		    {
			    try
			    {
				    const Sim::SaveInfo info = ReadSaveInfo(m_assets, name);
				    const std::string_view place = info.Detail(kPlaceDetail);
				    console.Print(
				        std::format(
				            "{}: step {} in {}, by engine {}", name, info.step,
				            place.empty() ? "nowhere" : place, info.engineVersion));
			    }
			    catch (const std::exception &error)
			    {
				    console.PrintError(std::format("{}: {}", name, error.what()));
			    }
		    }
	    });

	m_console.RegisterCommand(
	    "document",
	    "Shows a UI document by its path in the asset tree, loaded the first time, or hides it: "
	    "document <path> [on|off]",
	    [this](Console::Console &, std::span<const std::string> arguments)
	    {
		    const std::optional<bool> on =
		        arguments.size() == 2 ? Core::ParseSwitch(arguments[1]) : std::optional{true};
		    if (arguments.empty() || arguments.size() > 2 || !on)
			    throw std::invalid_argument{"takes a document's path, and on or off"};
		    if (!m_pUi)
			    throw std::runtime_error{"this run has no UI"};
		    auto found = m_consoleDocuments.find(arguments[0]);
		    if (found == m_consoleDocuments.end())
			    found =
			        m_consoleDocuments.emplace(arguments[0], m_pUi->LoadDocument(arguments[0])).first;
		    if (!*on)
			    m_pUi->Hide(found->second);
		    else
			    m_pUi->Show(found->second);
	    });
	m_console.RegisterCommand(
	    "display",
	    "Shows a UI document on the scene's entity of that id, at the place its material names a "
	    "screen by, on a screen of that size in pixels: "
	    "display <entity> <place> <document> <width> <height> [brightness]",
	    [this](Console::Console &, std::span<const std::string> arguments) { SetDisplay(arguments); });
	m_console.RegisterCommand(
	    "film",
	    "Plays a film looped at the place the scene's entity of that id shows a screen, on a screen of "
	    "that size in pixels, its sound from the entity: "
	    "film <entity> <place> <file> <width> <height> [from seconds]",
	    [this](Console::Console &, std::span<const std::string> arguments) { PlayFilm(arguments); });
	m_console.RegisterCommand(
	    "screen_camera",
	    "Shows what the scene's camera of that id sees at the place the scene's entity of that id "
	    "shows a "
	    "screen, or with - for the entity where the UI has <img src=\"screen:<place>\">, on a screen "
	    "of "
	    "that size in pixels, so many times a second, 20 unless said and 0 for every frame, with what "
	    "is "
	    "named of what costs the most: "
	    "screen_camera <entity> <place> <camera> <width> <height> [rate] [reflections] [soft_shadows] "
	    "[no_occlusion]",
	    [this](Console::Console &, std::span<const std::string> arguments) { ShowCamera(arguments); });
	m_console.RegisterCommand(
	    "volume",
	    "Sets a bus's volume and saves the settings, or says what the volumes are: volume [bus] [0 to "
	    "4], a bus being master, music, effects, ui or voice, or rooms for how loud rooms ring",
	    [this](Console::Console &console, std::span<const std::string> arguments)
	    {
		    if (!m_pAudio)
			    return;
		    if (arguments.empty())
		    {
			    for (const Audio::Bus bus : Audio::kBuses)
				    console.Print(
				        std::format("{} {:.2f}", Audio::BusName(bus), m_pAudio->BusVolume(bus)));
			    console.Print(std::format("{} {:.2f}", kRoomsVolume, m_pAudio->RoomsVolume()));
			    return;
		    }
		    const std::string &name = arguments[0];
		    const std::optional<Audio::Bus> bus = Audio::BusFromName(name);
		    if (!bus && name != kRoomsVolume)
		    {
			    console.PrintError(std::format("No bus is called '{}'", name));
			    return;
		    }
		    const auto now = [&] { return bus ? m_pAudio->BusVolume(*bus) : m_pAudio->RoomsVolume(); };
		    if (arguments.size() > 1)
		    {
			    const std::string &text = arguments[1];
			    const std::optional<float> volume = Core::ParseNumber<float>(text);
			    if (!volume || !(*volume >= 0.0f))
			    {
				    console.PrintError(std::format("'{}' is not a volume", text));
				    return;
			    }
			    if (bus)
				    m_pAudio->SetBusVolume(*bus, *volume);
			    else
				    m_pAudio->SetRoomsVolume(*volume);
			    m_settings->Values().SetNumber(VolumeKey(name), now());
			    SaveSettings();
		    }
		    console.Print(std::format("{} {:.2f}", name, now()));
	    });
	m_console.RegisterCommand(
	    "setting",
	    "Sets one of the player's display settings and keeps it, or says what they are and what this "
	    "run can have: setting [key] [value], as render.vsync off",
	    [this](Console::Console &console, std::span<const std::string> arguments)
	    { SayDisplaySetting(console, arguments); });
	m_console.RegisterCommand(
	    "music", "Starts or stops the music: music [on|off]",
	    [this](Console::Console &, std::span<const std::string> arguments)
	    {
		    if (!m_pAudio)
			    return;
		    const bool on =
		        arguments.empty() ? !m_pAudio->IsPlaying(m_pAudio->Music()) : arguments[0] != "off";
		    if (on)
			    m_pAudio->PlayMusic(kMusic, true, kMusicFadeSeconds);
		    else
			    m_pAudio->StopMusic(kMusicFadeSeconds);
	    });
	m_console.RegisterCommand(
	    "at",
	    "Says which entity's body is at a point of the window, from its top left, or at a pixel of a "
	    "screenshot brought down to that width; what is drawn and has no body is not seen: at <x> <y> "
	    "[width]",
	    [this](Console::Console &console, std::span<const std::string> arguments)
	    {
		    if (arguments.size() != 2 && arguments.size() != 3)
			    throw std::invalid_argument{"takes how far across and how far down, and a width"};
		    const std::optional<double> across = Core::ParseNumber<double>(arguments[0]);
		    const std::optional<double> down = Core::ParseNumber<double>(arguments[1]);
		    const std::uint32_t width =
		        arguments.size() == 3 ? Core::ParseNumber<std::uint32_t>(arguments[2]).value_or(0) : 0;
		    if (!across || !down || (arguments.size() == 3 && width == 0))
			    throw std::invalid_argument{"takes numbers, and a width of a pixel or more"};
		    console.Print(WhatIsAt({*across, *down}, width));
	    });
	m_console.RegisterCommand(
	    "screenshot",
	    "Writes the next frame to a PNG, with the UI over it, brought down to a width in pixels if one "
	    "is given: screenshot <file.png> [width]",
	    [this](Console::Console &, std::span<const std::string> arguments)
	    {
		    const std::uint32_t width =
		        arguments.size() == 2 ? Core::ParseNumber<std::uint32_t>(arguments[1]).value_or(0) : 0;
		    if (arguments.empty() || arguments.size() > 2 || (arguments.size() == 2 && width == 0))
			    throw std::invalid_argument{"takes the file to write, and how many pixels wide"};
		    m_pRenderer->RequestScreenshot(std::filesystem::absolute(arguments[0]), width);
	    });
	m_console.RegisterCommand(
	    "view",
	    "Paints the surfaces by a view or lays an overlay over the picture, as the Views panel and "
	    "cycle_debug_view do; alone, lists them all: view [<name> [on|off] | next | off | "
	    "set <overlay> <setting> <number> | mark <view> <right> <times> | key <on|off>]",
	    [this](Console::Console &console, std::span<const std::string> arguments)
	    {
		    const std::vector<std::string> lines = m_views.Command(arguments);
		    KeepViews();
		    for (const std::string &line : lines)
			    console.Print(line);
	    });
	m_console.RegisterCommand(
	    "costs",
	    "Lists what of the scene costs most, its totals against their marks first: costs [worst | "
	    "textures | triangles | draws | rays] [how many, 20]; unwanted [how many] lists the textures "
	    "larger than anything in this run has wanted; light <line | off> lights up a line of the last "
	    "list; mark <textures | triangles | draws | rays> <number, or MiB> sets what a scene may come "
	    "to",
	    [this](Console::Console &console, std::span<const std::string> arguments)
	    { ListCosts(console, arguments); });
	m_console.RegisterCommand(
	    "views",
	    "Keeps the views and overlays that are on as a set by a name, shows a set or forgets it, or "
	    "has the last ones there again at the next start; alone, lists the sets: views [keep <set> | "
	    "use <set> | forget <set> | again <on|off>]; what changes is kept in the settings",
	    [this](Console::Console &console, std::span<const std::string> arguments)
	    {
		    const std::vector<std::string> lines = m_views.SetsCommand(arguments);
		    KeepViews();
		    for (const std::string &line : lines)
			    console.Print(line);
	    });
	m_console.RegisterCommand(
	    "lod_threshold",
	    "Sets the pixels a level of detail's error may cover where it is drawn, or says what it is: "
	    "lod_threshold [pixels]",
	    [this](Console::Console &console, std::span<const std::string> arguments)
	    {
		    if (!arguments.empty())
		    {
			    const std::string &text = arguments[0];
			    const std::optional<float> pixels = Core::ParseNumber<float>(text);
			    if (!pixels)
				    throw std::invalid_argument{std::format("'{}' is not a number of pixels", text)};
			    m_pRenderer->SetLodThreshold(*pixels);
		    }
		    console.Print(std::format("{:.2f}", m_pRenderer->GetLodThreshold()));
	    });
	m_console.RegisterCommand(
	    "slow_frame",
	    "Sets the milliseconds past which a frame says in the log, at debug in frames, what took it, "
	    "or "
	    "says what they are: slow_frame [milliseconds]",
	    [this](Console::Console &console, std::span<const std::string> arguments)
	    {
		    if (!arguments.empty())
		    {
			    const std::string &text = arguments[0];
			    const std::optional<double> milliseconds = Core::ParseNumber<double>(text);
			    if (!milliseconds || !(*milliseconds >= 0.0))
				    throw std::invalid_argument{
				        std::format("'{}' is not a number of milliseconds", text)};
			    m_slowFrameMilliseconds = *milliseconds;
		    }
		    console.Print(std::format("{}", m_slowFrameMilliseconds));
	    });
	m_console.RegisterCommand(
	    "occlusion_culling",
	    "Leaves out the meshlets hidden behind what the view draws, or draws them, or says whether it "
	    "does, the frame the same either way: occlusion_culling [on|off]",
	    [this](Console::Console &console, std::span<const std::string> arguments)
	    {
		    if (!arguments.empty())
		    {
			    const std::optional<bool> on = Core::ParseSwitch(arguments[0]);
			    if (!on)
				    throw std::invalid_argument{"takes on or off"};
			    m_pRenderer->SetOcclusionCulling(*on);
		    }
		    console.Print(m_pRenderer->GetOcclusionCulling() ? "on" : "off");
	    });
	m_console.RegisterCommand(
	    "gpu_stills",
	    "Has the GPU choose the still things the view draws, or the CPU, or says whether the GPU does, "
	    "the "
	    "frame the same either way but where two depths tie: gpu_stills [on|off]",
	    [this](Console::Console &console, std::span<const std::string> arguments)
	    {
		    if (!arguments.empty())
		    {
			    const std::optional<bool> on = Core::ParseSwitch(arguments[0]);
			    if (!on)
				    throw std::invalid_argument{"takes on or off"};
			    m_pRenderer->SetStillsByGpu(*on);
		    }
		    console.Print(m_pRenderer->GetStillsByGpu() ? "on" : "off");
	    });
	m_console.RegisterCommand(
	    "fill_probes",
	    "Works out the light of the scene's probe volumes again, by its lamps as they are",
	    [this](Console::Console &, std::span<const std::string>) { m_pRenderer->FillProbes(); });
	m_console.RegisterCommand(
	    "cinematic_hair",
	    "Draws hair at its best, for a close-up, or everyday, or says which: cinematic_hair [on|off]",
	    [this](Console::Console &console, std::span<const std::string> arguments)
	    {
		    if (!arguments.empty())
		    {
			    const std::optional<bool> on = Core::ParseSwitch(arguments[0]);
			    if (!on)
				    throw std::invalid_argument{"takes on or off"};
			    SetCinematicHair(*on);
		    }
		    console.Print(m_pRenderer->GetCinematicHair() ? "on" : "off");
	    });
	m_console.RegisterCommand(
	    "fade_in",
	    "Sets how many seconds a model first drawn after its scene is shown takes to fade in, 0 for "
	    "none, or says what it is: fade_in [seconds]",
	    [this](Console::Console &console, std::span<const std::string> arguments)
	    {
		    if (!arguments.empty())
		    {
			    const std::string &text = arguments[0];
			    const std::optional<float> seconds = Core::ParseNumber<float>(text);
			    if (!seconds)
				    throw std::invalid_argument{std::format("'{}' is not a number of seconds", text)};
			    m_pRenderer->SetFadeInSeconds(*seconds);
		    }
		    console.Print(std::format("{:.2f}", m_pRenderer->GetFadeInSeconds()));
	    });
	m_console.RegisterCommand(
	    "exposure",
	    "Holds an exposure value over the scene's and any shot's, lets them have it again, or says "
	    "what it is: exposure [value|auto]",
	    [this](Console::Console &console, std::span<const std::string> arguments)
	    {
		    if (!arguments.empty())
		    {
			    const std::string &text = arguments[0];
			    const std::optional<float> value = Core::ParseNumber<float>(text);
			    if (text != "auto" && !(value && *value >= Scene::kLeastExposureValue &&
			                            *value <= Scene::kMostExposureValue))
				    throw std::invalid_argument{std::format(
				        "'{}' is neither auto nor an exposure value from {} to {}", text,
				        Scene::kLeastExposureValue, Scene::kMostExposureValue)};
			    m_heldExposure = value;
			    ShowExposure();
		    }
		    console.Print(
		        m_heldExposure ? std::format("{:.2f}, held", *m_heldExposure)
		                       : std::format("{:.2f}", m_pRenderer->GetFrameStats().exposureValue));
	    });
	m_console.RegisterCommand(
	    "render.ripples",
	    "Multiplies how steep all water's ripples are and how far apart, over what each material says, "
	    "for the run, or says by what: render.ripples [strength] [spacing], 1 1 being as they are",
	    [this](Console::Console &console, std::span<const std::string> arguments)
	    {
		    Render::Ripples ripples = m_pRenderer->GetRipples();
		    ReadWaterScale(arguments, 0, 0.0f, ripples.strength);
		    ReadWaterScale(arguments, 1, Render::kLeastRippleSpacing, ripples.spacing);
		    m_pRenderer->SetRipples(ripples);
		    console.Print(
		        std::format("strength {:.2f}, spacing {:.2f}", ripples.strength, ripples.spacing));
	    });
	m_console.RegisterCommand(
	    "render.swell",
	    "Multiplies how high the swell is of water whose material has one and how far apart its waves "
	    "are, for the run, or says by what: render.swell [height] [spacing], 1 1 being as they are",
	    [this](Console::Console &console, std::span<const std::string> arguments)
	    {
		    Render::SwellScale swell = m_pRenderer->GetSwell();
		    ReadWaterScale(arguments, 0, 0.0f, swell.height);
		    ReadWaterScale(arguments, 1, Render::kLeastRippleSpacing, swell.spacing);
		    m_pRenderer->SetSwell(swell);
		    console.Print(std::format("height {:.2f}, spacing {:.2f}", swell.height, swell.spacing));
	    });
	m_console.RegisterCommand(
	    "layer",
	    "Draws a layer of the scene or stops, as the Scene panel's Layers do, or says whether it is "
	    "drawn: layer <environment|traffic|effects> [on|off]",
	    [this](Console::Console &console, std::span<const std::string> arguments)
	    {
		    const entt::meta_any named =
		        arguments.empty() ? entt::meta_any{}
		                          : Reflect::EnumValue(entt::resolve<Scene::Layer>(), arguments[0]);
		    const auto *pLayer = named.try_cast<Scene::Layer>();
		    const std::optional<bool> on =
		        arguments.size() == 2 ? Core::ParseSwitch(arguments[1]) : std::nullopt;
		    if (pLayer == nullptr || arguments.size() > 2 || (arguments.size() == 2 && !on))
			    throw std::invalid_argument{"takes environment, traffic or effects, and on or off"};
		    if (on)
			    m_pScene->SetLayerVisible(*pLayer, *on);
		    console.Print(m_pScene->IsLayerVisible(*pLayer) ? "on" : "off");
	    });
	m_console.RegisterCommand(
	    "bodies",
	    "Draws the physics bodies of the frame the game picks in as Jolt has their shapes, as the "
	    "Views panel's Physics shapes does, or stops: bodies [on|off]",
	    [this](Console::Console &, std::span<const std::string> arguments)
	    { SwitchOverlay(kBodiesOverlay, arguments); });
	m_console.RegisterCommand(
	    "navigation",
	    "Draws where walkers may go in the frame the game picks in, round what stands there, and their "
	    "ways, or stops: navigation [on|off]",
	    [this](Console::Console &, std::span<const std::string> arguments)
	    {
		    SwitchOverlay(kNavigationOverlay, arguments);
		    if (m_views.OverlayOn(kNavigationOverlay))
			    LoadNavigation();
	    });
	m_console.RegisterCommand(
	    "sequence",
	    "Plays a cinematic in cinematics/ from a time in seconds, on the active camera, or stops "
	    "the one playing: sequence <name> [seconds] | stop",
	    [this](Console::Console &, std::span<const std::string> arguments)
	    {
		    if (arguments.empty() || arguments.size() > 2)
			    throw std::invalid_argument{"takes a sequence's name and a time, or stop"};
		    if (arguments[0] == "stop")
		    {
			    StopSequence();
			    return;
		    }
		    double from = 0.0;
		    if (arguments.size() == 2)
		    {
			    const std::string &text = arguments[1];
			    const std::optional<double> parsed = Core::ParseNumber<double>(text);
			    if (!parsed || !(*parsed >= 0.0))
				    throw std::invalid_argument{std::format("'{}' is not a time", text)};
			    from = *parsed;
		    }
		    PlaySequence(arguments[0], from);
	    });
	m_console.RegisterCommand(
	    "grade",
	    "Grades the frame by a .cube's table in grades/, by a strength from 0 to 1, cross-faded from "
	    "the grade before over a blend in seconds, or stops grading it: grade <name> [strength] "
	    "[blend] | off",
	    [this](Console::Console &, std::span<const std::string> arguments) { SetGrade(arguments); });
	m_console.RegisterCommand(
	    "orbit",
	    "Places the orbit camera at once, in radians and metres, about the target named, or the "
	    "scene's entity of that id, or the one it is on: orbit <yaw> <pitch> <distance> [target]",
	    [this](Console::Console &, std::span<const std::string> arguments)
	    { PlaceOrbitCamera(arguments); });
	m_console.RegisterCommand(
	    "shape",
	    "Sets a shape's weight by its name on the scene's entity of that id, over what its clip gives, "
	    "or gives it back to the clip, a control rig's control as ctrl.<control>: "
	    "shape <entity> <name> <weight> | off",
	    [this](Console::Console &, std::span<const std::string> arguments)
	    { SetShapeWeight(arguments); });
	m_console.RegisterCommand(
	    "tag",
	    "Holds a tag on the scene's entity of that id, which its control file and sounds read, or "
	    "lets "
	    "one hold on it go: tag <entity> <tag> [off]",
	    [this](Console::Console &, std::span<const std::string> arguments) { SetTag(arguments); });
	m_console.RegisterCommand(
	    "say",
	    "Says a line of dialogue from the scene's entity of that id, once, on the voice bus, its face "
	    "moved by its model's clip of the sound file's name: say <entity> <sound>",
	    [this](Console::Console &, std::span<const std::string> arguments) { SayLine(arguments); });
	m_console.RegisterCommand(
	    "cue",
	    "Sends a cue, which sounds, particles and the game answer, from the scene's entity of that id, "
	    "or from where the listener is: cue <name> [entity]",
	    [this](Console::Console &, std::span<const std::string> arguments) { SendCue(arguments); });
	m_console.RegisterCommand(
	    "rooms",
	    "Says how much of each room is heard here, or draws the rooms' and doors' boxes, or stops, or "
	    "sets how many sounds the walls give back, 0 for none: rooms [on|off|reflections <0 to 8>]",
	    [this](Console::Console &console, std::span<const std::string> arguments)
	    { ShowRooms(console, arguments); });
	m_console.RegisterCommand(
	    "ranks",
	    "Says which set of sound ranks is in force, which sounds it has places for now and which it "
	    "leaves out, what matters most first; or asks for a set over the level's, or for none, or goes "
	    "back to the level's: ranks [ask <set>|back]",
	    [this](Console::Console &console, std::span<const std::string> arguments)
	    { ChooseRanks(console, arguments); });
	m_console.RegisterCommand(
	    "helmet",
	    "Says which helmet the listener hears through, or has them put one on by its definition's "
	    "name, or take it off: helmet [<name>|off]",
	    [this](Console::Console &console, std::span<const std::string> arguments)
	    { WearHelmet(console, arguments); });
	m_console.RegisterCommand(
	    "headphones",
	    "Says whether each sound comes to the two ears from its own side, for whoever listens with "
	    "headphones, and by whose head, or sets and saves it: headphones [on|off|head <name>|size "
	    "<percent>|shadow <percent>], a head's size being how far apart in time its ears hear, and its "
	    "shadow how much quieter the far one is",
	    [this](Console::Console &console, std::span<const std::string> arguments)
	    { UseHeadphones(console, arguments); });
	m_console.RegisterCommand(
	    "locomotion",
	    "Sets the velocity, in metres a second on its model's axes (forward +Z), that the blend spaces "
	    "of the scene's entity of that id play by, or takes it away: locomotion <entity> <x> <y> <z> | "
	    "off",
	    [this](Console::Console &, std::span<const std::string> arguments)
	    { SetLocomotion(arguments); });
	m_console.RegisterCommand(
	    "decal",
	    "Lays a decal where something hits, half as many metres broad, on the scene's entity of that "
	    "id or "
	    "on nothing: decal <material> <half> <x> <y> <z> <normal x> <y> <z> [entity]",
	    [this](Console::Console &, std::span<const std::string> arguments) { LayDecal(arguments); });
	m_console.RegisterCommand(
	    "value",
	    "Sets a value the control file of the scene's entity of that id asks for, or takes it away: "
	    "value <entity> <name> <number> | off",
	    [this](Console::Console &, std::span<const std::string> arguments) { SetValue(arguments); });
	m_console.RegisterCommand(
	    "animation",
	    "Logs what the control file of the scene's entity of that id has it doing, and why it left "
	    "what it did before: animation <entity>",
	    [this](Console::Console &, std::span<const std::string> arguments)
	    {
		    if (arguments.size() != 1)
			    throw std::invalid_argument{"takes an entity"};
		    const std::vector<std::string> lines =
		        Scene::DescribeControl(m_pScene->Registry(), SceneEntity(arguments[0]));
		    if (lines.empty())
			    throw std::invalid_argument{std::format("'{}' has no control file", arguments[0])};
		    for (const std::string &line : lines)
			    Core::Log(Core::Severity::Info, kShell, "{}", line);
	    });
	m_console.RegisterCommand(
	    "look",
	    "Turns the look of the scene's entity of that id, as its control file has it, to a point in "
	    "its "
	    "model's space, in metres (+Z ahead), or lets it go: look <entity> <x> <y> <z> | off",
	    [this](Console::Console &, std::span<const std::string> arguments) { SetLook(arguments); });
	m_console.RegisterCommand(
	    "reach",
	    "Sends a limb its control file names, of the scene's entity of that id, to a point in its "
	    "model's space, in metres, or lets it go: reach <entity> <limb> <x> <y> <z> | off",
	    [this](Console::Console &, std::span<const std::string> arguments) { SetReach(arguments); });

	AddTellCommands(
	    m_console,
	    [this]
	    {
		    return Now{
		        .scene = SceneName(),
		        .step = World().Clock().Step(),
		        .paused = Paused(),
		        .documents = m_pUi ? m_pUi->ShownDocuments() : std::vector<std::string>{}};
	    },
	    [this] { return m_pUi.get(); });

	DevTools::RegisterThemeTypes();

	// The dev tools' palette, scale and mono console, as variables of their own: a dev on a 4K panel
	// and one on a laptop settle for one run's settings each, without a rebuild.
	m_console.BindVariables("dev", m_theme);

	Sim::RegisterTypes();
	RegisterSavesScreenTypes();
	RegisterSubtitlesScreenTypes();
	RegisterArrangeScreenTypes();
	RegisterModsScreenTypes();
	RegisterPanelTypes();
	AddOverlays();
	m_pGame->Register(*this);
	m_pGame->AddCommands(m_console, *this);
	RegisterFrameSystems();
}


void Application::RegisterFrameSystems()
{
	using Animation::AnimationPlayerComponent;
	using Animation::RotationAnimationComponent;
	using Animation::SkeletonComponent;
	using Ecs::Access;
	using Ecs::TickPhase;
	using Scene::CameraComponent;
	using Scene::LightComponent;
	using Scene::MeshComponent;
	using Scene::ParentComponent;
	using Scene::RigComponent;
	using Scene::TransformComponent;
	using Scene::WorldTransformComponent;

	m_frame.Register(
	    {"shell.input",
	     TickPhase::Input,
	     {},
	     {},
	     [this](entt::registry &, double)
	     {
		     m_debugDraw.Clear();
		     glfwPollEvents();
		     m_inputRead = std::chrono::steady_clock::now();
		     PollInput();
	     }});

	// The mouse's pick and what it is over, against the snapshots as last drawn; a game's commands
	// go here too.
	m_frame.Register(
	    {"shell.pick",
	     TickPhase::Commands,
	     {},
	     {},
	     [this](entt::registry &, double)
	     {
		     if (m_clicked)
			     Pick(*m_clicked);
		     m_clicked.reset();
		     Hover();
	     }});

	m_frame.Register(
	    {"sim.step",
	     TickPhase::Simulation,
	     {},
	     {},
	     [this](entt::registry &, double deltaTime)
	     {
		     // Beside the frame, what the last frame's steps made is shown from here on, the same
		     // snapshots the whole frame through.
		     PublishStep();

		     // A script loaded since the world started runs on the thread it was made on, so the world
		     // steps in the frame from then on (Game::StepsBesideFrame).
		     if (m_stepThread && m_pSession->Scripts().LoadedModules() != 0)
		     {
			     Core::Log(
			         Core::Severity::Warning, kShell,
			         "A script is loaded, so the world steps in the frame from now on rather than "
			         "beside "
			         "it");
			     m_stepThread.reset();
		     }
		     const double seconds = m_shownSteps.seconds ? m_shownSteps.seconds(deltaTime) : deltaTime;
		     m_stoodSeconds = seconds > 0.0 ? 0.0 : m_stoodSeconds + deltaTime;
		     if (!m_stepThread)
		     {
			     const int steps = m_simStepper->Advance(seconds);
			     JETTISON_PROFILE_PLOT("sim.steps", steps);
			     return;
		     }

		     // The steps run on their own thread until the next frame begins, or something reaches the
		     // world first (FinishStep); they are shown, even none, from the next frame's simulation
		     // phase, so every frame shows the world one frame on.
		     const int steps = m_simStepper->Accumulate(seconds);
		     JETTISON_PROFILE_PLOT("sim.steps", steps);
		     m_publishPending = true;
		     if (steps == 0)
			     return;
		     m_stepping = true;
		     m_stepThread->Start([this, steps] { m_simStepper->RunSteps(steps); });
	     }});

	// The shell's systems in each phase name the one before them, so a game's system put between two
	// of them (Game::RegisterFrame) leaves the rest in the order they are registered in here.
	m_frame.Register(
	    {"sim.sync",
	     TickPhase::Sync,
	     Access::Of<>().Writing<Scene::SimProxyComponent>(),
	     {},
	     [this](entt::registry &registry, double deltaTime)
	     {
		     const Sim::Snapshot &previous = m_simStepper->Previous();
		     const Sim::Snapshot &current = m_simStepper->Current();
		     m_shownTime = previous.time + (current.time - previous.time) * m_simStepper->Alpha();
		     Scene::SyncSimProxies(registry, previous, current, m_simStepper->Alpha(), deltaTime);
	     }});

	// Every frame, so the queue does not grow with events nothing turns into sound or UI; a game's
	// handlers replace this system.
	m_frame.Register(
	    {"sim.events",
	     TickPhase::Sync,
	     {},
	     {"sim.sync"},
	     [this](entt::registry &, double)
	     {
		     // Steps beside the frame give theirs as they are shown (PublishStep).
		     if (!m_stepThread)
			     TakeEvents();
	     }});

	// A group's file changed on the disk is read again as a script is, before the update that places
	// its parts, so they are drawn whole this frame.
	m_frame.Register(
	    {"scene.reload",
	     TickPhase::Presentation,
	     {},
	     {},
	     [this](entt::registry &, double)
	     {
		     if (ReloadDue(m_lastGroupPoll))
			     m_pScene->ReloadChangedGroups();
	     }});
	m_frame.Register(
	    {"scene.update",
	     TickPhase::Presentation,
	     Access::Of<TransformComponent, ParentComponent, MeshComponent>()
	         .Writing<
	             RotationAnimationComponent, AnimationPlayerComponent,
	             Animation::AnimationLayersComponent, Animation::ControlRigComponent, RigComponent,
	             SkeletonComponent, Scene::StillThingsComponent, Scene::ClipPlayerComponent,
	             Scene::NodePoseComponent, WorldTransformComponent, Animation::SpeechComponent,
	             Scene::LaidDecalComponent>(),
	     {"scene.reload"},
	     [this](entt::registry &registry, double deltaTime)
	     {
		     // Where each voice has got to, for the faces posed next.
		     if (m_pAudio)
			     m_soundSources.UpdateSpeech(registry, *m_pAudio);
		     m_clipEvents.clear();
		     m_sceneUpdateSystem->Update(registry, static_cast<float>(deltaTime), &m_clipEvents);
	     }});

	// After the world transforms, which the rigs follow, and before anything that reads the pose.
	m_frame.Register(
	    {"camera.rig",
	     TickPhase::Presentation,
	     Access::Of<WorldTransformComponent>()
	         .Writing<
	             Scene::OrbitCameraComponent, Scene::PilotCameraComponent,
	             Scene::CameraPoseComponent>(),
	     {"scene.update"},
	     [this](entt::registry &registry, double deltaTime)
	     {
		     DriveCameras(registry, deltaTime);
		     Scene::UpdateOrbitCameras(registry, deltaTime);
		     Scene::UpdatePilotCameras(registry, deltaTime);
	     }});

	// A cinematic over where the rigs left the camera, and what it shows over the frame.
	m_frame.Register(
	    {"camera.sequence",
	     TickPhase::Presentation,
	     Access::Of<
	         WorldTransformComponent, CameraComponent, Scene::SimProxyComponent,
	         Scene::CameraPoseComponent>()
	         .Writing<Scene::SequencePlayerComponent, Scene::LightLevelComponent>(),
	     {"camera.rig"},
	     [this](entt::registry &registry, double deltaTime)
	     {
		     m_sequenceEvents.clear();
		     const std::uint32_t height = std::max(m_pRenderer->FrameHeight(), 1u);
		     const Scene::LightMoment moment = Moment();
		     m_sequences->Update(
		         registry, deltaTime, &m_sequenceEvents,
		         static_cast<double>(m_pRenderer->FrameWidth()) / height,
		         moment.calm ? std::optional{moment.time} : std::nullopt);
		     ShowSequence(registry);
	     }});

	// The clothes of whoever the update posed, by how large they are in what the camera sees now.
	m_frame.Register(
	    {"scene.clothes",
	     TickPhase::Presentation,
	     Access::Of<
	         WorldTransformComponent, RigComponent, Scene::ForceFieldComponent, Scene::HiddenComponent,
	         Scene::RoomComponent, CameraComponent, Scene::CameraPoseComponent,
	         Scene::SequencePlayerComponent, Scene::PilotCameraComponent, Scene::OrbitCameraComponent>()
	         .Writing<SkeletonComponent, Animation::GarmentsComponent>(),
	     {"camera.sequence"},
	     [this](entt::registry &registry, double deltaTime)
	     {
		     const Render::CameraView view = Render::ActiveCameraView(registry);
		     const Scene::GarmentView seen{
		         view.position, std::tan(view.verticalFov / 2.0),
		         !m_clothesSeen || Render::ViewCut(m_clothesStep, *m_clothesSeen, view, deltaTime),
		         !m_display || m_display->ClothesMove()};
		     m_clothesSeen = view;
		     m_sceneUpdateSystem->UpdateGarments(
		         registry, static_cast<float>(deltaTime), Moment().time, &seen);
	     }});

	// The ground near where the camera is now, whichever of the above placed it. What it adds is placed
	// by the next frame's update.
	m_frame.Register(
	    {"terrain.stream",
	     TickPhase::Presentation,
	     {},
	     {"scene.clothes"},
	     [this](entt::registry &, double) { StreamTerrain(); }});

	// After the sequences, which light lamps, and before the cues their arcs send are answered.
	m_frame.Register(
	    {"light.sounds",
	     TickPhase::Presentation,
	     Access::Of<LightComponent, Scene::LightLevelComponent>()
	         .Writing<Audio::DrivenSoundComponent>(),
	     {"terrain.stream"},
	     [this](entt::registry &registry, double)
	     {
		     const Scene::LightMoment moment = Moment();
		     Audio::UpdateLightSounds(
		         registry, m_cues, moment, std::exchange(m_lightsHeardTo, moment.time));
	     }});

	// After all that is sent in the frame: the steps' events in the sync phase, the scene's update's
	// and the sequences'. After the cameras too, so the listener is where this frame's camera is.
	m_frame.Register(
	    {"cues.deliver",
	     TickPhase::Presentation,
	     Access::Of<
	         WorldTransformComponent, Scene::CameraPoseComponent, Scene::SequencePlayerComponent,
	         Scene::SimProxyComponent, ParentComponent, Animation::LocomotionComponent,
	         Cues::TagsComponent, Scene::RoomComponent, Scene::StructureComponent, Scene::AirComponent,
	         Audio::MattersComponent>()
	         .Writing<Scene::ParticleEmitterComponent>(),
	     {"light.sounds", "scene.update"},
	     [this](entt::registry &registry, double) { DeliverCues(registry); }});

	m_frame.Register(
	    {"pads.shake",
	     TickPhase::Presentation,
	     {},
	     {"cues.deliver"},
	     [this](entt::registry &, double deltaTime)
	     {
		     // An offscreen run has a window that never has the focus.
		     GLFWwindow *const window = m_pRenderer->GetGLFWWindow();
		     m_padMotors->Drive(
		         ShakePads(
		             deltaTime,
		             window != nullptr && glfwGetWindowAttrib(window, GLFW_FOCUSED) == GLFW_TRUE),
		         [this](std::uint8_t pad) { return m_glfwInput.PadPath(pad); });
	     }});

	// After the world transforms the sources follow.
	m_frame.Register(
	    {"audio.update",
	     TickPhase::Presentation,
	     Access::Of<
	         WorldTransformComponent, Scene::CameraPoseComponent, Scene::SequencePlayerComponent,
	         Scene::SimProxyComponent, ParentComponent, Scene::PlacementComponent,
	         Scene::StructureComponent, Audio::DrivenSoundComponent, Audio::MattersComponent,
	         Cues::TagsComponent>()
	         .Writing<Audio::SoundComponent>(),
	     {"pads.shake"},
	     [this](entt::registry &registry, double deltaTime) { UpdateAudio(registry, deltaTime); }});
	m_frame.Register(
	    {"shell.overlays",
	     TickPhase::Presentation,
	     {},
	     {"audio.update"},
	     [this](entt::registry &, double) { m_views.Draw(m_debugDraw); }});

	// Before the render, so a texture or material that finished loading, or reloaded, draws this
	// frame.
	m_frame.Register(
	    {"resource.update",
	     TickPhase::Presentation,
	     {},
	     {"shell.overlays"},
	     [this](entt::registry &, double)
	     {
		     m_pResources->Update(
		         m_prefetching ? Resource::ResourceManager::kNoLimit : kFinishingAFrame);
	     }});

	// A mod's script rebuilt while the game runs is loaded again, as the resources are, and only
	// where they are: not in a run with --frame-step, whose frames are the same every run.
	m_frame.Register(
	    {"scripts.reload",
	     TickPhase::Presentation,
	     {},
	     {"resource.update"},
	     [this](entt::registry &, double)
	     {
		     if (ReloadDue(m_lastScriptPoll))
			     Scripts().ReloadChanged();
	     }});

	// A program's SPIR-V rebuilt while the game runs is built again likewise, before the frame that
	// draws with it is recorded.
	m_frame.Register(
	    {"render.reload",
	     TickPhase::Presentation,
	     {},
	     {"scripts.reload"},
	     [this](entt::registry &, double)
	     {
		     if (ReloadDue(m_lastProgramPoll))
			     m_pRenderer->ReloadChangedPrograms();
	     }});
	m_frame.Register(
	    {"shell.ui",
	     TickPhase::Presentation,
	     {},
	     {"render.reload"},
	     [this](entt::registry &, double) { DrawUI(); }});

	// What is picked outlined, on the proxies the sync phase left (MarkScene).
	m_frame.Register(
	    {"shell.marks",
	     TickPhase::Presentation,
	     Access::Of<Scene::SimProxyComponent>().Writing<Scene::OutlineComponent>(),
	     {"shell.ui"},
	     [this](entt::registry &registry, double) { MarkScene(registry); }});

	// The game UI, from the snapshots the sync phase took in: the game's screen data (Game::UpdateUi),
	// then layout and drawing into the overlay.
	m_frame.Register(
	    {"ui.update",
	     TickPhase::Presentation,
	     Access::Of<
	         WorldTransformComponent, CameraComponent, Scene::CameraPoseComponent,
	         Scene::SequencePlayerComponent>(),
	     {"shell.marks"},
	     [this](entt::registry &registry, double deltaTime) { UpdateGameUi(registry, deltaTime); }});

	m_frame.Register(
	    {"render",
	     TickPhase::Render,
	     Access::Of<
	         MeshComponent, Scene::StillThingsComponent, WorldTransformComponent, SkeletonComponent,
	         CameraComponent, LightComponent, Scene::LightLevelComponent, Scene::FogComponent,
	         Scene::FogLevelComponent, Scene::OutlineComponent, Scene::MaskComponent,
	         Scene::ScreensComponent, Scene::ScreenCameraComponent, Scene::HalfCameraComponent>(),
	     {},
	     [this](entt::registry &registry, double deltaTime)
	     {
		     // The answer says whether this frame recreated the swapchain, which is the only sign
		     // of a handled resize the headless sequence can read: it has no way to see a window
		     // that resized without the engine noticing, and a resize the engine did not recreate
		     // a swapchain for is not one it handled.
		     const double presentationTime =
		         std::chrono::duration<double>(m_frameStart - m_loopStart).count();
		     static const Render::Overlay kNoOverlay;
		     HoldForModels();
		     ApplyFade();
		     m_pRenderer->SetDebugView(m_views.Painted());
		     m_pRenderer->HoldCulling(m_views.OverlayOn(kHeldOverlay));
		     if (Render::IsCostView(m_views.Painted()))
			     m_pRenderer->SetCosts(m_views.marks, PointerShare(m_arguments.offscreen));
		     std::vector<Render::ScreenSource> screens =
		         m_pUi ? m_pUi->Screens() : std::vector<Render::ScreenSource>{};
		     if (m_pFilms)
		     {
			     m_pFilms->Update(registry, deltaTime, m_pRenderer->SeenScreens());
			     m_pFilms->Show(screens);
		     }
		     if (m_recorder)
		     {
			     RenderRecorded(screens, presentationTime);
			     return;
		     }
		     m_frameResized = m_pRenderer->Render(
		         *m_pScene, m_debugDraw, m_pUi ? m_pUi->Overlay() : kNoOverlay, screens,
		         presentationTime);
	     }});

	// The level each character's control rigs evaluate at, the finest the renderer drew of its
	// authored levels: posing runs before the draw, so the draw's last choice, its hysteresis and what
	// had loaded included, is taken rather than worked out again beside it, which could differ.
	m_frame.Register(
	    {"shell.levels",
	     TickPhase::Render,
	     Access::Of<>().Writing<Animation::ControlRigComponent>(),
	     {"render"},
	     [this](entt::registry &registry, double)
	     {
		     for (auto &&[entity, controlRigs] : registry.view<Animation::ControlRigComponent>().each())
			     if (const auto level = m_pRenderer->DrawnLevel(entity))
				     controlRigs.level = static_cast<std::uint16_t>(*level);
	     }});

	// After the render, so the frame it judges is the one just submitted; its reload stage
	// replaces the scene, which nothing after it in the frame reads.
	m_frame.Register(
	    {"shell.smoke",
	     TickPhase::Render,
	     {},
	     {"shell.levels"},
	     [this](entt::registry &, double)
	     {
		     if (!m_smokeSequence)
			     return;
		     int width = 0;
		     int height = 0;
		     glfwGetWindowSize(m_pRenderer->GetGLFWWindow(), &width, &height);
		     m_smokeSequence->Advance(
		         m_frameResized, width, height, m_smokeWaits, SmokeSequence::Clock::now());
	     }});
	m_frame.Register(
	    {"shell.benchmark",
	     TickPhase::Render,
	     {},
	     {"shell.smoke"},
	     [this](entt::registry &, double)
	     {
		     if (m_arguments.benchmarkFrames != 0)
			     AdvanceBenchmark();
	     }});

	m_pGame->RegisterFrame(m_frame, *this);
	m_frame.Validate();
}


Application::~Application()
{
	// The lifecycle's last word: a shell that is going out of scope has to have released
	// everything it made, on the path that returns from Run() and on the one that throws out of
	// it. Shutdown() is noexcept and idempotent, so a loop that already tore down costs nothing.
	// An error that left the frame loop took the game from its player, as a crash does: its log is kept
	// as one.
	const bool brokeOff = m_state == State::Running;
	Shutdown();

	// The log is closed last, so what Run reports after the teardown is in the file too; then the
	// headless run's scratch directory, which holds it, goes.
	Core::ShutdownLogging();
	if (m_runLog && !brokeOff)
		m_runLog->EndedAsAsked();
	if (!m_scratchUser.empty())
	{
		std::error_code ignored;
		std::filesystem::remove_all(m_scratchUser, ignored);
	}
}


void Application::Run()
{
	if (m_arguments.describe)
	{
		DescribeContent();
		return;
	}
	if (m_arguments.check)
	{
		CheckContent();
		return;
	}
	Init();
	try
	{
		RunFrameLoop();
	}
	catch (const std::exception &e)
	{
		Core::Log(Core::Severity::Fatal, kShell, "The run ended by an error: {}", e.what());
		throw;
	}
	JudgeRun();
}


void Application::JudgeRun() const
{
	// A capture that was not written is a run that did not do what it was asked.
	if (m_screenshotsFailed != 0)
		throw std::runtime_error(
		    std::to_string(m_screenshotsFailed) + " screenshot(s) were not written (see the log)");

	// The verdict is read after teardown: the counters are the sequence's own, so nothing of the
	// engine has to stay alive to read them, and a run that fails the gate is a run that should
	// report on a device it has already released.
	if (m_smokeSequence && !m_smokeSequence->Passed())
		throw std::runtime_error(
		    "Model rendering smoke test did not complete its sequence (" + m_smokeSequence->Summary() +
		    ")");

	// Every frame's light assignment was read back and compared with the CPU's. A run in which no
	// cluster listed a light proved nothing about the assignment, so it fails as well.
	if (m_arguments.benchmarkFrames != 0)
		ReportBenchmark();
	if (m_smokeSequence && !m_passTimings.empty())
	{
		// What the run's frames cost the GPU, resizes and reload included, under the validation layer:
		// a record, not a budget, which the benchmark measures (docs/build-and-gates.md).
		std::string passes;
		for (const Render::PassTiming &timing : m_passTimings)
			passes += std::format(" {} {:.2f}", timing.name, timing.meanMs);
		Core::Log(
		    Core::Severity::Info, kShell, "GPU ms per pass over {} frames:{}", m_measuredFrames,
		    passes);
	}

	// A document RmlUi complained of, a stylesheet property it does not know or a variable it could
	// not find, draws on regardless; the gate does not let it.
	if (m_smokeSequence && m_uiProblems != 0)
		throw std::runtime_error(
		    "The game UI logged " + std::to_string(m_uiProblems) +
		    " warnings and errors (see the log)");

	// A sound that would not play, or a warning from miniaudio, is a sound the player would not hear.
	if (m_smokeSequence && m_audioProblems != 0)
		throw std::runtime_error(
		    "The audio logged " + std::to_string(m_audioProblems) +
		    " warnings and errors (see the log)");
	if (m_smokeSequence)
	{
		const Render::ClusterCheckTotals &checks = m_clusterChecks;
		Core::Log(
		    Core::Severity::Info, kShell,
		    "Cluster check: {} frames compared, {} with lights, {} disagreed; at most {} of {} "
		    "index entries and {} lights in a cluster",
		    checks.frames, checks.litFrames, checks.failures, checks.peakEntries,
		    Render::kRendererLightIndexCapacity, checks.peakClusterLights);
		if (checks.failures != 0)
			throw std::runtime_error(
			    "The cluster check failed in " + std::to_string(checks.failures) + " of " +
			    std::to_string(checks.frames) + " frames; the first: " + checks.firstFailure);
		if (checks.litFrames == 0)
			throw std::runtime_error(
			    "The cluster check compared " + std::to_string(checks.frames) +
			    " frames, and no cluster in any of them listed a light");

		// No meshlet draw is no failure: a device without mesh shaders, or --no-meshlets, draws
		// indexed. The smoke test asks for the line's instances where the path is on.
		const Render::MeshletCheckTotals &meshlets = m_meshletChecks;
		Core::Log(
		    Core::Severity::Info, kShell,
		    "Meshlet check: {} frames compared, {} instances, {} meshlets kept, {} hidden, {} "
		    "disagreed",
		    meshlets.frames, meshlets.instances, meshlets.kept, meshlets.hidden, meshlets.failures);
		if (meshlets.failures != 0)
			throw std::runtime_error(
			    "The meshlet check failed in " + std::to_string(meshlets.failures) + " of " +
			    std::to_string(meshlets.frames) + " frames; the first: " + meshlets.firstFailure);

		// Nor is a device that traces no rays, or --no-ray-tracing, whose run compares no frame.
		const Render::RayCheckTotals &rays = m_rayChecks;
		Core::Log(
		    Core::Severity::Info, kShell,
		    "Ray check: {} frames compared, {} rays, {} hit, {} agreed; {} structures built for "
		    "deformed draws, {} refitted; {} disagreed",
		    rays.frames, rays.pixels, rays.hits, rays.agreed, rays.builds, rays.refits, rays.failures);
		if (rays.failures != 0)
			throw std::runtime_error(
			    "The ray check failed at " + std::to_string(rays.failures) + " of " +
			    std::to_string(rays.pixels) + " pixels; the first frame's: " + rays.firstFailure);
	}
}


void Application::Init()
{
	m_state = State::Initialising;
	InitUser();
	if (m_arguments.record)
		m_recorder.emplace(*m_arguments.record, m_arguments.frameStep);
	InitResources();
	InitScene();

	// Before the UI, where a game's screen first lists the settings: rumble is one if there are shakes.
	InitRumble();
	InitRenderer();
	ReadViews();
	InitWindow();
	InitUi();
	InitAudio();

	// The headless run renders the dev tools, the demo window and the console: the UI path is part of
	// what the render test exercises, and an interactive run starts without it and asks for it with F1.
	m_showUI = m_arguments.smokeTest;
	m_devTools.showDemo = m_arguments.smokeTest;
	m_devTools.showConsole = m_arguments.smokeTest;
	if (m_arguments.smokeTest)
		m_views.TurnOverlay(kLightsOverlay, true);
#ifndef NDEBUG
	if (m_arguments.listen)
		m_pConsoleSocket = std::make_unique<ConsoleSocket>(m_userPaths.state / kConsoleSocketFile);
#endif
	m_state = State::Ready;
}


void Application::DescribeContent()
{
	FindUserPaths();
	InitResources();
	Sim::DefinitionRegistry presentation{m_assets};
	LoadPresentationDefinitions(presentation);
	m_console.Clear();
	m_console.Execute("help");
	std::vector<std::string> commands;
	for (Console::ConsoleLine &line : m_console.Lines())
		if (line.kind == Console::ConsoleLine::Kind::Output)
			commands.push_back(std::move(line.text));

	m_pGame->Publish(m_published);

	// The run's output, which the log on stderr is kept out of.
	std::cout << DescribeRun(
	    {m_windowTitle, m_pGame->DefaultScene(), m_pSession->Definitions(), presentation,
	     m_pSession->World(), m_published, Scripts().Offers(), std::move(commands)});
}


void Application::CheckContent()
{
	FindUserPaths();

	// Each once: the world and presentation read some definitions both, and scenes place one group.
	std::set<std::string> faults;
	m_told = [&faults](const std::string &fault)
	{
		if (faults.insert(fault).second)
			std::cout << fault << '\n';
	};
	bool started = true;
	try
	{
		InitResources();
	}
	catch (const Host::StartupError &error)
	{
		// After a definition's faults it is no more than their count, or what comes of them.
		started = false;
		if (faults.empty())
			m_told(error.what());
	}
	const auto refused = [this](const Serialise::FormatError &fault) { m_told(fault.what()); };
	Sim::DefinitionRegistry presentation{m_assets};
	presentation.TellFaults(refused);
	LoadPresentationDefinitions(presentation);
	for (const std::string &problem : ShakeProblems(presentation))
		m_told(problem);
	const std::size_t read = CheckFiles(m_assets, m_arguments.scenePath, m_told);
	m_told = {};
	if (faults.empty())
	{
		std::cout << std::format(
		    "Nothing is wrong with the definitions, the world they make or {} other files\n", read);
		return;
	}
	if (!started)
		std::cout << "The world was not made, which may have more to say once these are mended\n";
	throw std::runtime_error(std::format("Faults: {}", faults.size()));
}


void Application::LoadPresentationDefinitions(Sim::DefinitionRegistry &definitions) const
{
	LoadSoundDefinitions(definitions);
	definitions.Load<Shake>(kShakeDirectory, Serialise::FormatVersion{kShakeVersion});
	m_pGame->LoadDefinitions(definitions);
}


void Application::FindUserPaths()
{
	std::filesystem::path root;
	if (m_arguments.userDirectory)
		root = *m_arguments.userDirectory;
	else if (m_arguments.smokeTest)
	{
		std::string scratch =
		    (std::filesystem::temp_directory_path() / "jettison-smoke-XXXXXX").string();
		if (!::mkdtemp(scratch.data()))
			throw std::runtime_error(
			    "Failed to make a user directory for the headless run in " + scratch);
		root = scratch;
		m_scratchUser = root;
	}
	m_userPaths = root.empty()
	                  ? Platform::ResolvePaths(m_pGame->UserDirectoryName())
	                  : Platform::Paths{root / "data", root / "config", root / "state", root / "cache"};
}


void Application::InitUser()
{
	FindUserPaths();

	// The state directory holds the crash reports and the log (Platform::Paths): made first, 0700 as
	// the XDG directories below are, rather than with the umask's mode by whichever writes to it first.
	// A read-only one is no reason to refuse to play; what it costs is said once the log is open.
	std::string noState;
	try
	{
		Core::CreateDirectoriesDurably(m_userPaths.state, std::filesystem::perms::owner_all);
	}
	catch (const std::exception &e)
	{
		noState = e.what();
	}

	// Before anything else of the engine starts, so a crash in its start-up is reported too. A crash
	// directory that cannot be made costs the reports, said once the log is open, not the run.
	std::string noCrashReports;
	try
	{
		Platform::InstallCrashHandler(
		    {m_userPaths.state / "crashes",
		     std::format("{}, engine {}", m_windowTitle, Core::EngineVersion()),
		     {},
		     true});
	}
	catch (const std::runtime_error &e)
	{
		noCrashReports = e.what();
	}

	// The file is the player's to send with a report, so its failure to open costs the run no more than
	// a warning.
	try
	{
		m_runLog.emplace(RunLogPath(m_userPaths), m_userPaths.state / "crashes");
		Core::InitLogging(kRunLogMinimum, m_runLog->Path());
	}
	catch (const std::exception &e)
	{
		Core::Log(Core::Severity::Warning, kShell, "No log file: {}", e.what());
	}
	if (!noState.empty())
		Core::Log(Core::Severity::Warning, kShell, "The state directory was not made: {}", noState);
	if (!noCrashReports.empty())
		Core::Log(Core::Severity::Warning, kShell, "No crash reports: {}", noCrashReports);

	// The crashes since the last start, named once.
	for (const std::filesystem::path &crash :
	     Platform::TakeNewCrashReports(m_userPaths.state / "crashes"))
		Core::Log(
		    Core::Severity::Warning, kShell, "A run before this one crashed; its {} is {}",
		    crash.extension() == ".log" ? "log" : "report", crash.string());

	// The XDG specification has a directory it names made with mode 0700 when it does not exist yet.
	Core::CreateDirectoriesDurably(m_userPaths.userData, std::filesystem::perms::owner_all);
	Core::CreateDirectoriesDurably(m_userPaths.config, std::filesystem::perms::owner_all);
	m_settings.emplace(m_userPaths.config / "settings.yaml");
	m_settings->Load(m_input);
	if (const std::optional<std::string> levels = m_settings->Values().GetString(kLogLevelKey))
	{
		try
		{
			for (const Core::LogLevel &level : Core::ParseLogLevels(*levels))
				Core::SetLogLevel(level.category, level.minimum);
		}
		catch (const std::invalid_argument &e)
		{
			Core::Log(
			    Core::Severity::Warning, kShell, "The settings' {} was not taken: {}", kLogLevelKey,
			    e.what());
		}
	}
	m_display.emplace(m_arguments, m_settings->Values());
	m_glfwInput.SetJoysticks(&m_settings->Joysticks());

	// Nor does a test's run read the gamepad or the joysticks of the machine it is on.
	m_glfwInput.SetControllers(!m_arguments.smokeTest && m_arguments.frameStep <= 0.0);

	if (const std::optional<std::string> palette = m_settings->Values().GetString(kPaletteKey))
	{
		if (const std::optional<DevTools::Palette> named = PaletteNamed(*palette))
			m_theme.palette = *named;
		else
			Core::Log(
			    Core::Severity::Warning, kShell,
			    "The settings' palette '{}' is not one; the run is in {}", *palette,
			    DevTools::PaletteName(m_theme.palette));
	}
}


void Application::InitResources()
{
	if (m_assets.Mounts().empty())
	{
		// A start is told of in the list but for a test's run, which ends where it likes.
		if (m_arguments.check || m_arguments.describe)
			m_modList.LeaveFile();
		else if (!m_arguments.smokeTest && m_arguments.frameStep <= 0.0)
			m_modList.GuardStart();
		m_mods = MountAssets(
		    m_assets, m_arguments.assets, m_arguments.content, m_userPaths.userData,
		    m_userPaths.config / kModListFile, &m_modList);
	}
	m_pIoWorker = std::make_unique<Jobs::IoWorker>();
	m_pWorkers = std::make_unique<Jobs::WorkerPool>();

	// A fixed step's frames are the same every run only if each load ends on a frame the count sets,
	// and a reload would change one mid-run.
	Resource::ResourceOptions resourceOptions;
	if (m_arguments.frameStep > 0.0)
		resourceOptions = {.hotReload = false, .settleLoads = true};
	m_pResources = std::make_unique<Resource::ResourceManager>(m_assets, *m_pIoWorker, resourceOptions);
	m_hotReload = resourceOptions.hotReload;
	m_hotReloadPoll = resourceOptions.pollInterval;
	Animation::RegisterRigLoader(*m_pResources);
	Animation::RegisterClipFileLoader(*m_pResources);
	Animation::RegisterControlFileLoader(*m_pResources);
	Animation::RegisterBlendSpaceLoader(*m_pResources);
	Animation::RegisterClothLoader(*m_pResources);
	Animation::RegisterControlRigLoader(*m_pResources);
	Scene::RegisterSequenceLoader(*m_pResources);

	// Every type the shell uses, before the I/O worker's first load, which decodes materials, clips and
	// sequences through the reflection tables; and before the world, whose content may not start.
	Scene::RegisterSceneTypes();
	Geometry::RegisterMaterialTypes();
	Sim::RegisterSaveTypes();
	Host::RegisterWorldContentTypes();
	Audio::RegisterTypes();
	Audio::RegisterDuckRules();
	Audio::RegisterMusicPieces();
	Audio::RegisterSoundRanks();
	Audio::RegisterSurfaceSounds();
	Audio::RegisterRooms();
	Audio::RegisterStructures();
	RegisterShakeTypes();
	RegisterModTypes();

	// Its failure is a Host::StartupError, which names the phase and the source it was reading.
	// The session runs the mods' scripts, as the game's server does.
	Host::Options options{SessionMounts(m_assets), kSimStep, kSimSeed};
	options.scripts = Script::HostLimits{};
	options.parallelSystems = m_arguments.parallelSystems;
	if (m_told)
		options.refused = [this](const Serialise::FormatError &fault) { m_told(fault.what()); };
	m_pSession = std::make_unique<Host::Session>(
	    std::move(options), std::make_unique<ShellComposition>(std::move(m_pWorldGame)));
	m_areas = WithOwnAreas(m_pGame->Areas());
	HoldMods(m_modList, m_areas, Scripts(), nullptr);
	m_modSettings.emplace(m_userPaths.config / kModSettingsFile, Scripts());
	m_modFiles.emplace(m_assets, Scripts());
	m_modActions.emplace(
	    m_input, *m_settings, m_console, Scripts().Actions(),
	    [this](std::string_view script, Script::ActionPressed pressed)
	    {
		    if (!m_pModScreens)
			    throw std::invalid_argument{"there is no UI yet"};
		    m_pModScreens->Act(script, std::move(pressed));
	    });
	FollowWorld();
	if (m_pGame->StepsBesideFrame())
	{
		const std::size_t scripts = Scripts().LoadedModules();
		if (scripts == 0)
			m_stepThread.emplace();
		else
			Core::Log(
			    Core::Severity::Warning, kShell,
			    "The game asks for its world to step beside the frame, which its {} scripts rule out, "
			    "so it steps in the frame",
			    scripts);
	}
	m_sceneUpdateSystem.emplace(m_pResources.get(), m_pWorkers.get());
	m_sequences.emplace(*m_pResources);
	m_registrationClosed.emplace();
}


void Application::InitScene()
{
	m_pScene = std::make_unique<Scene::Scene>(m_pResources.get());
	Cues::SendTagsTo(m_pScene->Registry(), &m_cues);
	LoadScene();
	if (!m_arguments.saveScenePath.empty())
		m_pScene->Save(m_arguments.saveScenePath);
}


void Application::InitRenderer()
{
	Render::RendererOptions options;
#ifndef NDEBUG
	options.requireDebugMessenger = m_arguments.smokeTest;
#endif
	options.clusterCheck = m_arguments.smokeTest;
	options.meshletCheck = m_arguments.smokeTest;
	options.rayCheck = m_arguments.smokeTest;
	options.oneStepProbes = m_arguments.oneStepProbes;
	options.ambientOcclusion = m_arguments.ambientOcclusion;
	options.bloom = m_arguments.bloom;
	options.gpu = m_arguments.gpu;

	m_display->Fill(options);
	options.drawEveryFrame = m_arguments.frameStep > 0.0;
	options.pipelineDirectory = m_userPaths.cache;
	options.meshletPoolSlots = m_arguments.meshletPoolSlots;
	options.offscreen = m_arguments.offscreen;
	if (m_arguments.smokeTest)
	{
		options.windowWidth = kSmokeWindowWidth;
		options.windowHeight = kSmokeWindowHeight;
	}
	else
	{
		options.windowWidth = m_arguments.windowWidth.value_or(options.windowWidth);
		options.windowHeight = m_arguments.windowHeight.value_or(options.windowHeight);
	}
	m_pRenderer = Render::CreateRenderer(m_assets, *m_pResources, *m_pWorkers, std::move(options));
	m_pRenderer->Init();
	m_display->Started(*m_pRenderer);

	// What a recording draws has waited for all that loads, so nothing is seen to come late.
	if (m_recorder)
		m_pRenderer->SetFadeInSeconds(0.0f);
	if (m_arguments.best)
		m_pRenderer->SetLodThreshold(kBestLodThreshold);
	m_devTools.console.monoFace = m_pRenderer->ConsoleFace();

	// Named only here, once and for the desktop: a run with no one at it has no layout to keep.
	if (!m_arguments.offscreen && !m_arguments.smokeTest)
	{
		m_devToolsLayout = (m_userPaths.state / "dev-tools.ini").string();
		ImGui::GetIO().IniFilename = m_devToolsLayout.c_str();
	}
	BeginPrefetch();
}


void Application::InitWindow()
{
	GLFWwindow *const window = m_pRenderer->GetGLFWWindow();
	glfwSetWindowTitle(window, m_windowTitle.c_str());

	// The renderer has initialised the ImGui backend, whose callbacks the wheel's is installed over.
	m_glfwInput.Attach(window);
}


void Application::InitUi()
{
	m_pUi = std::make_unique<Ui::UiSystem>(
	    m_assets, static_cast<int>(m_pRenderer->FrameWidth()),
	    static_cast<int>(m_pRenderer->FrameHeight()), m_pResources.get());
	LoadShellFonts(*m_pUi);
	m_pUi->SetInput(m_input);
	m_pUi->SetSounds(
	    [this](const std::string &path)
	    {
		    if (m_pAudio)
			    m_pAudio->PlayFlat(path, Audio::Bus::Ui);
	    });

	// The desktop's clipboard, as the dev tools' ImGui backend uses it; an offscreen run has no window
	// and keeps the UI's own.
	if (GLFWwindow *const window = m_pRenderer->GetGLFWWindow())
		m_pUi->SetClipboard(
		    {[window]
		     {
			     const char *text = glfwGetClipboardString(window);
			     return std::string{text != nullptr ? text : ""};
		     },
		     [window](const std::string &text) { glfwSetClipboardString(window, text.c_str()); }});

	// The player's language: the setting; at the first start with none, the environment's locale's,
	// kept as the setting from then on. A test's run (the smoke test, a fixed frame step) reads the
	// base's on every machine until it is set.
	std::optional<std::string> language = m_settings->Values().GetString(kLanguageKey);
	if (!language && !m_arguments.smokeTest && m_arguments.frameStep <= 0.0)
	{
		language =
		    Ui::StringTable::LanguageOfLocale(MessagesLocale(), Ui::StringTable::Languages(m_assets));
		if (language)
		{
			try
			{
				m_settings->Values().Set(kLanguageKey, *language);
				SaveSettings();
			}
			catch (const std::exception &e)
			{
				// The run reads its language all the same; the next start chooses it again.
				Core::Log(Core::Severity::Warning, kShell, "The language is not kept: {}", e.what());
			}
		}
	}
	m_pUi->SetLanguage(language.value_or(std::string{Ui::StringTable::kBaseLanguage}));

	Ui::DataModel &saves = m_pUi->CreateDataModel("saves");
	m_pSavesModel = &saves;
	saves.Bind("screen", &m_savesScreen);
	saves.BindEvent(
	    "load",
	    [this](const Rml::VariantList &arguments)
	    {
		    if (!arguments.empty() && LoadFrom(arguments[0].Get<std::string>()))
			    ShowSaves(false);
	    });
	m_savesDocument = m_pUi->LoadDocument("ui/saves.rml");

	// Shown for the whole run, empty while nothing is said: showing one takes the keyboard's focus,
	// which a line must not take from a text field.
	m_pSubtitles = std::make_unique<Ui::Subtitles>(m_assets, m_pUi->Strings());
	m_pSubtitlesModel = &m_pUi->CreateDataModel("subtitles");
	m_pSubtitlesModel->Bind("screen", &m_subtitlesScreen);
	m_hasSubtitlesDocument = m_assets.Exists(kSubtitlesDocument);
	if (m_hasSubtitlesDocument)
		m_pUi->Show(m_pUi->LoadDocument(kSubtitlesDocument));

	// The headless run shows the screens from its first frame, so the overlay's path is drawn in every
	// stage the render test walks, and the save stage lists its save on one of them.
	ShowSaves(m_arguments.smokeTest);
	m_pGame->Publish(m_published);
	m_pUi->Publish(m_published);
	m_pPanels = std::make_unique<HudPanels>(
	    *m_pUi, m_settings->Values(),
	    [this]
	    {
		    try
		    {
			    SaveSettings();
		    }
		    catch (const std::exception &e)
		    {
			    Core::Log(
			        Core::Severity::Warning, kShell, "The panels' places are not kept: {}", e.what());
		    }
	    });
	m_pModScreens = std::make_unique<ModScreens>(*m_pUi, m_assets, Scripts(), *m_pPanels);
	m_pModsScreen = std::make_unique<ModsScreen>(*m_pUi, m_modList, m_assets, m_input, WaysOfMods());
	HoldMods(m_modList, m_areas, Scripts(), m_pModScreens.get());
	m_pGame->OpenUi(*m_pUi, *this);
	m_pModScreens->ReadPanels();
	if (!m_modList.Doubted().empty() && !m_arguments.smokeTest && m_arguments.frameStep <= 0.0)
		ShowMods(true);
}


void Application::InitAudio()
{
	Audio::AudioOptions options;
	// An unheard fixed-step run mixes each frame's time itself (UpdateAudio), so a voice, and the face
	// that follows it, is where the frame has it however long the frame took to draw.
	if (m_arguments.smokeTest || m_arguments.noSound)
		options.output = m_arguments.frameStep > 0.0 ? Audio::Output::None : Audio::Output::Null;
	else if (
	    m_arguments.jack ||
	    (m_settings && m_settings->Values().GetString(kOutputSetting) == kJackOutput))
		options.output = Audio::Output::Jack;
	m_mixesFrames = options.output == Audio::Output::None;

	// After the world's session has registered every event type, in the resources stage: a definition
	// naming an event Reflect does not know is refused here, by name.
	m_soundDefinitions.emplace(m_assets);
	LoadSoundDefinitions(*m_soundDefinitions);
	options.duckRules = Audio::DuckRules(*m_soundDefinitions);
	options.pieces = Audio::MusicPiecesOf(*m_soundDefinitions);
	options.surfaces = Audio::SurfaceSoundsOf(*m_soundDefinitions);
	options.soundRanks = Audio::SoundRankSetsOf(*m_soundDefinitions);
	options.helmets = Audio::HelmetSoundsOf(*m_soundDefinitions);
	m_pAudio = std::make_unique<Audio::AudioSystem>(m_assets, options);
	TakeLevelRanks();
	for (const Audio::Bus bus : Audio::kBuses)
		m_pAudio->SetBusVolume(bus, SettingVolume(Audio::BusName(bus)));
	m_pAudio->SetRoomsVolume(SettingVolume(kRoomsVolume));
	if (const std::optional<double> sounds =
	        m_settings ? m_settings->Values().GetNumber(kReflectionsSetting) : std::nullopt)
		m_pAudio->SetReflected(
		    static_cast<std::size_t>(std::max(0.0, std::min(*sounds, double{Audio::kMostReflected}))));
	if (m_settings)
		m_pAudio->SetHead(SavedHead(m_settings->Values()));
	if (m_settings && m_settings->Values().GetBool(kHeadphonesSetting).value_or(false))
		m_pAudio->SetHeadphones(true);

	m_eventSounds.emplace(*m_soundDefinitions);
	for (const std::string &name : m_eventSounds->CueNames())
		m_cues.Listen(
		    name,
		    [this, name](const Cues::Cue &cue)
		    {
			    m_eventSounds->Answer(
			        name, cue,
			        {*m_pAudio, m_pScene->Registry(),
			         [this](entt::entity entity) { return ShownAt(entity); }});
		    });
	m_drivenSounds.emplace(*m_soundDefinitions);
	m_rooms.emplace(*m_soundDefinitions, m_pResources.get());
	m_pAudio->SetRoomWays([this](const glm::dvec3 &sound, std::uint64_t before)
	                      { return m_rooms->WayFrom(sound, before); });
	m_pAudio->SetSoundWays([this](const glm::dvec3 &sound) { return m_rooms->WayOf(sound); });
	m_pAudio->SetObstruction(
	    [this](const glm::dvec3 &listener, const glm::dvec3 &sound, entt::entity emitter)
	    { return SoundObstructed(listener, sound, emitter); });
	Core::Log(
	    Core::Severity::Info, kShell, "{} event sounds for {} cues", m_eventSounds->Sounds(),
	    m_eventSounds->CueNames().size());

	// Content with no music, as the engine with none runs, starts in silence and says nothing.
	if (m_assets.Find(kMusic))
		m_pAudio->PlayMusic(kMusic);

	// A fixed-step run's films keep the presentation's clock, so a capture's picture is the same.
	m_pFilms = std::make_unique<Video::Films>(m_assets, m_pAudio.get(), m_arguments.frameStep > 0.0);
}


void Application::InitRumble()
{
	Sim::DefinitionRegistry definitions{m_assets};
	definitions.Load<Shake>(kShakeDirectory, Serialise::FormatVersion{kShakeVersion});
	m_rumble.emplace(definitions);
	m_padMotors.emplace();
	for (const std::string &name : m_rumble->CueNames())
		m_cues.Listen(
		    name,
		    [this, name](const Cues::Cue &cue)
		    {
			    if (const std::optional<std::uint8_t> pad = PadOf(m_pGame->Feels(cue), m_input))
				    m_rumble->Answer(name, cue, *pad);
		    });
}


std::optional<std::string_view> Application::SoundObstructed(
    const glm::dvec3 &listener, const glm::dvec3 &sound, entt::entity emitter) const
{
	const std::optional<PickSpace> space = m_pPicker ? m_pGame->PickIn(*this) : std::nullopt;
	if (!space)
		return std::nullopt;
	return Obstruction{*m_pPicker,
	                   m_simStepper->Previous(),
	                   m_simStepper->Current(),
	                   m_simStepper->Alpha(),
	                   space->frame,
	                   m_listenerBody}(listener, sound, emitter);
}


void Application::HearOutdoors(
    const entt::registry &registry, const glm::dvec3 &listener, std::span<const Audio::HeardRoom> rooms)
{
	m_pAudio->SetRooms(rooms);
	m_pAudio->SetStructure(m_rooms->Structure());
	std::optional<Acoustics::AirState> air;
	for (const auto [entity, component] : registry.view<const Scene::AirComponent>().each())
		air = {component.celsius, component.humidity, component.kilopascals};
	m_pAudio->SetAir(air);

	// Within a room nothing answers, so nothing is looked for.
	const bool outdoors =
	    std::ranges::none_of(rooms, [](const Audio::HeardRoom &room) { return room.share >= 1.0f; });
	const std::optional<PickSpace> space =
	    air && outdoors && m_pPicker ? m_pGame->PickIn(*this) : std::nullopt;
	Audio::EchoRay ray;
	if (space)
		ray = [this, frame = space->frame](
		          const glm::dvec3 &from, const glm::dvec3 &way,
		          double metres) -> std::optional<Audio::EchoHit>
		{
			const std::optional<Physics::CastHit> hit = m_pPicker->CastRay(
			    m_simStepper->Previous(), m_simStepper->Current(), m_simStepper->Alpha(), frame, from,
			    way, metres, {.ignore = m_listenerBody});
			if (!hit)
				return std::nullopt;
			return Audio::EchoHit{hit->distance, glm::dvec3{hit->normal}};
		};
	m_pAudio->SetEchoes(m_echoes.Look(listener, ray));
}


float Application::SettingVolume(std::string_view name)
{
	if (!m_settings)
		return 1.0f;
	return static_cast<float>(m_settings->Values().GetNumber(VolumeKey(name)).value_or(1.0));
}


void Application::StreamTerrain()
{
	const entt::registry &registry = m_pScene->Registry();
	for (const auto [camera, player] : registry.view<const Scene::SequencePlayerComponent>().each())
		for (const glm::dvec3 &place : player.ahead)
			Scene::ReadyTerrain(*m_pScene, *m_pResources, place);
	const entt::entity half = Scene::HalfCamera(registry);
	Scene::StreamTerrain(
	    *m_pScene, *m_pResources, Render::ActiveCameraView(registry).position,
	    half != entt::null ? std::optional{Render::CameraViewOf(registry, half).position}
	                       : std::nullopt);
}


void Application::DeliverCues(const entt::registry &registry)
{
	if (m_pAudio)
	{
		const Render::CameraView view = Render::ActiveCameraView(registry);
		const Scene::Carried carried = Scene::CameraCarriedBy(registry, Scene::ActiveCamera(registry));
		m_listenerBody = carried.simEntity;
		m_pAudio->SetListener(view.position, view.orientation, carried.velocity);
		HearOutdoors(registry, view.position, m_rooms->At(registry, view.position));
	}
	std::optional<Footing> footing;
	if (!m_clipEvents.empty() && m_pPicker)
		if (const std::optional<PickSpace> space = m_pGame->PickIn(*this))
			footing.emplace(
			    *m_pPicker, m_simStepper->Previous(), m_simStepper->Current(), m_simStepper->Alpha(),
			    space->frame);
	for (const Scene::ClipEventFired &event : m_clipEvents)
		SendClipEvent(m_cues, registry, event, footing ? &*footing : nullptr);

	// A sequence's of no role is of no entity, so its sounds are flat: the shot's, not a place's.
	for (const Scene::SequenceEventFired &event : m_sequenceEvents)
		m_cues.Send({.name = event.name, .entity = event.entity});
	HearForEmitters(registry);
	m_cues.Deliver();
}


PadLevels Application::ShakePads(double seconds, bool focused)
{
	if (!focused || Paused())
		m_rumble->Stop();
	return m_rumble->Update(seconds, m_display ? m_display->Rumble() : 1.0f);
}


bool Application::Paused() const
{
	return m_stoodSeconds > kPausedSeconds;
}


void Application::HearForEmitters(const entt::registry &registry)
{
	for (const auto [entity, emitter] : registry.view<const Scene::ParticleEmitterComponent>().each())
		if (!emitter.burstOn.empty() && m_burstCues.insert(emitter.burstOn).second)
			m_cues.Listen(
			    emitter.burstOn, [this, name = emitter.burstOn](const Cues::Cue &cue)
			    { Scene::PulseEmitters(m_pScene->Registry(), name, cue); });
}


Scene::LightMoment Application::Moment() const
{
	return {
	    std::chrono::duration<double>(m_frameStart - m_loopStart).count(),
	    m_pRenderer->GetReduceFlashing()};
}


void Application::UpdateAudio(entt::registry &registry, double deltaTime)
{
	if (!m_pAudio)
		return;
	m_eventSounds->UpdateLoops(registry, *m_pAudio);
	m_soundSources.Update(registry, *m_pAudio);
	m_drivenSounds->Update(registry, *m_pAudio, deltaTime);
	m_pAudio->Update();
	if (m_mixesFrames)
	{
		const std::size_t frames =
		    m_recorder ? m_recorder->SoundFrames()
		               : static_cast<std::size_t>(std::llround(deltaTime * Audio::kMixRate));
		m_mixed.resize(Audio::kMixChannels * frames);
		m_pAudio->Mix(m_mixed);
		if (m_recorder)
			m_recorder->TakeSound(m_mixed);
	}
}


std::optional<glm::dvec3> Application::ShownAt(entt::entity entity) const
{
	const std::optional<Sim::Transform> at = Sim::Interpolate(
	    m_simStepper->Previous(), m_simStepper->Current(), entity, m_simStepper->Alpha());
	return at ? std::optional{at->position} : std::nullopt;
}


void Application::ShowSaves(bool shown)
{
	m_showSaves = shown;
	if (!m_pUi)
		return;
	if (!shown)
	{
		m_pUi->Hide(m_savesDocument);
		return;
	}
	SavesScreen screen = BuildSavesScreen(m_assets);
	if (screen != m_savesScreen)
	{
		m_savesScreen = std::move(screen);
		m_pSavesModel->Changed("screen");
	}
	m_pUi->Show(m_savesDocument);
}


void Application::FeedGameUi()
{
	GLFWwindow *const window = m_pRenderer->GetGLFWWindow();
	const std::vector<WindowEvent> events = m_glfwInput.TakeEvents();
	const bool imguiMouse = ImGui::GetCurrentContext() != nullptr && ImGui::GetIO().WantCaptureMouse;
	const bool imguiKeyboard =
	    ImGui::GetCurrentContext() != nullptr && ImGui::GetIO().WantCaptureKeyboard;

	// The UI is laid out in the frame's pixels, and the cursor is in the window's, which differ on a
	// scaled display.
	int windowWidth = 0;
	int windowHeight = 0;
	glfwGetWindowSize(window, &windowWidth, &windowHeight);
	const glm::dvec2 scale{
	    windowWidth > 0 ? static_cast<double>(m_pRenderer->FrameWidth()) / windowWidth : 1.0,
	    windowHeight > 0 ? static_cast<double>(m_pRenderer->FrameHeight()) / windowHeight : 1.0};
	m_sceneMouse.Clear();
	for (const WindowEvent &event : events)
	{
		NoteKeyboardPass();
		const bool mouse =
		    event.kind == WindowEvent::Kind::MouseButton || event.kind == WindowEvent::Kind::Wheel;
		const bool given =
		    GivenToUi(event, m_input.Listening(), m_uiKeys) && !(mouse && m_glfwInput.Held());
		const bool overUi =
		    m_pUi && given && !(mouse ? imguiMouse : imguiKeyboard) && FeedRml(*m_pUi, event, scale);
		m_sceneMouse.Take(event, imguiMouse || overUi);
	}
	NoteKeyboardPass();
	if (!m_pUi)
		return;

	// Each button and wheel event moved RmlUi's cursor to where it was then; the hover is where the
	// cursor is now.
	glm::dvec2 cursor{0.0};
	glfwGetCursorPos(window, &cursor.x, &cursor.y);
	if (imguiMouse || m_glfwInput.Held())
		m_pUi->MouseLeave();
	else
	{
		const glm::vec2 position{cursor * scale};
		m_pUi->MouseMove(static_cast<int>(position.x), static_cast<int>(position.y), 0);
	}
}


void Application::NoteKeyboardPass()
{
	if (!m_pUi || std::exchange(m_keyboardPasses, m_pUi->KeyboardPasses()) == m_pUi->KeyboardPasses())
		return;
	m_uiKeys.Withhold();
	m_input.Withhold();
}


void Application::PollArranging(double deltaTime)
{
	if (!m_pPanels->Arranging())
		return;
	const auto pressed = [this](Input::ActionId action) { return m_input.WasPressedThisFrame(action); };
	if (pressed(m_actions.windowNext))
		m_pPanels->Choose(1);
	if (pressed(m_actions.windowPrevious))
		m_pPanels->Choose(-1);
	if (pressed(m_actions.arrangeHide))
		m_pPanels->ToggleHidden();
	if (pressed(m_actions.arrangePutBack))
		m_pPanels->PutBack();

	// Density-independent pixels a second: across a 1080p screen in five, and a few pixels for a tap.
	constexpr double kSpeed = 360.0;
	const glm::vec2 by = m_input.Vector(m_actions.arrangeMove) * static_cast<float>(kSpeed * deltaTime);
	if (m_input.IsPressed(m_actions.arrangeSize))
		m_pPanels->Size(by);
	else
		m_pPanels->Move(by);
	if (pressed(m_actions.windowClose))
		m_pPanels->Arrange(false);
}


void Application::PollModWindows()
{
	if (!m_pModScreens)
		return;
	const auto pressed = [this](Input::ActionId action) { return m_input.WasPressedThisFrame(action); };
	if (pressed(m_actions.arrange))
		m_pPanels->Arrange(!m_pPanels->Arranging());
	if (m_pPanels->Arranging())
		return;
	if (pressed(m_actions.takeWindow))
	{
		if (m_pUi->ModHasKeyboard())
			m_pUi->ReturnKeyboard();
		else
			m_pUi->TakeKeyboard();
		return;
	}
	if (!m_pUi->ModHasKeyboard() && !ModsShown())
		return;
	if (pressed(m_actions.windowClose))
	{
		if (m_pUi->ModHasKeyboard())
			m_pModScreens->CloseFront();
		else
			m_pModsScreen->Back();
		return;
	}
	using namespace Rml::Input;
	const auto press = [&](Input::ActionId action, KeyIdentifier key, int modifiers = 0)
	{
		if (!pressed(action))
			return;
		m_pUi->Key(key, true, modifiers);
		m_pUi->Key(key, false, modifiers);
	};
	press(m_actions.windowUp, KI_UP);
	press(m_actions.windowDown, KI_DOWN);
	press(m_actions.windowLeft, KI_LEFT);
	press(m_actions.windowRight, KI_RIGHT);
	press(m_actions.windowChoose, KI_RETURN);
	press(m_actions.windowNext, KI_TAB);
	press(m_actions.windowPrevious, KI_TAB, KM_SHIFT);
}


bool Application::ReloadDue(std::chrono::steady_clock::time_point &lastPoll) const
{
	const auto now = std::chrono::steady_clock::now();
	if (!m_hotReload || now - lastPoll < m_hotReloadPoll)
		return false;
	lastPoll = now;
	return true;
}


void Application::ShowSubtitles(const entt::registry &registry, double deltaTime)
{
	const SubtitleSettings settings = m_display ? m_display->Subtitles() : SubtitleSettings{};
	m_pSubtitles->Show(settings.speech, settings.captions);
	UpdateSubtitles(
	    *m_pSubtitles, m_pAudio.get(), m_pFilms.get(), Render::ActiveCameraView(registry),
	    static_cast<double>(m_pRenderer->FrameWidth()) / m_pRenderer->FrameHeight(), deltaTime);
	SubtitlesScreen screen = BuildSubtitlesScreen(*m_pSubtitles, settings);
	if (screen == m_subtitlesScreen)
		return;
	m_subtitlesScreen = std::move(screen);
	m_pSubtitlesModel->Changed("screen");
}


void Application::UpdateGameUi(const entt::registry &registry, double deltaTime)
{
	if (!m_pUi)
		return;
	const glm::ivec2 size{
	    static_cast<int>(m_pRenderer->FrameWidth()), static_cast<int>(m_pRenderer->FrameHeight())};
	if (size != m_uiSize)
	{
		float scaleX = 1.0f;
		float scaleY = 1.0f;
		glfwGetWindowContentScale(m_pRenderer->GetGLFWWindow(), &scaleX, &scaleY);
		m_pUi->SetSize(size.x, size.y, scaleY);
		m_uiSize = size;
	}

	// A document or stylesheet changed on the disk is read again where the scripts are, before the game
	// fills its screens, so it draws this frame.
	if (ReloadDue(m_lastUiPoll))
	{
		m_pUi->ReloadChanged();
		m_pModScreens->ReadPanels();
	}
	m_pUi->ShowDebugger(m_showUI && m_devTools.showUiDebugger);

	ShowSubtitles(registry, deltaTime);
	m_pGame->UpdateUi(*this);
	const double presentationTime = std::chrono::duration<double>(m_frameStart - m_loopStart).count();
	PollArranging(deltaTime);
	m_pModsScreen->Update();
	if (m_modMidi)
		m_modMidi->Deliver(m_loopStart);
	m_pModScreens->Deliver(presentationTime);
	m_modSettings->Update(presentationTime);
	m_pPanels->Update();
	m_pUi->SetGameTime(m_shownTime);
	m_pUi->Update(presentationTime);
}


void Application::RunFrameLoop()
{
	m_state = State::Running;

	// The sequence's frames, and its watchdog, start here: the window is on screen, the scene is
	// loaded, and the frames it counts are the frames of the run it is testing.
	if (m_arguments.smokeTest)
		m_smokeSequence = std::make_unique<SmokeSequence>(MakeSmokeActions(), CanIconifyWindow());
	m_frameClock.Tick();
	m_loopStart = Time::RealClock::Clock::now();
	m_frameStart = m_loopStart;
	for (const RunCommand &command : m_arguments.commands)
		if (command.frame == 0 && !command.simulationSeconds)
			RunCommandLine(command.line);
		else
			m_pendingCommands.push_back(command);

	// Until so many frames are drawn with the mods there are, a run that ends is a start that did not
	// finish, by which the next doubts what was turned on last.
	constexpr int kStartFrames = 120;
	for (int frames = 0; !glfwWindowShouldClose(m_pRenderer->GetGLFWWindow()); ++frames)
	{
		if (frames == kStartFrames)
			m_modList.FinishStart();
		Tick();
	}
	m_modList.FinishStart();
	FinishRun();
	Shutdown();
}


void Application::FinishRun()
{
	// Steps under way beside the last frame: one that failed fails the run, as it would have the next
	// frame.
	PublishStep();

	if (m_recorder)
		TakeSamples(true);

	// The last frames' checks, times and screenshots are in the totals once it has finished.
	m_pRenderer->Finish();
	if (m_recorder)
		m_recorder->Finish();
	m_screenshotsFailed = m_pRenderer->ScreenshotsFailed();
	if (!m_arguments.screenshotPath.empty() && !m_screenshotTaken)
	{
		Core::Log(
		    Core::Severity::Error, kShell, "The run ended before the frame {} was to be of",
		    m_arguments.screenshotPath.string());
		++m_screenshotsFailed;
	}
	m_clusterChecks = m_pRenderer->GetClusterChecks();
	m_meshletChecks = m_pRenderer->GetMeshletChecks();
	m_rayChecks = m_pRenderer->GetRayChecks();
	m_passTimings = m_pRenderer->GetPassTimings();
	m_benchmarkAmbientOcclusion = m_pRenderer->GetAmbientOcclusion();
	m_frameStats = m_pRenderer->GetFrameStats();
	m_measuredFrames = m_pRenderer->GetMeasuredFrames();
	m_deviceName = m_pRenderer->DeviceName();
	m_frameWidth = m_pRenderer->FrameWidth();
	m_frameHeight = m_pRenderer->FrameHeight();
	m_uiProblems = m_pUi ? m_pUi->Problems() : 0;
	m_audioProblems = m_pAudio ? m_pAudio->Problems() : 0;
}


void Application::RunCommandLine(const std::string &line)
{
	const Profile::ScopedEvent event{"commands", line};
	const std::uint64_t errors = m_console.ErrorsPrinted();
	m_console.Execute(line);
	if (m_console.ErrorsPrinted() != errors)
	{
		// A mistake of the caller's, which is no crash to keep the log of.
		if (m_runLog)
			m_runLog->EndedAsAsked();
		throw std::runtime_error(std::format("--run '{}': {}", line, m_console.LastError()));
	}
}


void Application::RenderRecorded(std::span<const Render::ScreenSource> screens, double presentationTime)
{
	m_recorder->See(Render::ActiveCameraView(m_pScene->Registry()));

	// A layer the UI saves is drawn once, in the frame that has it.
	static const Render::Overlay kNoOverlay;
	const Render::Overlay &overlay = m_pUi ? m_pUi->Overlay() : kNoOverlay;
	const std::optional<Render::FrameSample> &sample = m_recorder->Tick().sample;
	const bool saves =
	    Render::SavesLayer(overlay) ||
	    std::ranges::any_of(
	        screens, [](const Render::ScreenSource &screen)
	        { return screen.overlay != nullptr && Render::SavesLayer(*screen.overlay); });
	if (!sample && !saves)
	{
		if (m_recorder->Tick().skipped)
			m_pRenderer->SkipFrame(*m_pScene, presentationTime);
		return;
	}
	const bool careful = m_recorder->Careful();
	TakeSamples(careful);
	m_pRenderer->SetSample(sample.value_or(Render::FrameSample{}));
	m_frameResized = m_pRenderer->Render(*m_pScene, m_debugDraw, overlay, screens, presentationTime);
	if (!sample)
		return;
	std::vector<std::string_view> wants = m_pRenderer->SampleWants(careful);
	const bool resourcesLoading = m_prefetching || m_pResources->Loading() != 0;
	if (resourcesLoading)
		wants.emplace_back("something still loading");
	if (m_recorder->Keep(wants, resourcesLoading || m_pRenderer->Streaming()))
		m_pRenderer->KeepSample();
}


void Application::TakeSamples(bool all)
{
	while (const std::optional<Render::TakenSample> taken = m_pRenderer->TakeSample(all))
		m_recorder->Take(*taken);
}


void Application::RunDueCommands()
{
	// Timed by the run's own seconds: the world shown may be one a game steps itself, which joins at
	// a server's time, so its clock says nothing of how long the run has gone.
	if (m_recorder)
		m_frameIndex = m_recorder->Tick().frame;
	else if (!m_smokeWaits)
		++m_frameIndex;
	const double seconds = m_recorder ? m_recorder->LinesTime() : m_runSeconds;
	for (const std::string &line : TakeDueCommands(m_pendingCommands, m_frameIndex, seconds))
		RunCommandLine(line);
}


#ifndef NDEBUG
void Application::ServeLines()
{
	if (!m_pConsoleSocket)
		return;
	m_pConsoleSocket->Serve(
	    [this](const std::string &line)
	    {
		    const std::uint64_t errors = m_console.ErrorsPrinted();
		    std::string printed;
		    for (const Console::ConsoleLine &added : m_console.Ask(line))
			    printed += added.text + '\n';
		    return (m_console.ErrorsPrinted() == errors ? "ok\n" : "error\n") + printed;
	    });
}
#endif


void Application::Tick()
{
	ZoneScoped;
	Platform::KeepAbortSignal();

	// What the renderer streams, it reads as it draws: a recording's ticks that draw nothing do not
	// wait.
	const bool draws = !m_recorder || m_recorder->Tick().sample;
	const bool resourcesLoading = m_pResources->Loading() != 0;
	const bool loading = resourcesLoading || (draws && m_pRenderer->Streaming());
	if (m_smokeSequence)
		m_smokeWaits = std::exchange(m_smokeSceneNew, false) || resourcesLoading;
	if (loading && m_arguments.offscreen && m_benchmarkFrame < kBenchmarkWarmUp)
		std::this_thread::sleep_for(kOffscreenLoadingPause);

	// Waited for before the frame reads its clocks and the player's input, so the fixed steps make up
	// for the wait as for any frame's time, and what the frame shows is as new as it can be. Where
	// vsync waits too, the slower of the two sets the pace.
	{
		ZoneScopedN("frame.limit");
		std::this_thread::sleep_until(
		    m_pacer.Due(FramePacer::Clock::now(), m_display ? m_display->FrameLimit() : 0.0));
	}

	// After what a frame waits for by choice, which is no slowness of its own.
	Profile::StartFrame();

	// Before the clocks and the input too, and after the limit's sleep, which an image is not held
	// through. A recording has no input, and ticks that draw nothing, which would hold an image.
	if (!m_recorder)
		m_pRenderer->WaitForFrame();
	if (!m_recorder || m_recorder->TakesLines())
		RunDueCommands();
#ifndef NDEBUG
	ServeLines();
#endif
	double deltaTime = 0.0;
	if (m_recorder)
	{
		m_recorder->Advance(m_pResources->Loading() != 0 || m_prefetching, m_pendingCommands);
		deltaTime = m_recorder->Seconds();
		m_fixedTime = m_runSeconds = m_recorder->Tick().time;
	}
	if (m_arguments.frameStep > 0.0)
	{
		// The clocks held still while anything streams in, so what a frame shows is a function of how
		// many frames have been drawn since the scene had all it asked for, however long either took.
		if (!m_recorder)
		{
			deltaTime = loading ? 0.0 : m_arguments.frameStep;
			m_fixedTime += deltaTime;
		}
		m_frameStart = m_loopStart + std::chrono::duration_cast<Time::RealClock::Clock::duration>(
		                                 std::chrono::duration<double>{m_fixedTime});
	}
	else
	{
		m_frameStart = Time::RealClock::Clock::now();
		deltaTime = m_frameClock.Tick(m_frameStart).count();
	}
	if (m_arguments.frameStep > 0.0 && !m_recorder)
	{
		// Counted rather than summed: a sum of the step drifts under a whole second it should reach.
		m_runSteps += deltaTime > 0.0 ? 1 : 0;
		m_runSeconds = static_cast<double>(m_runSteps) * m_arguments.frameStep;
	}
	else if (!m_recorder)
		m_runSeconds += deltaTime;

	// The screenshot the run was asked for, of the frame after a run of them with nothing loading;
	// the run ends with it, and the renderer writes it as it is destroyed.
	m_quietFrames = loading ? 0 : m_quietFrames + 1;
	const bool shoot = !m_arguments.screenshotPath.empty() && !m_screenshotTaken &&
	                   m_quietFrames > m_arguments.screenshotAfterFrames;
	if (shoot)
		m_pRenderer->RequestScreenshot(m_arguments.screenshotPath);
	std::array<double, Ecs::kTickPhases.size()> phaseSeconds{};
	for (std::size_t phase = 0; phase < Ecs::kTickPhases.size(); ++phase)
	{
		const auto began = std::chrono::steady_clock::now();
		m_frame.Run(Ecs::kTickPhases[phase], m_pScene->Registry(), deltaTime);
		phaseSeconds[phase] =
		    std::chrono::duration<double>(std::chrono::steady_clock::now() - began).count();
	}

	if (m_recorder && m_recorder->Tick().last)
		RequestClose();

	// Taken once a frame has drawn it; a frame that drew nothing leaves the request for the next.
	if (shoot && !m_pRenderer->ScreenshotRequested())
	{
		m_screenshotTaken = true;
		RequestClose();

		// Where the run's clocks were when the frame was taken, so two captures that differ can be
		// told apart by their timelines before their pixels.
		std::string sequences;
		for (const auto [camera, player] :
		     m_pScene->Registry().view<const Scene::SequencePlayerComponent>().each())
			sequences += std::format(", {} at {:.6f} s", player.file, player.time);
		Core::Log(
		    Core::Severity::Info, kShell, "Screenshot at frame {}, fixed time {:.6f} s{}", m_frameIndex,
		    m_fixedTime, sequences);
	}
	const Profile::Frame frame = Profile::EndFrame();
	if (m_arguments.benchmarkFrames != 0 && m_benchmarkFrame > kBenchmarkWarmUp)
		AddToBenchmark(frame, phaseSeconds);
	FinishFrame(frame);
	FrameMark;
}


void Application::FinishFrame(const Profile::Frame &frame)
{
	const bool amongSlowest =
	    m_arguments.benchmarkFrames != 0 && m_benchmarkFrame > kBenchmarkWarmUp &&
	    (m_slowestFrames.size() < kSlowestFramesSaid || frame.seconds > m_slowestFrames.back().first);
	const bool logged = frame.seconds * kMillisecondsASecond > m_slowFrameMilliseconds &&
	                    Core::IsLogEnabled(Core::Severity::Debug, kFrames);
	if (!amongSlowest && !logged)
		return;
	std::string text = Profile::Describe(frame, m_runSeconds);
	if (logged)
		Core::Log(Core::Severity::Debug, kFrames, "{}", text);
	if (!amongSlowest)
		return;
	if (m_slowestFrames.size() == kSlowestFramesSaid)
		m_slowestFrames.pop_back();
	m_slowestFrames.emplace_back(frame.seconds, std::move(text));
	std::ranges::sort(
	    m_slowestFrames, std::ranges::greater{}, [](const auto &slow) { return slow.first; });
}


void Application::DrawUI()
{
	// One call a frame, and it does nothing when nothing has changed, which is how `dev.palette mocha`
	// takes effect on the frame after it is typed. It is here, once the renderer has made the UI's
	// context, because the style is that context's. The game UI takes the same palette by its name,
	// which its stylesheets' @media (theme: ...) blocks match (ui/base.rcss).
	DevTools::ApplyThemeIfChanged(m_theme);
	if (m_pUi)
		m_pUi->SetTheme(DevTools::PaletteName(m_theme.palette));
	m_pRenderer->BeginUi();
	if ((m_showUI || m_costs.lit) && --m_costs.framesLeft < 0)
		MeasureCosts();
	if (m_showUI)
	{
		DevTools::DrawDevTools(m_console, m_devTools, m_theme, &m_showUI);
		DrawRendererPanel();
		DrawScenePanel();
		DrawCuesPanel();
		DrawAnimationPanel();
		if (DrawViewsPanel(
		        m_views, m_viewsPanel,
		        m_views.Painted() == Render::DebugView::TexelsEver ? m_pRenderer->TextureUses()
		                                                           : std::vector<Render::TextureUse>{}))
			KeepViews();
		DrawCostsPanel(
		    m_costs, m_views.marks.scene, [this](entt::entity entity) { return NameDrawn(entity); });
	}
	else if (m_devTools.showConsole)
		DevTools::DrawConsole(m_console, m_devTools.console, m_theme, &m_devTools.showConsole);
	DrawPicked();
	DrawViewKeys(m_views, DescribeCost(), m_showUI);
	m_pRenderer->EndUi();
}


void Application::DrawScenePanel()
{
	if (!ImGui::Begin("Scene"))
	{
		ImGui::End();
		return;
	}
	ImGui::TextUnformatted("Layers");
	constexpr std::array<std::pair<Scene::Layer, const char *>, Scene::kLayerCount> kLayers{
	    {{Scene::Layer::Environment, "Environment"},
	     {Scene::Layer::Traffic, "Traffic"},
	     {Scene::Layer::Effects, "Effects"}}};
	for (const auto &[layer, name] : kLayers)
	{
		bool visible = m_pScene->IsLayerVisible(layer);
		if (ImGui::Checkbox(name, &visible))
			m_pScene->SetLayerVisible(layer, visible);
	}
	ImGui::End();
}


void Application::DrawCuesPanel()
{
	// Beside the panels there, until the player moves it.
	constexpr ImVec2 kPlace{790.0f, 24.0f};
	constexpr ImVec2 kSize{320.0f, 320.0f};
	ImGui::SetNextWindowPos(kPlace, ImGuiCond_FirstUseEver);
	ImGui::SetNextWindowSize(kSize, ImGuiCond_FirstUseEver);
	if (!ImGui::Begin("Cues"))
	{
		ImGui::End();
		return;
	}

	// A wrong letter on either side is a silence, and shows here on both.
	ImGui::SeparatorText("Sent, and nothing answers");
	for (const auto &[name, sent] : m_cues.Unanswered())
		ImGui::Text("%s, %llu sent", name.c_str(), static_cast<unsigned long long>(sent));
	ImGui::SeparatorText("Listened for, and not sent yet");
	for (const std::string_view name : m_cues.Unsent())
		ImGui::TextUnformatted(name.data(), name.data() + name.size());

	// A line said, or a sound's caption, that the tables have no text of.
	ImGui::SeparatorText("Heard, and without its words");
	if (m_pSubtitles)
		for (const std::string &key : m_pSubtitles->Missing())
			ImGui::TextUnformatted(key.c_str());
	ImGui::End();
}


void Application::DrawAnimationPanel()
{
	// Under the Cues panel, until the player moves it, and shut, as a crowd's lines are many.
	constexpr ImVec2 kPlace{790.0f, 350.0f};
	constexpr ImVec2 kSize{420.0f, 320.0f};
	ImGui::SetNextWindowPos(kPlace, ImGuiCond_FirstUseEver);
	ImGui::SetNextWindowSize(kSize, ImGuiCond_FirstUseEver);
	ImGui::SetNextWindowCollapsed(true, ImGuiCond_FirstUseEver);
	if (!ImGui::Begin("Animation"))
	{
		ImGui::End();
		return;
	}
	const entt::registry &registry = m_pScene->Registry();
	for (const auto [entity, control] :
	     registry.view<const Animation::AnimationControlComponent>().each())
	{
		const auto *pId = registry.try_get<Scene::SceneEntityId>(entity);
		ImGui::PushID(static_cast<int>(entt::to_integral(entity)));
		if (ImGui::CollapsingHeader(pId != nullptr ? pId->value.c_str() : control.file.c_str()))
			for (const std::string &line : Scene::DescribeControl(registry, entity))
				ImGui::TextUnformatted(line.c_str());
		ImGui::PopID();
	}
	ImGui::End();
}


void Application::DrawRendererPanel()
{
	if (!ImGui::Begin("Renderer"))
	{
		ImGui::End();
		return;
	}
	const Render::FrameStats &stats = m_pRenderer->GetFrameStats();
	ImGui::Text(
	    "Meshes %u: %u outside the view, %u behind a horizon, %u too small to see", stats.meshes,
	    stats.frustumCulled, stats.horizonCulled, stats.detailCulled);
	ImGui::Text(
	    "View: %u draws, %llu triangles, %u meshlets kept, %u hidden", stats.viewBatches,
	    static_cast<unsigned long long>(stats.viewTriangles), stats.viewMeshlets,
	    stats.viewHiddenMeshlets);
	ImGui::Text(
	    "Shadow casters %u / %u / %u / %u, close %u, %llu triangles, %u meshlets kept",
	    stats.shadowCasters[0], stats.shadowCasters[1], stats.shadowCasters[2], stats.shadowCasters[3],
	    stats.shadowCasters[4], static_cast<unsigned long long>(stats.shadowTriangles),
	    stats.shadowMeshlets);
	ImGui::Text(
	    "The sun's shadows by %s", stats.softSun  ? "rays, soft"
	                               : stats.raySun ? "rays"
	                                              : "the cascades");
	ImGui::Text(
	    "Reflections %s", stats.glossyReflections ? "by rays, glossy"
	                      : stats.rayReflections  ? "by rays"
	                                              : "of the environment");
	ImGui::Text("Probes given rays %u", stats.probesTraced);
	ImGui::Text(
	    "Lights %u, %u listed, %u casting shadows, %s", stats.lights, stats.listedLights,
	    stats.castingLights,
	    stats.softLights  ? "traced, soft"
	    : stats.rayLights ? "traced"
	                      : "none traced");
	ImGui::Text(
	    "Transparent: %u draws; %u emitters in %u particle slots", stats.transparentBatches,
	    stats.emitters, stats.particleSlots);
	ImGui::Text("Outlines %u", stats.outlines);
	ImGui::Text(
	    "Deformed: %u draws, %u vertices, %.1f KiB; for the budget %u coarser, %u at rest",
	    stats.deformedDraws, stats.deformedVertices,
	    static_cast<double>(stats.deformedBytes) / static_cast<double>(Core::kKibibyte),
	    stats.deformedCoarser, stats.deformedAtRest);
	const auto mebibytes = [](std::uint64_t bytes)
	{ return static_cast<double>(bytes) / static_cast<double>(Core::kMebibyte); };
	ImGui::Text(
	    "Rays: %u instances, %u left out for the budget; %u structures built, %u refitted",
	    stats.rayInstances, stats.rayInstancesLeftOut, stats.rayBuilds, stats.rayRefits);
	const std::uint64_t structures = stats.rayModelBytes + stats.rayDeformedBytes + stats.rayTopBytes;
	const std::uint64_t geometry =
	    stats.poolBytes + stats.meshletBytes + stats.levelBytes + stats.deformedBytes + structures;
	ImGui::Text(
	    "Geometry: %.1f of %.1f MiB; page pool %.1f MiB, %u of %u slots; meshlet buffers %.1f MiB; "
	    "levels %.1f MiB; deformed %.1f MiB; structures %.1f MiB",
	    mebibytes(geometry), mebibytes(stats.geometryBudget), mebibytes(stats.poolBytes),
	    stats.poolUsedSlots, stats.poolSlots, mebibytes(stats.meshletBytes),
	    mebibytes(stats.levelBytes), mebibytes(stats.deformedBytes), mebibytes(structures));
	if (geometry > stats.geometryBudget)
		ImGui::Text(
		    "Over the geometry budget by %.2f MiB: the log names what",
		    mebibytes(geometry - stats.geometryBudget));
	ImGui::Text(
	    "Textures: %.1f of %.1f MiB", mebibytes(stats.textureBytes), mebibytes(stats.textureBudget));
	if (stats.textureBytes > stats.textureBudget)
		ImGui::Text(
		    "Over the texture budget by %.2f MiB: what is not streamed, and textures' coarsest levels",
		    mebibytes(stats.textureBytes - stats.textureBudget));
	bool occlusion = m_pRenderer->GetAmbientOcclusion();
	if (ImGui::Checkbox("Ambient occlusion", &occlusion))
		m_pRenderer->SetAmbientOcclusion(occlusion);
	if (occlusion)
	{
		ImGui::Text("Ambient occlusion by %s", stats.rayOcclusion ? "rays" : "the screen's depth");
		bool fine = m_pRenderer->GetFineOcclusion();
		if (ImGui::Checkbox("Of every pixel, not one in four", &fine))
			m_pRenderer->SetFineOcclusion(fine);
	}
	ImGui::Text(
	    "Exposure value %.2f%s", static_cast<double>(stats.exposureValue),
	    m_heldExposure ? ", held (exposure auto lets it go)" : "");
	float bloom = m_pRenderer->GetBloom();
	if (ImGui::SliderFloat("Bloom", &bloom, 0.0f, 0.2f, "%.3f"))
		m_pRenderer->SetBloom(bloom);
	Render::Ripples ripples = m_pRenderer->GetRipples();
	bool rippled =
	    ImGui::SliderFloat("Ripple strength", &ripples.strength, 0.0f, kMostTunedRipples, "%.2f");
	rippled |= ImGui::SliderFloat(
	    "Ripple spacing", &ripples.spacing, Render::kLeastRippleSpacing, kMostTunedRipples, "%.2f");
	if (rippled)
		m_pRenderer->SetRipples(ripples);
	Render::SwellScale swell = m_pRenderer->GetSwell();
	bool swelled = ImGui::SliderFloat("Swell height", &swell.height, 0.0f, kMostTunedRipples, "%.2f");
	swelled |= ImGui::SliderFloat(
	    "Swell spacing", &swell.spacing, Render::kLeastRippleSpacing, kMostTunedRipples, "%.2f");
	if (swelled)
		m_pRenderer->SetSwell(swell);
	if (ImGui::Button("Reset means"))
		m_pRenderer->ResetPassTimings();
	if (ImGui::BeginTable("passes", 3, ImGuiTableFlags_RowBg))
	{
		ImGui::TableSetupColumn("GPU pass");
		ImGui::TableSetupColumn("last ms");
		ImGui::TableSetupColumn("mean ms");
		ImGui::TableHeadersRow();
		for (const Render::PassTiming &timing : m_pRenderer->GetPassTimings())
		{
			ImGui::TableNextRow();
			ImGui::TableNextColumn();
			ImGui::TextUnformatted(timing.name.c_str());
			ImGui::TableNextColumn();
			ImGui::Text("%.3f", timing.lastMs);
			ImGui::TableNextColumn();
			ImGui::Text("%.3f", timing.meanMs);
		}
		ImGui::EndTable();
	}
	ImGui::End();
}


void Application::AdvanceBenchmark()
{
	// The warm-up counts frames with nothing loading: a MetaHuman's 64 MB model took longer than its
	// 60 frames to load, and the benchmark timed a frame with nothing in it (J76, 2026-12-02).
	if (m_benchmarkFrame < kBenchmarkWarmUp &&
	    (m_pResources->Loading() != 0 || m_pRenderer->Streaming()))
		return;
	++m_benchmarkFrame;
	const auto now = Time::RealClock::Clock::now();
	if (m_benchmarkFrame == kBenchmarkWarmUp)
	{
		m_pRenderer->ResetPassTimings();
		m_benchmarkStart = now;
	}
	else if (m_benchmarkFrame == kBenchmarkWarmUp + m_arguments.benchmarkFrames)
	{
		m_benchmarkSeconds = std::chrono::duration<double>(now - m_benchmarkStart).count();
		RequestClose();
	}
}


void Application::AddToBenchmark(
    const Profile::Frame &frame, std::span<const double, Ecs::kTickPhases.size()> phaseSeconds)
{
	double waited = 0.0;
	for (const Profile::FrameEvent &event : frame.events)
		if (!event.beside && event.kind == Render::kDeviceWaits)
			waited += event.seconds;
	m_benchmarkCpu.waited += waited;
	double others = waited;
	for (std::size_t phase = 0; phase + 1 < phaseSeconds.size(); ++phase)
	{
		m_benchmarkCpu.phases[phase] += phaseSeconds[phase];
		others += phaseSeconds[phase];
	}
	m_benchmarkCpu.phases.back() += frame.seconds - others;
	const Render::FrameStats &stats = m_pRenderer->GetFrameStats();
	m_benchmarkCpu.recorded += stats.recordSeconds;
	const double age = std::chrono::duration<double>(stats.sent - m_inputRead).count();
	m_benchmarkCpu.inputAge += age;
	m_benchmarkCpu.oldestInput = std::max(m_benchmarkCpu.oldestInput, age);
}


void Application::ReportBenchmark() const
{
	// Read after teardown from the copies RunFrameLoop took, as the cluster check's totals are.
	std::string passes;
	if (m_measuredFrames == 0)
		passes = "  not measured\n";
	else
		for (const Render::PassTiming &timing : m_passTimings)
			passes += std::format("  {:<24} {:8.3f} ms\n", timing.name, timing.meanMs);
	std::string slowest;
	for (const auto &[seconds, text] : m_slowestFrames)
		slowest += "  " + text + "\n";
	const Render::FrameStats &stats = m_frameStats;
	const auto mean = [this](double seconds)
	{ return seconds * kMillisecondsASecond / m_arguments.benchmarkFrames; };
	const std::array<double, Ecs::kTickPhases.size()> &phases = m_benchmarkCpu.phases;
	Core::Log(
	    Core::Severity::Info, kShell,
	    "Benchmark: {} on {} at {}x{}, {} frames after {} to warm up, {} GPU frames measured, "
	    "ambient occlusion {}, bloom {}, the sun's shadows {}, reflections {}\n"
	    "GPU time per pass (mean):\n{}"
	    "Wall time per frame: {:.3f} ms\n"
	    "CPU time per frame (mean): {:.3f} ms waiting for the GPU, input {:.3f}, commands {:.3f}, "
	    "simulation {:.3f}, sync {:.3f}, presentation {:.3f}, render {:.3f}, of it recording {:.3f}\n"
	    "The input's age as the frame was sent: {:.3f} ms (mean), {:.3f} at the most\n"
	    "The slowest frames:\n{}"
	    "Meshes {}: {} outside the view, {} behind a horizon, {} too small to see; {} draws of {} "
	    "triangles, {} meshlets kept, {} hidden\n"
	    "Shadow casters {} / {} / {} / {} in {} / {} / {} / {} draws, close {} in {}, {} triangles, {} "
	    "meshlets kept\n"
	    "Lights {}, {} listed, {} casting shadows, {}\n"
	    "Transparent: {} draws; {} emitters in {} particle slots\n"
	    "Outlines {}\n"
	    "Deformed: {} draws, {} vertices, {} bytes; for the budget {} coarser, {} at rest\n"
	    "Geometry budget {} bytes: page pool {} bytes, {} of {} slots; meshlet buffers {} bytes; "
	    "levels {} bytes; deformed {} bytes\n"
	    "Rays: {} instances, {} left out for the budget; {} structures built, {} refitted; the models' "
	    "{} bytes, the deformed draws' {} bytes, the top level's {} bytes\n"
	    "Textures {} bytes of a budget of {}",
	    SceneName(), m_deviceName, m_frameWidth, m_frameHeight, m_arguments.benchmarkFrames,
	    kBenchmarkWarmUp, m_measuredFrames,
	    !m_benchmarkAmbientOcclusion ? "off"
	    : stats.rayOcclusion         ? "by rays"
	                                 : "by the screen's depth",
	    m_arguments.bloom,
	    stats.softSun  ? "by rays, soft"
	    : stats.raySun ? "by rays"
	                   : "by the cascades",
	    stats.glossyReflections ? "by rays, glossy"
	    : stats.rayReflections  ? "by rays"
	                            : "of the environment",
	    passes, mean(m_benchmarkSeconds), mean(m_benchmarkCpu.waited), mean(phases[0]), mean(phases[1]),
	    mean(phases[2]), mean(phases[3]), mean(phases[4]), mean(phases[5]),
	    mean(m_benchmarkCpu.recorded), mean(m_benchmarkCpu.inputAge),
	    m_benchmarkCpu.oldestInput * kMillisecondsASecond, slowest, stats.meshes, stats.frustumCulled,
	    stats.horizonCulled, stats.detailCulled, stats.viewBatches, stats.viewTriangles,
	    stats.viewMeshlets, stats.viewHiddenMeshlets, stats.shadowCasters[0], stats.shadowCasters[1],
	    stats.shadowCasters[2], stats.shadowCasters[3], stats.shadowBatches[0], stats.shadowBatches[1],
	    stats.shadowBatches[2], stats.shadowBatches[3], stats.shadowCasters[4], stats.shadowBatches[4],
	    stats.shadowTriangles, stats.shadowMeshlets, stats.lights, stats.listedLights,
	    stats.castingLights,
	    stats.softLights  ? "traced, soft"
	    : stats.rayLights ? "traced"
	                      : "none traced",
	    stats.transparentBatches, stats.emitters, stats.particleSlots, stats.outlines,
	    stats.deformedDraws, stats.deformedVertices, stats.deformedBytes, stats.deformedCoarser,
	    stats.deformedAtRest, stats.geometryBudget, stats.poolBytes, stats.poolUsedSlots,
	    stats.poolSlots, stats.meshletBytes, stats.levelBytes, stats.deformedBytes, stats.rayInstances,
	    stats.rayInstancesLeftOut, stats.rayBuilds, stats.rayRefits, stats.rayModelBytes,
	    stats.rayDeformedBytes, stats.rayTopBytes, stats.textureBytes, stats.textureBudget);
}


void Application::PollInput()
{
	m_glfwInput.Hold(
	    m_pRenderer->GetGLFWWindow(),
	    m_mouseAsked && !m_devTools.showConsole && !m_showUI && !m_showSaves && !ModsShown() &&
	        !(m_pUi && m_pUi->ModHasKeyboard()) && !(m_pPanels && m_pPanels->Arranging()));

	// The game UI first, which settles what of the mouse is the scene's: a click on a screen's button
	// is not a pick, though it closes the screen, and the wheel over it does not zoom the camera.
	FeedGameUi();
	const bool uiMouse = m_glfwInput.Held() ||
	                     (ImGui::GetCurrentContext() != nullptr && ImGui::GetIO().WantCaptureMouse) ||
	                     (m_pUi && m_pUi->WantsMouse());

	// The console's keys work though a text field behind it keeps its focus.
	const bool typing = m_pUi && m_pUi->WantsKeyboard() && !m_devTools.showConsole;
	m_glfwInput.Feed(m_pRenderer->GetGLFWWindow(), m_input, m_sceneMouse, typing);

	// The console may have been closed by its window's own button last frame.
	SyncContexts();
	m_input.Poll();

	// On the press edge, not the level: a held key is one action, not every frame's action, and
	// the frame loop runs faster than a hand.
	if (m_input.WasPressedThisFrame(m_actions.toggleUi))
		m_showUI = !m_showUI;
	if (m_input.WasPressedThisFrame(m_actions.toggleDebugDraw))
		m_views.TurnOverlay(kLightsOverlay, !m_views.OverlayOn(kLightsOverlay));
	if (m_input.WasPressedThisFrame(m_actions.cycleDebugView))
		m_views.Step();
	if (m_input.WasPressedThisFrame(m_actions.toggleDebugDraw) ||
	    m_input.WasPressedThisFrame(m_actions.cycleDebugView))
		KeepViews();
	if (m_input.WasPressedThisFrame(m_actions.cameraNext))
		NextCameraTarget(m_pScene->Registry());
	if (m_input.WasPressedThisFrame(m_actions.quickSave))
		SaveTo("quicksave");
	if (m_input.WasPressedThisFrame(m_actions.quickLoad))
		LoadFrom("quicksave");
	if (m_input.WasPressedThisFrame(m_actions.toggleSaves))
		ShowSaves(!m_showSaves);
	if (m_input.WasPressedThisFrame(m_actions.toggleMods))
		ShowMods(!ModsShown());
	PollModWindows();
	if (m_pModScreens)
		m_modActions->Poll();
	m_pGame->PollInput(m_input, *this);

	// Where the scene was clicked, or where the cursor is for a key the pick is bound to; nowhere, as
	// there is no cursor, while the game holds the mouse.
	if (m_input.WasPressedThisFrame(m_actions.pick) && !m_glfwInput.Held())
	{
		if (m_sceneMouse.pressedAt)
			m_clicked = m_sceneMouse.pressedAt;
		else if (!uiMouse)
			m_clicked = m_glfwInput.Cursor();
	}

	// Not in a run with --frame-step, whose frames are the same every run wherever the cursor rests.
	m_hoverCursor =
	    uiMouse || m_arguments.frameStep > 0.0 ? std::nullopt : std::optional{m_glfwInput.Cursor()};
	if (m_input.WasPressedThisFrame(m_actions.toggleConsole))
	{
		m_devTools.showConsole = !m_devTools.showConsole;
		m_devTools.console.focusInput = m_devTools.showConsole;
	}

	// Escape closes what is open before it closes the window, so the key that dismisses a panel
	// is not the key that ends the run.
	if (m_input.WasPressedThisFrame(m_actions.back))
	{
		if (m_devTools.showConsole)
			m_devTools.showConsole = false;
		else if (m_showUI)
			m_showUI = false;
		else if (m_showSaves)
			ShowSaves(false);
		else if (ModsShown() && !m_pUi->ModHasKeyboard())
			m_pModsScreen->Back();
		else if (m_pPanels && m_pPanels->Arranging())
			m_pPanels->Arrange(false);
		else if (m_pModScreens && m_pModScreens->CloseFront()) {}
		else if (m_pGame->Back(*this)) {}
		else if (!m_pScene->Registry().view<Scene::SequencePlayerComponent>().empty())
			StopSequence();
		else
			RequestClose();
	}
	SyncContexts();
}


std::string Application::SceneName() const
{
	return m_arguments.scenePath.empty() ? std::string{m_pGame->DefaultScene()}
	                                     : m_arguments.scenePath.filename().string();
}


void Application::LoadScene()
{
	// The outlined proxy goes with the scene's old contents: its number may be another entity's in
	// the new.
	m_outlined = entt::null;
	if (!m_arguments.scenePath.empty())
		m_pScene->Load(m_arguments.scenePath);
	else
	{
		// The content's own scene, through the mounts, so a packed build and a mod's scene are read
		// as a directory's; without one, as the engine with no content runs, the scene is empty.
		// A mod's patch beside the scene is applied too (Scene::Load).
		const std::string_view scene = m_pGame->DefaultScene();
		if (!m_pScene->Load(m_assets, scene))
		{
			Core::Log(
			    Core::Severity::Info, kShell, "The content has no {}, so the scene is empty", scene);
			m_pScene->Clear();
		}
	}
	// The console's displays and films were the old scene's entities', which a reload reads without
	// them.
	if (m_pFilms)
		m_pFilms->Clear();
	if (m_pSubtitles)
		m_pSubtitles->Clear();
	m_consoleFilms.clear();
	for (const auto &[place, screen] : m_consoleScreens)
		m_pUi->DestroyScreen(screen);
	m_consoleScreens.clear();
	PublishStep();
	m_simStepper->Resync();

	BeginPrefetch();
	TakeLevelRanks();
	m_pGame->SceneLoaded(*this);
}


void Application::TakeLevelRanks()
{
	// The first scene loads before there is sound, which asks again once there is.
	if (!m_pAudio)
		return;
	const auto ranks = m_pScene->Registry().view<const Scene::SoundRanksComponent>();
	m_pAudio->SetLevelRanks(
	    ranks.empty()
	        ? Audio::kNoRanks
	        : std::string_view{ranks.get<const Scene::SoundRanksComponent>(ranks.front()).set});
}


void Application::ReloadScene()
{
	m_pGame->SceneUnloading(*this);
	LoadScene();
}


void Application::DriveCameras(entt::registry &registry, double deltaTime)
{
	// Radians a second for the keys, radians a pixel for a drag, and the share of the distance
	// a second of zoom covers.
	constexpr double kTurnRate = 1.2;
	constexpr double kDragRate = 0.005;
	constexpr double kZoomRate = 1.5;
	const glm::vec2 keys = m_input.Vector(m_actions.cameraOrbit);
	glm::dvec2 turn = glm::dvec2{keys} * kTurnRate * deltaTime;
	if (m_input.IsPressed(m_actions.cameraDrag))
		turn -= glm::dvec2{m_input.Vector(m_actions.cameraLook)} * kDragRate;

	// A notch of the wheel is an eighth nearer, or further.
	constexpr double kWheelRatio = 0.875;
	const double zoom = std::exp(-double{m_input.Axis(m_actions.cameraZoom)} * kZoomRate * deltaTime) *
	                    std::pow(kWheelRatio, double{m_input.Vector(m_actions.cameraWheel).x});
	for (const auto [entity, orbit] : registry.view<Scene::OrbitCameraComponent>().each())
	{
		orbit.rig.Orbit(turn.x, turn.y);
		orbit.rig.Zoom(zoom);
	}

	// In the seat, a drag looks about, and letting go looks ahead again.
	for (const auto [entity, pilot] : registry.view<Scene::PilotCameraComponent>().each())
	{
		if (m_input.IsPressed(m_actions.cameraDrag))
		{
			const glm::dvec2 look = -glm::dvec2{m_input.Vector(m_actions.cameraLook)} * kDragRate;
			pilot.cockpit.Look(look.x, look.y);
		}
		else
			pilot.cockpit.Centre();
	}
}


void Application::NextCameraTarget(entt::registry &registry)
{
	std::vector<entt::entity> targets;
	for (const entt::entity entity : registry.view<const OrbitTarget>())
		targets.push_back(entity);
	if (targets.empty())
		return;
	std::ranges::sort(targets);
	for (const auto [entity, orbit] : registry.view<const Scene::OrbitCameraComponent>().each())
	{
		const auto current = std::ranges::find(targets, orbit.target);
		FrameTarget(
		    registry, entity,
		    current == targets.end() || std::next(current) == targets.end() ? targets.front()
		                                                                    : *std::next(current));
	}
}


void Application::SetShapeWeight(std::span<const std::string> arguments)
{
	if (arguments.size() != 3)
		throw std::invalid_argument{"takes an entity, a shape's name, and a weight or off"};
	entt::registry &registry = m_pScene->Registry();
	const entt::entity entity = SceneEntity(arguments[0]);
	if (arguments[2] == "off")
	{
		auto *pShapes = registry.try_get<Animation::ShapeWeightsComponent>(entity);
		if (pShapes != nullptr && pShapes->weights.erase(arguments[1]) != 0 && pShapes->weights.empty())
			registry.remove<Animation::ShapeWeightsComponent>(entity);
		return;
	}
	const std::string &text = arguments[2];
	const std::optional<float> weight = Core::ParseNumber<float>(text);
	if (!weight)
		throw std::invalid_argument{std::format("'{}' is not a number", text)};
	registry.get_or_emplace<Animation::ShapeWeightsComponent>(entity).weights[arguments[1]] = *weight;
}


void Application::SetDisplay(std::span<const std::string> arguments)
{
	if (arguments.size() != 5 && arguments.size() != 6)
		throw std::invalid_argument{
		    "takes an entity, a place, a document, a width, a height, and a brightness"};
	if (!m_pUi)
		throw std::runtime_error{"this run has no UI"};
	const entt::entity entity = SceneEntity(arguments[0]);
	const std::optional<int> width = Core::ParseNumber<int>(arguments[3]);
	const std::optional<int> height = Core::ParseNumber<int>(arguments[4]);
	const std::optional<float> brightness =
	    arguments.size() == 6 ? Core::ParseNumber<float>(arguments[5]) : std::optional{1.0f};
	if (!width || !height || !brightness || !(*brightness >= 0.0f))
		throw std::invalid_argument{"takes whole numbers of pixels, and a brightness of 0 or more"};

	const Scene::ScreenHandle screen = m_pUi->CreateScreen(*width, *height);
	try
	{
		m_pUi->Show(m_pUi->LoadDocument(arguments[2], screen));
	}
	catch (...)
	{
		m_pUi->DestroyScreen(screen);
		throw;
	}

	if (m_pFilms)
		m_pFilms->Stop(std::exchange(m_consoleFilms[{arguments[0], arguments[1]}], {}));
	PutScreen(arguments[0], arguments[1], entity, screen, *brightness);
}


void Application::PutScreen(
    const std::string &id, const std::string &place, entt::entity entity, Scene::ScreenHandle screen,
    float brightness)
{
	Scene::ScreenHandle &shown = m_consoleScreens[{id, place}];
	m_pUi->DestroyScreen(std::exchange(shown, screen));
	if (entity == entt::null)
	{
		m_pUi->NameScreen(place, screen);
		return;
	}
	auto &places = m_pScene->Registry().get_or_emplace<Scene::ScreensComponent>(entity).places;
	std::erase_if(places, [&](const Scene::ScreenPlace &each) { return each.place == place; });
	places.push_back({place, screen, brightness});
}


void Application::ShowCamera(std::span<const std::string> arguments)
{
	constexpr std::size_t kNamed = 5;
	if (arguments.size() < kNamed)
		throw std::invalid_argument{"takes an entity, a place, a camera, a width and a height"};
	if (!m_pUi)
		throw std::runtime_error{"this run has no UI"};
	const entt::entity entity = arguments[0] == kUiPlaces ? entt::null : SceneEntity(arguments[0]);
	const entt::entity camera = SceneEntity(arguments[2]);
	if (!m_pScene->Registry().all_of<Scene::CameraComponent>(camera))
		throw std::invalid_argument{std::format("'{}' is no camera", arguments[2])};
	const std::optional<int> width = Core::ParseNumber<int>(arguments[3]);
	const std::optional<int> height = Core::ParseNumber<int>(arguments[4]);
	if (!width || !height)
		throw std::invalid_argument{"takes whole numbers of pixels"};
	Scene::ScreenCameraComponent onto;
	for (const std::string &argument : arguments.subspan(kNamed))
	{
		if (argument == "reflections")
			onto.reflections = true;
		else if (argument == "soft_shadows")
			onto.softShadows = true;
		else if (argument == "no_occlusion")
			onto.ambientOcclusion = false;
		else if (const std::optional<float> rate = Core::ParseNumber<float>(argument);
		         rate && *rate >= 0.0f)
			onto.rate = *rate;
		else
			throw std::invalid_argument{std::format("'{}' is neither a rate nor an effect", argument)};
	}
	onto.screen = m_pUi->CreateScreen(*width, *height);
	m_pScene->Registry().emplace_or_replace<Scene::ScreenCameraComponent>(camera, onto);
	if (m_pFilms)
		m_pFilms->Stop(std::exchange(m_consoleFilms[{arguments[0], arguments[1]}], {}));
	PutScreen(arguments[0], arguments[1], entity, onto.screen, 1.0f);
}


void Application::PlayFilm(std::span<const std::string> arguments)
{
	if (arguments.size() != 5 && arguments.size() != 6)
		throw std::invalid_argument{"takes an entity, a place, a film, a width, a height, and a time"};
	if (!m_pUi || !m_pFilms)
		throw std::runtime_error{"this run has no UI"};
	const entt::entity entity = SceneEntity(arguments[0]);
	const std::optional<int> width = Core::ParseNumber<int>(arguments[3]);
	const std::optional<int> height = Core::ParseNumber<int>(arguments[4]);
	const std::optional<double> from =
	    arguments.size() == 6 ? Core::ParseNumber<double>(arguments[5]) : std::optional{0.0};
	if (!width || !height || !from)
		throw std::invalid_argument{"takes whole numbers of pixels, and a time in seconds"};

	const Scene::ScreenHandle screen = m_pUi->CreateScreen(*width, *height);
	try
	{
		Video::FilmPlay play;
		play.loop = true;
		play.from = *from;
		const Video::FilmHandle film = m_pFilms->Play(arguments[2], screen, entity, play);
		m_pFilms->Stop(std::exchange(m_consoleFilms[{arguments[0], arguments[1]}], film));
	}
	catch (...)
	{
		m_pUi->DestroyScreen(screen);
		throw;
	}

	PutScreen(arguments[0], arguments[1], entity, screen, 1.0f);
}


entt::entity Application::SceneEntity(std::string_view id) const
{
	const entt::entity entity = Scene::FindById(m_pScene->Registry(), id);
	if (entity == entt::null)
		throw std::invalid_argument{std::format("the scene has no entity '{}'", id)};
	return entity;
}


void Application::SetTag(std::span<const std::string> arguments)
{
	const bool off = arguments.size() == 3 && arguments[2] == "off";
	if (arguments.size() != 2 && !off)
		throw std::invalid_argument{"takes an entity and a tag, and off to let it go"};
	entt::registry &registry = m_pScene->Registry();
	const entt::entity entity = SceneEntity(arguments[0]);
	if (!Cues::IsName(arguments[1]))
		throw std::invalid_argument{
		    std::format("'{}' is not a tag: dotted names, as face.mood.angry", arguments[1])};
	if (arguments.size() == 2)
		Cues::HoldTag(registry, entity, arguments[1]);
	else if (!Cues::ReleaseTag(registry, entity, arguments[1]))
		throw std::invalid_argument{std::format("'{}' holds no tag '{}'", arguments[0], arguments[1])};
}


void Application::SayLine(std::span<const std::string> arguments)
{
	if (arguments.size() != 2)
		throw std::invalid_argument{"takes an entity and a sound"};
	const entt::entity entity = SceneEntity(arguments[0]);
	Audio::SoundComponent line;
	line.sound = arguments[1];
	line.bus = Audio::Bus::Voice;
	line.loop = false;
	m_pScene->Registry().emplace_or_replace<Audio::SoundComponent>(entity, std::move(line));
}


void Application::SendCue(std::span<const std::string> arguments)
{
	if (arguments.empty() || arguments.size() > 2)
		throw std::invalid_argument{"takes a cue's name, and an entity to send it from"};
	if (!Cues::IsName(arguments[0]))
		throw std::invalid_argument{
		    std::format("'{}' is not a cue: dotted names, as foot.left", arguments[0])};
	Cues::Cue cue{.name = arguments[0]};
	if (arguments.size() == 2)
		cue.entity = SceneEntity(arguments[1]);
	else
		cue.place = Render::ActiveCameraView(m_pScene->Registry()).position;
	m_cues.Send(cue);
}


void Application::ShowRooms(Console::Console &console, std::span<const std::string> arguments)
{
	if (arguments.size() == 2 && arguments[0] == "reflections" && m_pAudio)
	{
		const std::optional<std::uint32_t> sounds = Core::ParseNumber<std::uint32_t>(arguments[1]);
		if (!sounds || *sounds > Audio::kMostReflected)
			throw std::invalid_argument{
			    std::format("takes how many sounds, 0 to {}", Audio::kMostReflected)};
		m_pAudio->SetReflected(*sounds);
		m_settings->Values().SetNumber(kReflectionsSetting, static_cast<double>(*sounds));
		SaveSettings();
		return;
	}
	if (!arguments.empty())
	{
		const std::optional<bool> on = Core::ParseSwitch(arguments[0]);
		if (!on || arguments.size() > 1)
			throw std::invalid_argument{"takes on, off, or reflections and how many"};
		SwitchOverlay(kRoomsOverlay, arguments);
		return;
	}
	if (!m_rooms)
		throw std::invalid_argument{"has no sound to say it of"};
	const entt::registry &registry = m_pScene->Registry();
	const std::span<const Audio::HeardRoom> heard =
	    m_rooms->At(registry, Render::ActiveCameraView(registry).position);
	for (const Audio::HeardRoom &room : heard)
		console.Print(
		    std::format(
		        "{} {:.2f}, through a door {:.2f}: seconds {:.2f}, bright {:.2f}, low {:.2f}, across "
		        "{:.1f}",
		        room.name, room.share, room.through, room.sound.seconds, room.sound.bright,
		        room.sound.low, room.sound.across));
	if (heard.empty())
		console.Print("no room");
	if (const std::optional<Audio::HeardStructure> structure = m_rooms->Structure())
		console.Print(
		    std::format(
		        "in the structure {} by {:.2f}",
		        registry.get<Scene::StructureComponent>(structure->entity).sound, structure->share));
	if (m_pAudio)
		console.Print(
		    std::format(
		        "first reflections of {} sounds, {} at most", m_pAudio->Counters().reflected,
		        m_pAudio->Reflected()));
}


void Application::WearHelmet(Console::Console &console, std::span<const std::string> arguments)
{
	if (!m_pAudio)
		return;
	if (arguments.size() > 1)
		throw std::invalid_argument{"helmet [<name>|off]"};
	if (!arguments.empty())
		m_pAudio->SetHelmet(
		    arguments[0] == "off" ? std::string_view{} : std::string_view{arguments[0]});
	const std::string_view worn = m_pAudio->Helmet();
	console.Print(std::format("helmet: {}", worn.empty() ? "none" : worn));
}


void Application::UseHeadphones(Console::Console &console, std::span<const std::string> arguments)
{
	if (!m_pAudio)
		return;
	if (arguments.size() == 2)
	{
		Audio::Head head = m_pAudio->HeardByHead();
		const std::optional<float> percent = Core::ParseNumber<float>(arguments[1]);
		if (arguments[0] == "head")
			head.name = arguments[1];
		else if (arguments[0] == "size" && percent)
			head.fit.size = *percent / 100.0f;
		else if (arguments[0] == "shadow" && percent)
			head.fit.shadow = *percent / 100.0f;
		else
			throw std::invalid_argument{
			    "headphones [on|off|head <name>|size <percent>|shadow <percent>]"};
		m_pAudio->SetHead(head);
		KeepHead(m_settings->Values(), m_pAudio->HeardByHead());
		SaveSettings();
	}
	else if (!arguments.empty())
	{
		const std::optional<bool> on = Core::ParseSwitch(arguments[0]);
		if (!on || arguments.size() > 1)
			throw std::invalid_argument{
			    "headphones [on|off|head <name>|size <percent>|shadow <percent>]"};
		m_pAudio->SetHeadphones(*on);
		if (m_pAudio->Headphones() != *on)
		{
			console.Print("headphones: not switched on, as the log says why; still by speakers");
			return;
		}
		m_settings->Values().Set(kHeadphonesSetting, *on ? "true" : "false");
		SaveSettings();
	}
	const Audio::Head &head = m_pAudio->HeardByHead();
	std::string heads;
	for (const std::string_view name : Audio::kHeads)
		heads += std::format("{}{}", heads.empty() ? "" : ", ", name);
	console.Print(
	    std::format(
	        "headphones: {}, by the {} head of {}, size {:.0f} %, shadow {:.0f} %",
	        m_pAudio->Headphones() ? "on" : "off", head.name, heads, head.fit.size * 100.0f,
	        head.fit.shadow * 100.0f));
}


void Application::ChooseRanks(Console::Console &console, std::span<const std::string> arguments)
{
	if (!m_pAudio)
		return;
	if (arguments.size() == 2 && arguments[0] == "ask")
		m_pAudio->AskForRanks(arguments[1]);
	else if (arguments.size() == 1 && arguments[0] == "back")
		m_pAudio->LetGoOfRanks();
	else if (!arguments.empty())
		throw std::invalid_argument{"ranks [ask <set>|back]"};
	console.Print(std::format("ranks: {}", m_pAudio->RanksInForce()));
	if (!arguments.empty())
		return;
	const std::vector<Audio::RankedSound> ranked = m_pAudio->Ranked();
	if (ranked.empty())
		console.Print("no sound that ranks hold for");
	for (const Audio::RankedSound &sound : ranked)
	{
		const std::string place = sound.rank    ? std::format("rank {}", *sound.rank + 1)
		                          : sound.mixed ? "going"
		                                        : "left out";
		const std::string metres =
		    sound.metres ? std::format(", {:.0f} m off", *sound.metres) : std::string{};
		console.Print(
		    std::format(
		        "{}: {} at {:.0f} dB, matters {:+.0f}{}", place, sound.path, sound.decibels,
		        sound.matters, metres));
	}
}


namespace
{
// Three numbers of a command's; throws std::invalid_argument, naming one that is not.
glm::vec3 ParseVector(std::span<const std::string> texts)
{
	glm::vec3 vector{0.0f};
	for (int part = 0; part < 3; ++part)
	{
		const std::string &text = texts[static_cast<std::size_t>(part)];
		const std::optional<float> value = Core::ParseNumber<float>(text);
		if (!value)
			throw std::invalid_argument{std::format("'{}' is not a number", text)};
		vector[part] = *value;
	}
	return vector;
}
} // namespace


void Application::SetLook(std::span<const std::string> arguments)
{
	const bool off = arguments.size() == 2 && arguments[1] == "off";
	if (arguments.size() != 4 && !off)
		throw std::invalid_argument{"takes an entity and a point's three parts, or off"};
	std::optional<Animation::LookTarget> look;
	if (!off)
		look.emplace(ParseVector(arguments.subspan(1)));
	const entt::entity entity = SceneEntity(arguments[0]);
	m_pScene->Registry().get_or_emplace<Animation::PoseTargetsComponent>(entity).look = look;
}


void Application::SetReach(std::span<const std::string> arguments)
{
	const bool off = arguments.size() == 3 && arguments[2] == "off";
	if (arguments.size() != 5 && !off)
		throw std::invalid_argument{"takes an entity, a limb and a point's three parts, or off"};
	const entt::entity entity = SceneEntity(arguments[0]);
	auto &limbs = m_pScene->Registry().get_or_emplace<Animation::PoseTargetsComponent>(entity).limbs;
	if (off)
		limbs.erase(arguments[1]);
	else
		limbs[arguments[1]].position = ParseVector(arguments.subspan(2));
}


void Application::LayDecal(std::span<const std::string> arguments)
{
	if (arguments.size() != 8 && arguments.size() != 9)
		throw std::invalid_argument{
		    "takes a material, a half size, a point, a normal and perhaps an entity"};
	const std::optional<float> half = Core::ParseNumber<float>(arguments[1]);
	const glm::vec3 normal = ParseVector(arguments.subspan(5, 3));
	if (!half || !(*half > 0.0f) || glm::length(normal) == 0.0f)
		throw std::invalid_argument{"takes a half size above 0 and a normal with a length"};
	Scene::LayDecal(
	    m_pScene->Registry(),
	    arguments.size() == 9 ? SceneEntity(arguments[8]) : entt::entity{entt::null},
	    {.material = arguments[0]}, glm::dvec3{ParseVector(arguments.subspan(2, 3))},
	    glm::dvec3{normal}, glm::vec3{*half, *half, *half * kLaidDecalDepth});
}


void Application::SetLocomotion(std::span<const std::string> arguments)
{
	const bool off = arguments.size() == 2 && arguments[1] == "off";
	if (arguments.size() != 4 && !off)
		throw std::invalid_argument{"takes an entity and a velocity's three parts, or off"};
	entt::registry &registry = m_pScene->Registry();
	const entt::entity entity = SceneEntity(arguments[0]);
	if (off)
	{
		registry.remove<Animation::LocomotionComponent>(entity);
		return;
	}
	registry.get_or_emplace<Animation::LocomotionComponent>(entity).velocity =
	    ParseVector(arguments.subspan(1));
}


void Application::SetValue(std::span<const std::string> arguments)
{
	if (arguments.size() != 3)
		throw std::invalid_argument{"takes an entity, a value's name, and a number or off"};
	auto &values = m_pScene->Registry()
	                   .get_or_emplace<Animation::ValuesComponent>(SceneEntity(arguments[0]))
	                   .values;
	if (arguments[2] == "off")
	{
		values.erase(arguments[1]);
		return;
	}
	const std::optional<float> value = Core::ParseNumber<float>(arguments[2]);
	if (!value)
		throw std::invalid_argument{std::format("'{}' is not a number", arguments[2])};
	values[arguments[1]] = *value;
}


void Application::PlaceOrbitCamera(std::span<const std::string> arguments)
{
	if (arguments.size() < 3)
		throw std::invalid_argument{"takes a yaw, a pitch and a distance"};
	std::array<double, 3> values{};
	for (std::size_t index = 0; index < values.size(); ++index)
	{
		const std::string &text = arguments[index];
		const std::optional<double> value = Core::ParseNumber<double>(text);
		if (!value)
			throw std::invalid_argument{std::format("'{}' is not a number", text)};
		values[index] = *value;
	}
	if (!(values[2] > 0.0))
		throw std::invalid_argument{"the distance has to be more than zero"};
	const std::string name = Core::Join(arguments.subspan(3), " ");

	entt::registry &registry = m_pScene->Registry();
	entt::entity body = entt::null;
	if (!name.empty())
	{
		for (const auto [entity, target] : registry.view<const OrbitTarget>().each())
			if (target.name == name)
				body = entity;

		// A scene's entity by its id where no target the game marks has the name.
		if (body == entt::null)
			body = Scene::FindById(registry, name);
		if (body == entt::null)
			throw std::invalid_argument{std::format("there is no target '{}' in the scene", name)};
	}
	bool placed = false;
	for (const auto [camera, orbit] : registry.view<Scene::OrbitCameraComponent>().each())
	{
		if (body != entt::null)
			orbit.target = body;

		// Placed exactly where it is asked, not eased there, and allowed in as far as it was asked:
		// a frame is placed to be captured.
		orbit.yaw = values[0];
		orbit.pitch = values[1];
		orbit.distance = values[2];
		orbit.minDistance = std::min(orbit.minDistance, values[2]);
		orbit.transition = {};
		orbit.placed = false;
		placed = true;
	}
	if (!placed)
		throw std::invalid_argument{"the scene has no orbit camera"};
}


void Application::PlaySequence(std::string_view name, double from)
{
	entt::registry &registry = m_pScene->Registry();
	const entt::entity camera = Scene::ActiveCamera(registry);
	if (camera == entt::null)
	{
		Core::Log(Core::Severity::Warning, kShell, "No camera to play sequence '{}' on", name);
		return;
	}
	Scene::SequencePlayerComponent player;
	player.file = std::format("cinematics/{}.sequence.yaml", name);
	player.time = from;
	registry.emplace_or_replace<Scene::SequencePlayerComponent>(camera, std::move(player));
	Core::Log(Core::Severity::Info, kShell, "Playing sequence '{}' from {:.1f} s", name, from);
}


void Application::StopSequence()
{
	m_pScene->Registry().clear<Scene::SequencePlayerComponent>();
	m_pRenderer->SetLetterbox(0.0f);
	m_pRenderer->SetSequenceGrade({}, 0.0f, 0.0f);
	m_pRenderer->SetDepthOfField(0.0f, 0.0f, 0.0f);
	ShowShotsHair(false);
	ShowExposure();
	m_sequenceFade = {};
}


void Application::ShowExposure()
{
	const auto players = m_pScene->Registry().view<const Scene::SequencePlayerComponent>();
	if (m_heldExposure)
		m_pRenderer->SetExposure(*m_heldExposure, 1.0f);
	else if (!players.empty())
	{
		const auto &player = players.get<const Scene::SequencePlayerComponent>(players.front());
		m_pRenderer->SetExposure(player.exposure, player.exposureHeld);
	}
	else
		m_pRenderer->SetExposure(0.0f, 0.0f);
}


void Application::ShowShotsHair(bool cinematic)
{
	if (cinematic == m_hairBeforeShot.has_value())
		return;
	if (cinematic)
	{
		m_hairBeforeShot = m_pRenderer->GetCinematicHair();
		m_pRenderer->SetCinematicHair(true);
	}
	else
	{
		m_pRenderer->SetCinematicHair(*m_hairBeforeShot);
		m_hairBeforeShot.reset();
	}
}


void Application::ShowSequence(entt::registry &registry)
{
	const auto players = registry.view<const Scene::SequencePlayerComponent>();
	const Scene::SequencePlayerComponent *player =
	    players.empty() ? nullptr : &players.get<const Scene::SequencePlayerComponent>(players.front());
	m_pRenderer->SetLetterbox(player != nullptr ? player->letterbox : 0.0f);
	if (player != nullptr)
	{
		m_pRenderer->SetSequenceGrade(player->gradeLut, player->gradeStrength, player->weight);
		m_pRenderer->SetDepthOfField(player->focus, player->fNumber, player->depthOfField);
	}
	else
	{
		m_pRenderer->SetSequenceGrade({}, 0.0f, 0.0f);
		m_pRenderer->SetDepthOfField(0.0f, 0.0f, 0.0f);
	}

	ShowShotsHair(player != nullptr && player->cinematicHair);
	ShowExposure();
	m_sequenceFade = player != nullptr ? Fade{player->fadeColor, player->fade} : Fade{};
}


void Application::ApplyFade()
{
	if (m_prefetching)
	{
		m_pRenderer->SetFade(glm::vec3{0.0f}, 1.0f);
		return;
	}
	const Fade &shown = m_sequenceFade.amount > m_gameFade.amount ? m_sequenceFade : m_gameFade;
	m_pRenderer->SetFade(shown.colour, shown.amount);
}


void Application::SetLanguage(Console::Console &console, std::span<const std::string> arguments)
{
	if (arguments.size() > 1)
		throw std::invalid_argument{"takes a language, as de or pt-BR"};
	if (arguments.empty())
	{
		console.Print(
		    std::format(
		        "The screens are in '{}'; there are tables for {}", m_pUi->Strings().Language(),
		        Core::Join(Ui::StringTable::Languages(m_assets), ", ")));
		return;
	}
	m_pUi->SetLanguage(arguments[0]);
	m_settings->Values().Set(kLanguageKey, arguments[0]);
	SaveSettings();
	console.Print(std::format("The screens are in '{}'", arguments[0]));
}


void Application::SetGrade(std::span<const std::string> arguments)
{
	if (arguments.empty() || arguments.size() > 3)
		throw std::invalid_argument{"takes a table's name, a strength and a blend, or off"};
	entt::registry &registry = m_pScene->Registry();
	const auto graded = registry.view<Scene::ColourGradeComponent>();
	if (arguments[0] == "off")
	{
		registry.clear<Scene::ColourGradeComponent>();
		return;
	}
	float strength = 1.0f;
	if (arguments.size() >= 2)
	{
		const std::string &text = arguments[1];
		const std::optional<float> parsed = Core::ParseNumber<float>(text);
		if (!parsed || !(*parsed >= 0.0f) || !(*parsed <= 1.0f))
			throw std::invalid_argument{std::format("'{}' is not a strength from 0 to 1", text)};
		strength = *parsed;
	}
	float blend = 0.0f;
	if (arguments.size() == 3)
	{
		const std::string &text = arguments[2];
		const std::optional<float> parsed = Core::ParseNumber<float>(text);
		if (!parsed || !(*parsed >= 0.0f))
			throw std::invalid_argument{std::format("'{}' is not a blend of 0 seconds or more", text)};
		blend = *parsed;
	}

	// A name is a table in grades/; a path is taken as it is.
	const std::string &name = arguments[0];
	Scene::ColourGradeComponent grade{
	    name.find('/') != std::string::npos ? name : std::format("grades/{}.cube", name), strength,
	    blend};
	if (!graded.empty())
	{
		registry.replace<Scene::ColourGradeComponent>(graded.front(), std::move(grade));
		return;
	}

	// The scene's own grade, on its active camera, which a scene saved from the Scene panel keeps.
	const entt::entity camera = Scene::ActiveCamera(registry);
	if (camera == entt::null)
		throw std::invalid_argument{"the scene has no active camera to grade"};
	registry.emplace<Scene::ColourGradeComponent>(camera, std::move(grade));
}


void Application::FrameTarget(entt::registry &registry, entt::entity camera, entt::entity target)
{
	// Out to three of the target's radii, eased over two seconds from wherever the camera is.
	double radius = 50.0;
	if (const auto *marked = registry.try_get<OrbitTarget>(target))
		radius = std::max(radius, marked->radius);
	auto &orbit = registry.get<Scene::OrbitCameraComponent>(camera);
	if (const auto *pose = registry.try_get<Scene::CameraPoseComponent>(camera))
		orbit.transition =
		    Scene::CameraTransition{{pose->position, pose->orientation}, 2.0, Math::Easing::InOutCubic};
	orbit.target = target;
	orbit.minDistance = radius * 1.1;
	orbit.distance = radius * 3.0;
	orbit.placed = false;
}


void Application::SyncContexts()
{
	const std::string_view over = m_pPanels && m_pPanels->Arranging()                 ? "arranging"
	                              : (m_pUi && m_pUi->ModHasKeyboard()) || ModsShown() ? "windows"
	                                                                                  : "";
	if (m_devTools.showConsole == m_consoleContext && m_gameContext == m_pushedGameContext &&
	    over == m_overContext)
		return;

	// Down to the shell's, then up again in order, so the console is always on top.
	if (m_consoleContext)
		m_input.PopContext();
	if (!m_overContext.empty())
		m_input.PopContext();
	if (!m_pushedGameContext.empty())
		m_input.PopContext();
	if (!m_gameContext.empty())
		m_input.PushContext(m_gameContext);
	if (!over.empty())
		m_input.PushContext(over);
	if (m_devTools.showConsole)
		m_input.PushContext("console");
	m_pushedGameContext = m_gameContext;
	m_overContext = over;
	m_consoleContext = m_devTools.showConsole;
}


void Application::RequestClose()
{
	glfwSetWindowShouldClose(m_pRenderer->GetGLFWWindow(), GLFW_TRUE);
}


void Application::SaveSettings()
{
	if (!m_settings)
		return;
	m_settings->Joysticks().NameBound(m_input, m_glfwInput.ConnectedJoysticks());
	m_settings->Save(m_input);
	Core::Log(Core::Severity::Info, kShell, "Settings saved to {}", m_settings->File().string());
}


bool Application::SaveTo(std::string_view name)
{
	try
	{
		Save(name);
		return true;
	}
	catch (const std::exception &error)
	{
		Core::Log(Core::Severity::Error, kShell, "Not saved: {}", error.what());
		return false;
	}
}


void Application::Save(std::string_view name)
{
	const Profile::ScopedEvent event{"saves", name};
	const std::string path = SavePath(name);
	Sim::SaveGame save = Sim::SaveGame::Of(World(), std::string{name});
	save.info.writtenAt = std::chrono::duration_cast<std::chrono::seconds>(
	                          std::chrono::system_clock::now().time_since_epoch())
	                          .count();
	save.info.mods = m_mods;
	save.AddSection(std::string{Script::kStoreSection}, Script::WriteStore(Scripts().Store()));
	m_pGame->WriteSave(save, *this);
	const std::vector<std::byte> bytes = save.Write();
	m_assets.Write(path, bytes);
	if (m_showSaves)
		ShowSaves(true);
	Core::Log(
	    Core::Severity::Info, kShell, "Saved '{}' at step {}, {} bytes, to {}", name, save.info.step,
	    bytes.size(), (m_userPaths.userData / path).string());
}


bool Application::LoadFrom(std::string_view name)
{
	try
	{
		Load(name);
		return true;
	}
	catch (const std::exception &error)
	{
		Core::Log(Core::Severity::Error, kShell, "Not loaded: {}", error.what());
		return false;
	}
}


void Application::Load(std::string_view name)
{
	const Profile::ScopedEvent event{"saves", name};
	const std::string path = SavePath(name);
	const auto bytes = m_assets.Read(path);
	if (!bytes)
		throw std::runtime_error(std::format("there is no save '{}'", name));
	const Sim::SaveGame save = Sim::SaveGame::Read(*bytes);

	// Everything read before the world is replaced, so a save that does not fit changes nothing.
	// A save from before scripts kept keys holds none.
	const Sim::SaveSection *keys = save.FindSection(Script::kStoreSection);
	Script::ScriptStore store = keys ? Script::ReadStore(keys->data) : Script::ScriptStore{};
	m_pGame->ReadSave(save, *this);

	// What the last steps beside the frame made is heard before the world it belongs to goes.
	PublishStep();
	World().Load(save.world);
	Scripts().SetStore(std::move(store));
	ClearPick();
	m_simStepper->Resync();

	// The world is the save's now, so a restore that fails leaves no world to go back to: it ends the
	// run, at the next reach for the world, as a failed step does.
	try
	{
		m_pGame->Loaded(*this);
		Resync();
	}
	catch (const std::exception &error)
	{
		m_stepError = std::make_exception_ptr(
		    std::runtime_error{std::format(
		        "the game's restore of the save '{}' failed after its world was loaded: {}", name,
		        error.what())});
		std::rethrow_exception(m_stepError);
	}

	// Other mods may make another game of the save, which is the player's to judge: it loads.
	for (const std::string &difference : Sim::ModDifferences(save.info.mods, m_mods))
		Core::Log(
		    Core::Severity::Warning, kShell, "'{}' was saved with other mods: {}", name, difference);
	if (m_pModsScreen && !m_arguments.smokeTest)
		m_pModsScreen->OfferSave(save.info.mods);
	Core::Log(
	    Core::Severity::Info, kShell, "Loaded '{}' at step {}, saved by engine {}", name,
	    save.info.step, save.info.engineVersion);
}


SmokeActions Application::MakeSmokeActions()
{
	SmokeActions actions;
	actions.resize = [this](int width, int height)
	{ glfwSetWindowSize(m_pRenderer->GetGLFWWindow(), width, height); };
	actions.iconify = [this] { glfwIconifyWindow(m_pRenderer->GetGLFWWindow()); };
	actions.restore = [this] { glfwRestoreWindow(m_pRenderer->GetGLFWWindow()); };

	// The reload is the whole Load() path: the scene cleared and read again, so the renderer releases
	// what the new contents do not draw and keeps what they do. Every resource is read again too,
	// which is the hot-reload path a changed file takes - a model or texture uploaded over one a
	// frame in flight reads - without writing to the asset tree.
	actions.reload = [this]
	{
		ReloadScene();
		m_pResources->ReloadAll();
		m_smokeSceneNew = true;
	};

	// The pilot's stages are a game's to drive (DriveSmoke): the shell has nothing to fly.
	actions.pilot = [](bool) { return false; };
	actions.pick = [this]
	{
		int width = 0;
		int height = 0;
		glfwGetWindowSize(m_pRenderer->GetGLFWWindow(), &width, &height);
		return Pick({width * 0.5, height * 0.5});
	};

	// A pick against the snapshots is answered as it is made.
	actions.picking = [] { return false; };
	actions.saveAndLoad = [this]
	{
		const std::uint64_t saved = World().StateHash();
		if (!SaveTo("smoke") || !LoadFrom("smoke"))
			return false;
		const std::uint64_t loaded = World().StateHash();
		if (loaded != saved)
			Core::Log(
			    Core::Severity::Error, kShell, "The save loaded as {:#018x}, and was {:#018x} saved",
			    loaded, saved);
		return loaded == saved;
	};

	// The game UI's stage is the game's (DriveSmoke): the shell has no screen of its own to drive.
	actions.gameUi = [] { return std::optional<bool>{}; };
	actions.gameUiWaiting = [] { return false; };
	actions.gameUiAnswered = [] { return true; };
	actions.close = [this] { RequestClose(); };
	m_pGame->DriveSmoke(actions, *this);
	return actions;
}


void Application::Shutdown() noexcept
{
	if (m_state == State::Stopped)
		return;
	m_state = State::Stopping;
#ifndef NDEBUG
	m_pConsoleSocket.reset();
#endif

	// Steps under way beside the frame finished, and their events heard, before anything of the game
	// or the world goes; one that failed is reported here, as nothing may leave this function.
	try
	{
		PublishStep();
	}
	catch (const std::exception &e)
	{
		Core::Log(Core::Severity::Error, kShell, "The world's last steps failed: {}", e.what());
	}
	catch (...)
	{
		Core::Log(Core::Severity::Error, kShell, "The world's last steps failed");
	}
	m_stepError = nullptr;
	m_stepping = false;

	// Teardown in the reverse order of Init(). The renderer waits for the frame loop's last frame and
	// writes its last screenshots (Finish), and frees its GPU objects as it goes, after its own wait
	// for the device: no submitted command buffer outlives what it references.
	try
	{
		// The window's callbacks go before the window does.
		m_glfwInput.Detach();
		if (m_modSettings)
			m_modSettings->Write();
		if (m_pPanels)
			m_pPanels->Flush();

		// First of what is felt or heard, so nothing shakes through the rest.
		m_padMotors.reset();

		// The UI holds no device object: the renderer's copies of its textures go with the renderer.
		m_pFilms.reset();
		if (m_pAudio)
		{
			m_soundSources.Clear(*m_pAudio);
			if (m_drivenSounds)
				m_drivenSounds->Clear(*m_pAudio);
		}
		m_drivenSounds.reset();
		m_eventSounds.reset();
		m_pAudio.reset();
		m_pSavesModel = nullptr;
		m_pSubtitlesModel = nullptr;
		m_pSubtitles.reset();
		m_pModsScreen.reset();
		m_modMidi.reset();
		m_pModScreens.reset();
		m_pPanels.reset();
		m_pUi.reset();
		if (m_pRenderer)
			m_pRenderer->Finish();
	}
	catch (const std::exception &e)
	{
		// The destructor reaches here with an exception in flight, so nothing may leave this
		// function. The report that matters is the one the entry point prints about the exception
		// that unwound here, and an object this path could not release is a leak in a process the
		// operating system is already reclaiming.
		std::cerr << "Teardown: " << e.what() << '\n';
	}
	catch (...)
	{
		std::cerr << "Teardown: unknown error\n";
	}

	m_pRenderer.reset();

	// The scene's rigs are resource handles, released as it goes; then the manager, which holds no GPU
	// object once the renderer has released its handles, goes before the worker it posts to.
	m_pScene.reset();
	m_sceneUpdateSystem.reset();
	m_sequences.reset();
	m_pResources.reset();
	m_pIoWorker.reset();
	m_pWorkers.reset();

	// What holds into the world goes before the session that owns it. The scripts are the session's:
	// they read the stepper's snapshot only when called, and nothing calls them past here.
	m_pPicker.reset();

	// Waits for steps under way, which hold the stepper and the world.
	m_stepThread.reset();
	m_stepping = false;
	m_simStepper.reset();
	m_pShown = nullptr;
	m_shownSteps = {};
	if (m_pSession)
		m_pSession->Shutdown();

	// The smoke sequence is not reset: Run reads its verdict after this returns, and it holds
	// nothing of the engine's. Resetting it here once made that verdict unreachable, so a sequence
	// that never reached its last stage passed the gate.

	m_state = State::Stopped;
}


std::optional<Physics::CastHit> Application::CastThrough(const glm::dvec2 &point) const
{
	const std::optional<PickSpace> space = m_pGame->PickIn(*this);
	if (!space)
		return std::nullopt;
	int width = 0;
	int height = 0;
	glfwGetWindowSize(m_pRenderer->GetGLFWWindow(), &width, &height);
	if (width <= 0 || height <= 0)
		return std::nullopt;

	// The camera as it was drawn last frame, which is what the cursor is over, and the snapshots and
	// the alpha it drew them at: the commands phase comes before this frame's steps.
	const entt::registry &scene = m_pScene->Registry();
	const entt::entity half = Scene::HalfCamera(scene);
	glm::dvec2 size{width, height};
	glm::dvec2 within = point;
	if (half != entt::null)
		size.x /= 2.0;
	const bool second = half != entt::null && point.x >= size.x;
	if (second)
		within.x -= size.x;
	const Math::DRay ray = Render::ScreenRay(
	    second ? Render::CameraViewOf(scene, half) : Render::ActiveCameraView(scene), within, size);
	if (!m_pPicker)
		return std::nullopt;
	return m_pPicker->CastRay(
	    m_simStepper->Previous(), m_simStepper->Current(), m_simStepper->Alpha(), space->frame,
	    ray.origin, ray.direction, kPickDistance, {.ignore = space->ignore, .statics = space->statics});
}


std::string Application::WhatIsAt(glm::dvec2 point, std::uint32_t pictureWidth)
{
	int width = 0;
	int height = 0;
	glfwGetWindowSize(m_pRenderer->GetGLFWWindow(), &width, &height);
	if (pictureWidth != 0)
		point *= static_cast<double>(width) / std::min(pictureWidth, m_pRenderer->FrameWidth());
	if (!(point.x >= 0.0 && point.x < width && point.y >= 0.0 && point.y < height))
		throw std::invalid_argument{"the point is outside the window"};
	const std::optional<Physics::CastHit> hit = CastThrough(point);
	if (!hit)
		return "Nothing that has a body";
	std::string name = Describe(hit->entity);

	// Its shape's name says more than a number does, of what the game names nothing.
	const entt::registry &world = World().Registry();
	if (!m_pGame->Describe(hit->entity) && world.valid(hit->entity))
		if (const auto *pBody = world.try_get<Physics::Body>(hit->entity))
			name += std::format(" ({})", pBody->shape);
	return std::format("{}, {:.1f} m away", name, hit->distance);
}


bool Application::Pick(const glm::dvec2 &point)
{
	if (!m_pGame->PickIn(*this))
		return false;
	const std::optional<Physics::CastHit> hit = CastThrough(point);
	if (!hit)
	{
		m_picked.reset();
		Core::Log(Core::Severity::Info, kShell, "Picked nothing");
		return true;
	}
	m_picked = PickedMark{hit->entity, hit->distance, hit->point, hit->normal};
	Core::Log(
	    Core::Severity::Info, kShell, "Picked {} at {:.0f} m", Describe(hit->entity), hit->distance);
	return true;
}


void Application::Hover()
{
	const std::optional<Physics::CastHit> hit =
	    m_hoverCursor ? CastThrough(*m_hoverCursor) : std::nullopt;
	m_hovered = hit ? hit->entity : entt::null;
}


void Application::TakeEvents()
{
	for (const Sim::SimEvent &event : World().Events().Take())
	{
		if (m_pShown == nullptr && m_pModScreens)
			m_pModScreens->Dispatch(event, m_pGame->AskedByPlayer(event));
		else if (m_pShown == nullptr)
			Scripts().Dispatch(event);
		if (m_pGame->Hears(event))
			Scene::SendEvent(m_cues, event);
	}
}


entt::entity Application::ProxyOf(const entt::registry &registry, entt::entity simEntity)
{
	entt::entity proxy = entt::null;
	if (simEntity == entt::null)
		return proxy;
	for (const auto [entity, sim] : registry.view<const Scene::SimProxyComponent>().each())
		if (sim.simEntity == simEntity)
			proxy = entity;
	return proxy;
}


void Application::MarkScene(entt::registry &registry)
{
	// The outline the shell placed last frame comes off, and this frame's goes on: the proxies of the
	// simulation's entities come and go with its snapshots, so it is placed on what is there now. An
	// outline a scene file authored is its own, and stays.
	for (entt::entity *pOutlined : {&m_outlined, &m_hoverOutlined})
	{
		if (*pOutlined != entt::null && registry.valid(*pOutlined))
			registry.remove<Scene::OutlineComponent>(*pOutlined);
		*pOutlined = entt::null;
	}
	for (const entt::entity entity : std::exchange(m_lit, {}))
		if (registry.valid(entity))
			registry.remove<Scene::OutlineComponent>(entity);

	// What the list of costs has lit, as many as there are outlines for, with some left for the rest.
	constexpr std::size_t kMostLit = 200;
	constexpr glm::vec4 kLitColour{1.0f, 0.15f, 0.9f, 1.0f};
	for (const entt::entity entity : LitEntities(m_costs))
		if (m_lit.size() < kMostLit && registry.valid(entity) &&
		    !registry.all_of<Scene::OutlineComponent>(entity))
		{
			registry.emplace<Scene::OutlineComponent>(
			    entity, Scene::OutlineComponent{
			                Scene::OutlineStyle::Targeted, kLitColour, Scene::kMaxOutlineWidth});
			m_lit.push_back(entity);
		}

	// What the cursor is over, a fainter, narrower line than a selection's, unless it is what is
	// picked, which has its own.
	if (const entt::entity hovered = ProxyOf(registry, m_hovered);
	    hovered != entt::null && (!m_picked || m_picked->entity != m_hovered) &&
	    !registry.all_of<Scene::OutlineComponent>(hovered))
	{
		constexpr glm::vec4 kHoverColour{0.6f, 0.8f, 1.0f, 0.6f};
		constexpr float kHoverWidth = 6.0f;
		registry.emplace<Scene::OutlineComponent>(
		    hovered, Scene::OutlineComponent{Scene::OutlineStyle::Selected, kHoverColour, kHoverWidth});
		m_hoverOutlined = hovered;
	}
	if (!m_picked)
		return;
	const entt::entity proxy = ProxyOf(registry, m_picked->entity);
	if (proxy == entt::null || registry.all_of<Scene::OutlineComponent>(proxy))
		return;

	// What was picked is selected, a line about it; as the game's target, a glow.
	Scene::OutlineComponent outline;
	if (const std::optional<PickSpace> space = m_pGame->PickIn(*this); space && space->targeting)
	{
		outline.style = Scene::OutlineStyle::Targeted;
		outline.color = {1.0f, 0.2f, 0.1f, 2.0f};
		outline.width = 14.0f;
	}
	registry.emplace<Scene::OutlineComponent>(proxy, outline);
	m_outlined = proxy;
}


void Application::DrawPicked()
{
	if (!m_picked)
		return;

	// Where it was hit and the surface's normal there; a marker that keeps its size on the screen,
	// about a hundredth of the distance across.
	const glm::dvec3 at = m_picked->point;
	const double size = std::max(0.25, m_picked->distance * 0.01);
	constexpr glm::vec4 kMarker{1.0f, 0.8f, 0.2f, 1.0f};
	m_debugDraw.Sphere(at, size, kMarker, 24, Render::DebugDepth::Overlay);
	m_debugDraw.Line(
	    at, at + glm::dvec3{m_picked->normal} * size * 4.0, kMarker, Render::DebugDepth::Overlay);

	const ImGuiViewport *viewport = ImGui::GetMainViewport();
	ImGui::SetNextWindowPos(
	    {viewport->WorkPos.x + viewport->WorkSize.x - 12.0f, viewport->WorkPos.y + 12.0f},
	    ImGuiCond_Always, {1.0f, 0.0f});
	ImGui::SetNextWindowBgAlpha(0.45f);
	constexpr ImGuiWindowFlags kOverlay =
	    ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_AlwaysAutoResize |
	    ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav;
	if (ImGui::Begin("Picked", nullptr, kOverlay))
		ImGui::Text("%s  %.0f m", Describe(m_picked->entity).c_str(), m_picked->distance);
	ImGui::End();
}


void Application::AddOverlays()
{
	// The colours are those the lines are drawn in.
	const auto colour = [](const glm::vec4 &drawn, std::string_view means)
	{ return Render::ViewColour{glm::vec3{drawn}, means}; };
	m_views.AddOverlay(
	    {.name = std::string{kLightsOverlay},
	     .title = "Axes and lights' reach",
	     .shows = "Each mesh's own axes, and how far each light reaches, in its colour.",
	     .key = {{{1.0f, 0.1f, 0.1f}, "X"}, {{0.1f, 1.0f, 0.1f}, "Y, up"}, {{0.2f, 0.4f, 1.0f}, "Z"}},
	     .settings = {},
	     .missing = {},
	     .draw = [this](Render::DebugDraw &, std::span<const ViewSetting>) { DrawLights(); }});
	m_views.AddOverlay(
	    {.name = std::string{kBodiesOverlay},
	     .title = "Physics shapes",
	     .shows =
	         "The shapes things are bumped into and stood on by, which are simpler than what is drawn.",
	     .key =
	         {colour(kStaticBody, "Ground and walls"), colour(kKinematicBody, "Moved by the game"),
	          colour(kDynamicBody, "Moved by physics"), colour(kCharacterBody, "A character"),
	          colour(kSensorBody, "Only notices what is in it")},
	     .settings = {{"distance", "metres away", kBodiesDrawnTo, 1.0f, kBodiesDrawnTo}},
	     .missing = {},
	     .draw = [this](Render::DebugDraw &, std::span<const ViewSetting> settings)
	     { DrawBodies(settings[0].value); }});
	m_views.AddOverlay(
	    {.name = std::string{kNavigationOverlay},
	     .title = "Walkers' ground",
	     .shows = "Where those who walk by themselves may go, round what stands there, and their ways.",
	     .key =
	         {colour(kNavigationLines[0], "Where their ground ends"),
	          colour(kNavigationLines[1], "Between its pieces"),
	          colour(kNavigationLines[2], "A link, such as a jump or a door"),
	          colour(kNavigationWay, "The way a walker is going")},
	     .settings = {},
	     .missing = []
	     { return Reflect::Resolve("Ai.Walker") ? "" : "nobody in this game walks by themselves"; },
	     .draw = [this](Render::DebugDraw &, std::span<const ViewSetting>) { DrawNavigation(); }});
	m_views.AddOverlay(
	    {.name = std::string{kRoomsOverlay},
	     .title = "Rooms for sound",
	     .shows = "The boxes that give a place its echo, and the doors sound goes through.",
	     .key = {colour(kRoomBox, "A room"), colour(kDoorBox, "A door")},
	     .settings = {},
	     .missing = {},
	     .draw = [this](Render::DebugDraw &draw, std::span<const ViewSetting>)
	     {
		     Audio::RoomBoxes boxes;
		     Audio::FindRoomBoxes(m_pScene->Registry(), m_pResources.get(), boxes);
		     DrawBoxes(draw, boxes.rooms, kRoomBox);
		     DrawBoxes(draw, boxes.doors, kDoorBox);
	     }});
	m_views.AddOverlay(
	    {.name = std::string{kPickedOverlay},
	     .title = "Bounds of what was clicked",
	     .shows = "The ball round each part of the thing last clicked: it is drawn while any of the "
	              "ball is in view.",
	     .key = {colour(kPickedBounds, "A part's ball")},
	     .settings = {},
	     .missing = {},
	     .draw = [this](Render::DebugDraw &draw, std::span<const ViewSetting>)
	     {
		     if (!m_picked || !m_pRenderer)
			     return;
		     for (const Math::DSphere &ball :
		          m_pRenderer->DrawnBounds(ProxyOf(m_pScene->Registry(), m_picked->entity)))
			     draw.Sphere(ball.centre, ball.radius, kPickedBounds);
	     }});
	m_views.AddOverlay(
	    {.name = std::string{kHeldOverlay},
	     .title = "Hold the culling still",
	     .shows = "Only what is drawn from where you are now stays drawn, while you fly on: look back "
	              "to see "
	              "what was left out, and what was drawn though nothing of it showed.",
	     .key = {colour(kHeldView, "The view it was chosen for")},
	     .settings = {{"distance", "metres drawn", kHeldDrawnTo, 1.0f, kHeldDrawnMost}},
	     .missing = {},
	     .draw =
	         [this](Render::DebugDraw &draw, std::span<const ViewSetting> settings)
	     {
		     // From there itself they are the picture's own.
		     constexpr double kAway = 0.1;
		     const auto held = m_pRenderer ? m_pRenderer->CullingHeldFrom() : std::nullopt;
		     if (held && glm::distance(
		                     held->camera.position,
		                     Render::ActiveCameraView(m_pScene->Registry()).position) > kAway)
			     DrawHeldView(draw, *held, double{settings[0].value});
	     },
	     .warns =
	         [this]
	     {
		     return m_pRenderer && m_pRenderer->CullingHeldFrom()
		                ? "The culling is held still: things are missing on purpose. "
		                  "Light, shadows and reflections still go by where you are."
		                : "Getting ready to hold the culling still...";
	     }});
}


void Application::AddOverlay(ViewOverlay overlay)
{
	m_views.AddOverlay(std::move(overlay));
}


void Application::SetCostMarks(const Render::CostMarks &marks)
{
	for (const Render::DebugViewInfo &view : Render::kDebugViews)
		if (view.pMark != nullptr)
			m_views.SetMark(view.name, marks.*view.pMark);
	m_views.marks.scene = marks.scene;
	m_views.marks.surfaces = marks.surfaces;
}


std::string Application::DescribeCost() const
{
	const std::optional<Render::CostAtPointer> at = m_pRenderer->CostUnderPointer();
	return at ? DescribeCostAt(Render::InfoOf(m_views.Painted()), *at, NameDrawn(at->entity))
	          : std::string{};
}


std::optional<std::string> Application::NameDrawn(entt::entity entity) const
{
	const entt::registry &registry = m_pScene->Registry();
	if (!registry.valid(entity))
		return std::nullopt;
	if (const auto *pProxy = registry.try_get<Scene::SimProxyComponent>(entity))
		if (std::optional<std::string> name = m_pGame->Describe(pProxy->simEntity))
			return name;
	const auto *pId = registry.try_get<Scene::SceneEntityId>(entity);
	return pId != nullptr ? std::optional{pId->value} : std::nullopt;
}


void Application::MeasureCosts()
{
	m_costs.costs = m_pRenderer->MeasureScene(*m_pScene);
	SortWorst(m_costs.costs, m_costs.pBy);
	m_costs.framesLeft = CostsPanelState::kFramesBetween;
}


void Application::ListCosts(Console::Console &console, std::span<const std::string> arguments)
{
	constexpr std::size_t kListed = 20;
	const std::string word = arguments.empty() ? std::string{} : arguments[0];
	const auto numberAt = [&](std::size_t index, std::uint64_t otherwise)
	{
		if (arguments.size() <= index)
			return otherwise;
		const std::optional<std::uint64_t> number = Core::ParseNumber<std::uint64_t>(arguments[index]);
		if (!number)
			throw std::invalid_argument{std::format("'{}' is not a number", arguments[index])};
		return *number;
	};
	const auto kindOf = [](const std::string &name)
	{
		const auto found = std::ranges::find(Render::kCostKinds, name, &Render::CostKind::name);
		return found != Render::kCostKinds.end() ? &*found : nullptr;
	};
	const NameOf nameOf = [this](entt::entity entity) { return NameDrawn(entity); };
	if (word == "unwanted" && arguments.size() <= 2)
	{
		for (const std::string &line : DescribeWaste(m_pRenderer->TextureUses(), numberAt(1, kListed)))
			console.Print(line);
		return;
	}
	if (word == "mark" && arguments.size() == 3)
	{
		const Render::CostKind *pKind = kindOf(arguments[1]);
		const std::uint64_t mark = numberAt(2, 0);
		if (pKind == nullptr || mark == 0)
			throw std::invalid_argument{
			    "takes textures, triangles, draws or rays, and a number over 0"};
		m_views.marks.scene.*pKind->pAmount = pKind->bytes ? mark * Core::kMebibyte : mark;
		console.Print(
		    std::format("{}: {}", pKind->name, SayAmount(*pKind, m_views.marks.scene.*pKind->pAmount)));
		return;
	}
	if (word == "light" && arguments.size() == 2)
	{
		m_costs.lit.reset();
		if (arguments[1] == "off")
			return;
		const std::uint64_t line = numberAt(1, 0);
		if (line == 0 || line > m_listedCosts.things.size())
			throw std::invalid_argument{"takes a line's number in the last list, or off"};
		const Render::ThingCost &thing = m_listedCosts.things[line - 1];
		m_costs.lit = {thing.model, thing.material};
		m_costs.framesLeft = 0;
		console.Print("lit: " + SayThing(thing, nameOf));
		return;
	}
	const Render::CostKind *pBy = kindOf(word);
	const bool counted = word.empty() || word == "worst" || pBy != nullptr;
	if (!counted || arguments.size() > 2)
		throw std::invalid_argument{
		    "takes worst, textures, triangles, draws or rays and how many, or unwanted, mark or light"};
	m_listedCosts = m_pRenderer->MeasureScene(*m_pScene);
	SortWorst(m_listedCosts, pBy);
	for (const std::string &line :
	     DescribeCosts(m_listedCosts, m_views.marks.scene, nameOf, numberAt(1, kListed)))
		console.Print(line);
}


void Application::SwitchOverlay(std::string_view name, std::span<const std::string> arguments)
{
	const std::optional<bool> on =
	    arguments.empty() ? std::optional{!m_views.OverlayOn(name)} : Core::ParseSwitch(arguments[0]);
	if (!on)
		throw std::invalid_argument{"takes on or off"};
	m_views.TurnOverlay(name, *on);
	KeepViews();
}


std::string Application::WhyNoView(const Render::DebugViewInfo &view) const
{
	if (view.pNeeds == nullptr || !m_pRenderer)
		return {};
	const Render::PathState path = m_pRenderer->Paths().*view.pNeeds;
	return path.enabled ? std::string{} : path.why;
}


void Application::ReadViews()
{
	const Core::Config &values = m_settings->Values();
	m_views.ReadSets(values.GetString(kViewSetsKey).value_or(""));
	m_views.again = values.GetBool(kViewsAgainKey).value_or(false);

	// A test's picture, or a film's, has nothing over it but what it asks for.
	if (!m_views.again || m_arguments.smokeTest || m_arguments.frameStep > 0.0)
		return;
	for (const std::string &name : SplitNames(values.GetString(kLastViewsKey).value_or("")))
		try
		{
			m_views.Show(name);
		}
		catch (const std::invalid_argument &why)
		{
			Core::Log(
			    Core::Severity::Info, kShell, "A view of the last run is not back: {}", why.what());
		}
}


void Application::KeepViews()
{
	if (!m_settings)
		return;
	Core::Config &values = m_settings->Values();
	bool changed = false;
	const auto keep = [&](std::string_view key, const std::string &value, std::string_view unset)
	{
		if (values.GetString(key).value_or(std::string{unset}) == value)
			return;
		values.Set(key, value);
		changed = true;
	};
	keep(kViewSetsKey, m_views.SetsText(), "");
	keep(kViewsAgainKey, m_views.again ? "true" : "false", "false");
	keep(kLastViewsKey, m_views.again ? JoinNames(m_views.On()) : std::string{}, "");
	if (!changed)
		return;
	try
	{
		SaveSettings();
	}
	catch (const std::exception &e)
	{
		Core::Log(Core::Severity::Warning, kShell, "The views are not kept: {}", e.what());
	}
}


void Application::DrawLights()
{
	const entt::registry &registry = m_pScene->Registry();
	for (const auto [entity, world] :
	     registry.view<const Scene::WorldTransformComponent>(entt::exclude<Scene::HiddenComponent>)
	         .each())
	{
		const glm::dvec3 origin{world.matrix[3]};

		// The rotation without the scale: a mesh scaled twelve times would otherwise draw axes twelve
		// times as long.
		const glm::dmat3 basis{
		    glm::normalize(glm::dvec3{world.matrix[0]}), glm::normalize(glm::dvec3{world.matrix[1]}),
		    glm::normalize(glm::dvec3{world.matrix[2]})};
		if (registry.all_of<Scene::MeshComponent>(entity))
			m_debugDraw.Axes(origin, glm::quat_cast(basis), 0.3, Render::DebugDepth::Overlay);
		if (const auto *light = registry.try_get<Scene::LightComponent>(entity))
			DrawLight(m_debugDraw, *light, origin, -basis[2]);
	}
}


void Application::DrawBodies(float distance)
{
	if (!m_pPicker)
		return;
	const std::optional<PickSpace> space = m_pGame->PickIn(*this);
	if (!space)
		return;

	// The frame the game picks in is the scene's coordinates, as a pick's ray is cast in them; the
	// snapshots and alpha are the ones the sync phase placed the proxies at.
	const glm::dvec3 camera = Render::ActiveCameraView(m_pScene->Registry()).position;
	m_pPicker->DrawBodies(
	    m_simStepper->Previous(), m_simStepper->Current(), m_simStepper->Alpha(), space->frame, camera,
	    [&](entt::entity, const Physics::Body &body, const glm::dvec3 &from, const glm::dvec3 &to)
	    {
		    if (glm::distance(from, camera) <= double{distance})
			    m_debugDraw.Line(from, to, BodyColour(body), Render::DebugDepth::Overlay);
	    });
}


void Application::LoadNavigation()
{
	if (m_navigation)
		return;
	Ai::RegisterTypes();
	Sim::DefinitionRegistry definitions{m_assets};
	m_navigation = Ai::LoadNavigation(m_assets, definitions);
}


void Application::DrawNavigation()
{
	try
	{
		LoadNavigation();
	}
	catch (const std::exception &e)
	{
		Core::Log(Core::Severity::Error, kShell, "Walkers' ground is not shown: {}", e.what());
		m_views.TurnOverlay(kNavigationOverlay, false);
		return;
	}
	const std::optional<PickSpace> space = m_pGame->PickIn(*this);
	if (!space)
		return;

	// Waits for the steps under way beside the frame.
	Sim::SimWorld &world = World();
	const auto *pPhysics = dynamic_cast<const Physics::PhysicsWorld *>(
	    world.FindService(Physics::PhysicsWorld::kServiceName));
	if (pPhysics == nullptr)
		return;
	const entt::registry &registry = world.Registry();
	const auto line = [&](const Sim::Transform &on, const glm::dvec3 &from, const glm::dvec3 &to,
	                      const glm::vec4 &colour)
	{
		const auto drawn = [&](const glm::dvec3 &at)
		{ return on.position + (on.orientation * (at + glm::dvec3{0.0, kNavigationLift, 0.0})); };
		m_debugDraw.Line(drawn(from), drawn(to), colour, Render::DebugDepth::Overlay);
	};

	// By each mesh and what it is on.
	std::map<std::pair<std::string, entt::entity>, Sim::Transform> places;
	for (const auto [entity, walker, frame] :
	     registry.view<const Ai::Walker, const Sim::InFrame>().each())
	{
		const auto *pOn =
		    registry.valid(walker.on) ? registry.try_get<Sim::Transform>(walker.on) : nullptr;
		const Sim::Transform on = pOn != nullptr ? *pOn : Sim::Transform{};
		if (frame.frame != space->frame)
			continue;
		places.emplace(std::pair{walker.mesh, walker.on}, on);
		const auto *pTo = registry.try_get<Ai::WalkTo>(entity);
		const auto *pAt = registry.try_get<Sim::Transform>(entity);
		if (pTo == nullptr || pAt == nullptr || pTo->corners == 0)
			continue;
		line(
		    on, glm::conjugate(on.orientation) * (pAt->position - on.position), pTo->corner,
		    kNavigationWay);
		line(on, pTo->corner, pTo->after, kNavigationWay);
	}
	if (places.empty())
		for (const auto &[name, pMesh] : *m_navigation)
			places.emplace(std::pair{name, entt::entity{entt::null}}, Sim::Transform{});
	for (const auto &[place, on] : places)
	{
		const auto found = m_navigation->find(place.first);
		if (found == m_navigation->end())
			continue;
		const Ai::NavigationCuts cuts{
		    *found->second, Ai::BlockersOn(registry, *pPhysics, space->frame, on)};
		found->second->Lines(
		    cuts, [&](const glm::dvec3 &from, const glm::dvec3 &to, Ai::NavigationMesh::Line kind)
		    { line(on, from, to, kNavigationLines.at(static_cast<std::size_t>(kind))); });
	}
}


void Application::ClearPick()
{
	// Its outline off now, as a game clears it before it replaces the scene.
	if (m_outlined != entt::null && m_pScene && m_pScene->Registry().valid(m_outlined))
		m_pScene->Registry().remove<Scene::OutlineComponent>(m_outlined);
	m_outlined = entt::null;
	if (m_hoverOutlined != entt::null && m_pScene && m_pScene->Registry().valid(m_hoverOutlined))
		m_pScene->Registry().remove<Scene::OutlineComponent>(m_hoverOutlined);
	m_hoverOutlined = entt::null;
	m_hovered = entt::null;
	m_picked.reset();
}


std::string Application::Describe(entt::entity simEntity) const
{
	if (std::optional<std::string> name = m_pGame->Describe(simEntity))
		return *std::move(name);
	return std::format("Entity {:#x}", entt::to_integral(simEntity));
}


Sim::SimWorld &Application::World()
{
	FinishStep();
	return m_pShown != nullptr ? *m_pShown : m_pSession->World();
}


void Application::Show(Sim::SimWorld *world, ShownSteps steps)
{
	Sim::SimWorld *pShown = world == &m_pSession->World() ? nullptr : world;
	JETTISON_VERIFY(pShown == nullptr || (steps.seconds && steps.step));
	PublishStep();
	m_pShown = pShown;
	m_shownSteps = pShown != nullptr ? std::move(steps) : ShownSteps{};
	FollowWorld();
}


void Application::FollowWorld()
{
	Sim::SimWorld &world = World();
	m_simStepper.emplace(world, m_shownSteps.step);
	m_pPicker.reset();
	if (auto *physics = dynamic_cast<Physics::PhysicsWorld *>(
	        world.FindService(Physics::PhysicsWorld::kServiceName)))
		m_pPicker = std::make_unique<Physics::SnapshotPicker>(*physics);

	// The stepper's current snapshot is the one after the step whose events the scripts are given.
	Scripts().ReadFrom(m_simStepper->Current());
}


void Application::Resync()
{
	PublishStep();
	m_simStepper->Resync();
}


void Application::FinishStep()
{
	// A step that failed leaves the world part-way through it, so every later reach for the world
	// fails as the first did, and the frame loop ends on it as it would stepping in the frame.
	if (m_stepError)
		std::rethrow_exception(m_stepError);
	if (!m_stepping)
		return;
	m_stepping = false;
	try
	{
		m_stepThread->Wait();
	}
	catch (...)
	{
		m_stepError = std::current_exception();
		throw;
	}
}


void Application::PublishStep()
{
	FinishStep();
	if (!m_publishPending)
		return;
	m_publishPending = false;
	m_simStepper->Publish();
	TakeEvents();
}


Scene::Scene &Application::Scene()
{
	JETTISON_ASSERT(m_pScene);
	return *m_pScene;
}


const Sim::Snapshot &Application::Snapshot() const
{
	return m_simStepper->Current();
}


const Sim::Snapshot &Application::Previous() const
{
	return m_simStepper->Previous();
}


double Application::Alpha() const
{
	return m_simStepper->Alpha();
}


entt::entity Application::ActiveCamera() const
{
	return Scene::ActiveCamera(m_pScene->Registry());
}


void Application::SetCinematicHair(bool enabled)
{
	// Under a shot's own, which has it back when it ends.
	if (m_hairBeforeShot)
		m_hairBeforeShot = enabled;
	else
		m_pRenderer->SetCinematicHair(enabled);
}


void Application::SetFade(const glm::vec3 &colour, float amount)
{
	m_gameFade = {colour, amount};
}


bool Application::SceneReady() const
{
	return !m_prefetching;
}


void Application::BeginPrefetch()
{
	// Its models asked for now, and the scene held behind a full fade until they are in (J13): not
	// ready from here (SceneReady), the game's SceneLoaded included. The first scene loads before the
	// renderer is made, which begins the hold again once it is (InitRenderer), its wait timed from
	// there. A shell with no renderer, and none being made, has no models to wait for.
	if (!m_pRenderer && m_state != State::Initialising)
		return;
	m_prefetching = true;
	m_prefetchStart = std::chrono::steady_clock::now();
	m_prefetchFrames = 0;
	HoldForModels();
}


void Application::HoldForModels()
{
	if (!m_prefetching || !m_pRenderer)
		return;
	const bool settled = m_pRenderer->PrefetchScene(*m_pScene);
	++m_prefetchFrames;
	const bool late =
	    m_arguments.frameStep > 0.0
	        ? static_cast<double>(m_prefetchFrames) * m_arguments.frameStep > kPrefetchSeconds
	        : std::chrono::steady_clock::now() - m_prefetchStart >
	              std::chrono::duration<double>{kPrefetchSeconds};
	if (!settled && !late)
		return;
	if (!settled)
		Core::Log(
		    Core::Severity::Warning, kShell, "The scene is shown with models still loading, after {} s",
		    kPrefetchSeconds);
	else
		Core::Log(
		    Core::Severity::Debug, kShell, "The scene's models are in, {} ms after it loaded",
		    std::chrono::duration_cast<std::chrono::milliseconds>(
		        std::chrono::steady_clock::now() - m_prefetchStart)
		        .count());
	m_prefetching = false;
}


Vfs::FileSystem &Application::Assets()
{
	return m_assets;
}


Resource::ResourceManager &Application::Resources()
{
	JETTISON_ASSERT(m_pResources);
	return *m_pResources;
}


Input::InputSystem &Application::Input()
{
	return m_input;
}


Video::Films *Application::Films()
{
	return m_pFilms.get();
}


const Ui::Subtitles *Application::Subtitles() const
{
	return m_pSubtitles.get();
}


Cues::CueQueue &Application::Cues()
{
	return m_cues;
}


Audio::AudioSystem *Application::Audio()
{
	return m_pAudio.get();
}


Audio::Rooms *Application::Rooms()
{
	return m_rooms ? &*m_rooms : nullptr;
}


void Application::GiveModsMidi(Input::MidiExchange *pExchange)
{
	m_modMidi.reset();
	if (pExchange != nullptr)
		m_modMidi.emplace(*pExchange, Scripts());
}


void Application::ModScreensCommand(Console::Console &console, std::span<const std::string> arguments)
{
	if (!m_pModScreens)
		throw std::invalid_argument{"there is no UI yet"};
	const std::string_view way = arguments.empty() ? std::string_view{} : arguments[0];
	constexpr std::size_t kPressNamed = 3;
	if (way == "press" && arguments.size() >= kPressNamed)
		m_pModScreens->Press(arguments[1], arguments[2], arguments.subspan(kPressNamed));
	else if (
	    arguments.size() > 1 || !(way.empty() || way == "close" || way == "take" || way == "return"))
		throw std::invalid_argument{"takes close, take, return, or press, a script and a name"};
	else if (way == "return")
		m_pUi->ReturnKeyboard();
	else if (
	    (way == "close" && !m_pModScreens->CloseFront()) || (way == "take" && !m_pUi->TakeKeyboard()))
		throw std::invalid_argument{"no mod has a window open"};
	const std::vector<std::string> open = m_pModScreens->Describe();
	if (open.empty())
		console.Print("No mod has a document open");
	for (const std::string &line : open)
		console.Print(line);
}


void Application::ApplyMods()
{
	HoldMods(m_modList, m_areas, Scripts(), m_pModScreens.get());
	const ModChange change = ShowLiveMods(m_modList, m_assets);
	if (change.shown.empty() && change.hidden.empty())
		return;
	m_mods = LoadedMods(m_modList, m_assets);
	FinishStep();
	FollowMods(change, m_assets, *m_pSession, *m_modActions, m_pModScreens.get(), m_pUi.get());
}


bool Application::ModsShown() const
{
	return m_pModsScreen && m_pModsScreen->Shown();
}


void Application::ShowMods(bool shown)
{
	if (!m_pModsScreen)
		return;
	if (shown)
		ShowSaves(false);
	m_pModsScreen->Show(shown);
}


void Application::SetServerMods(const Host::WorldContent *pServer)
{
	if (!m_pModsScreen)
		return;
	if (pServer == nullptr)
	{
		m_pModsScreen->SetServerMods(std::nullopt);
		return;
	}
	std::vector<std::string> mods;
	for (const Host::WorldPackage &package : pServer->packages)
		if (package.mount.starts_with(Host::kModMountPrefix))
			mods.push_back(package.mount.substr(Host::kModMountPrefix.size()));
	m_pModsScreen->SetServerMods(std::move(mods));
}


std::vector<ModStatus> Application::ModStatuses()
{
	return DescribeMods(
	    m_modList, m_assets, m_pSession ? &Scripts() : nullptr, m_pModScreens.get(), m_areas);
}


ModWays Application::WaysOfMods()
{
	return {[this] { ApplyMods(); }, [this] { return ModStatuses(); }, m_areas};
}


void Application::HoldMouse(bool held)
{
	m_mouseAsked = held;
}


void Application::GiveModsPlace(std::string_view name, Scene::ScreenHandle screen)
{
	if (m_pModScreens)
		m_pModScreens->GivePlace(name, screen);
}


void Application::AllowPanel(Ui::DocumentHandle document)
{
	if (m_pPanels)
		m_pPanels->Add(document, {});
}


bool Application::ArrangePanels(bool arranging)
{
	return m_pPanels && m_pPanels->Arrange(arranging);
}


void Application::SetGameContext(std::string_view context)
{
	m_gameContext = context;
	SyncContexts();
}


Script::ScriptHost &Application::Scripts()
{
	FinishStep();
	return m_pSession->Scripts();
}


Sim::Controller Application::Player() const
{
	return kLocalPlayer;
}


void Application::SetPalette(std::string_view name)
{
	const std::optional<DevTools::Palette> palette = PaletteNamed(name);
	if (!palette)
		throw std::invalid_argument{
		    std::format("'{}' is no palette: latte, frappe, macchiato or mocha", name)};
	m_theme.palette = *palette;
	Keep(kPaletteKey, std::string{name});
}


void Application::Keep(std::string_view key, std::string value)
{
	if (!m_settings)
		return;
	try
	{
		m_settings->Values().Set(key, std::move(value));
		SaveSettings();
	}
	catch (const std::exception &e)
	{
		// The run is in it all the same; the next start is in the one kept before.
		Core::Log(Core::Severity::Warning, kShell, "{} is not kept: {}", key, e.what());
	}
}


std::vector<DisplaySetting> Application::DisplaySettings() const
{
	if (!m_display || !m_pRenderer)
		return {};
	std::vector<DisplaySetting> settings = m_display->Settings(*m_pRenderer);
	if (!m_rumble || m_rumble->CueNames().empty())
		std::erase_if(
		    settings, [](const DisplaySetting &setting) { return setting.key == kRumbleKey; });
	if (!m_hasSubtitlesDocument)
		std::erase_if(
		    settings,
		    [](const DisplaySetting &setting)
		    {
			    return setting.key == kSubtitlesKey || setting.key == kCaptionsKey ||
			           setting.key == kSubtitleSizeKey || setting.key == kSubtitleBackingKey;
		    });
	return settings;
}


void Application::SetDisplaySetting(std::string_view key, std::string_view value)
{
	if (!m_display || !m_pRenderer)
		throw std::invalid_argument{"the renderer has not started"};

	// One this run does not offer is not kept for another either.
	if (const std::vector<DisplaySetting> offered = DisplaySettings();
	    std::ranges::find(offered, key, &DisplaySetting::key) == offered.end())
		throw std::invalid_argument{std::format("'{}' is no display setting", key)};
	Keep(key, m_display->Set(key, value, *m_pRenderer));
	if (key == kCinematicHairKey)
		SetCinematicHair(m_display->CinematicHair());
}


void Application::SayDisplaySetting(Console::Console &console, std::span<const std::string> arguments)
{
	if (arguments.size() > 2)
		throw std::invalid_argument{"takes a display setting's key and its value"};
	if (arguments.size() == 2)
		SetDisplaySetting(arguments[0], arguments[1]);
	bool found = false;
	for (const DisplaySetting &setting : DisplaySettings())
	{
		if (!arguments.empty() && setting.key != arguments[0])
			continue;
		found = true;
		std::vector<std::string> choices;
		choices.reserve(setting.choices.size());
		for (const DisplayChoice &choice : setting.choices)
			choices.push_back(
			    choice.why.empty() ? choice.value : std::format("{} ({})", choice.value, choice.why));
		console.Print(
		    std::format(
		        "{} {}{}{}, of {}", setting.key, setting.value,
		        setting.why.empty()
		            ? ""
		            : std::format(", in this run {} ({})", setting.current, setting.why),
		        setting.restart ? ", from the next start" : "", Core::Join(choices, ", ")));
	}
	if (!arguments.empty() && !found)
		throw std::invalid_argument{std::format("'{}' is no display setting", arguments[0])};
}


std::string_view Application::Palette() const
{
	return DevTools::PaletteName(m_theme.palette);
}


Core::Config &Application::UserSettings()
{
	if (!m_settings)
		throw std::logic_error{"the settings are not read yet"};
	return m_settings->Values();
}

} // namespace Jettison::App
