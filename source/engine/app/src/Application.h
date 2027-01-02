#pragma once

#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <filesystem>
#include <glm/vec2.hpp>
#include <glm/vec3.hpp>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <vector>

#include <jettison/ai/Navigation.h>
#include <jettison/app/AppArguments.h>
#include <jettison/app/Game.h>
#include <jettison/app/Rumble.h>
#include <jettison/app/SmokeSequence.h>
#include <jettison/audio/AudioSystem.h>
#include <jettison/audio/DrivenSounds.h>
#include <jettison/audio/Echoes.h>
#include <jettison/audio/EventSounds.h>
#include <jettison/audio/Rooms.h>
#include <jettison/audio/SoundSources.h>
#include <jettison/console/Console.h>
#include <jettison/cues/CueQueue.h>
#include <jettison/devtools/Theme.h>
#include <jettison/devtools/Views.h>
#include <jettison/ecs/Scheduler.h>
#include <jettison/host/Session.h>
#include <jettison/input/Actions.h>
#include <jettison/input/ShellActions.h>
#include <jettison/platform/Crash.h>
#include <jettison/platform/Paths.h>
#include <jettison/reflect/Reflect.h>
#include <jettison/render/Clusters.h>
#include <jettison/render/DebugDraw.h>
#include <jettison/render/FrameStats.h>
#include <jettison/render/RayTracing.h>
#include <jettison/render/Temporal.h>
#include <jettison/scene/SceneSystems.h>
#include <jettison/script/ScriptHost.h>
#include <jettison/sim/DefinitionRegistry.h>
#include <jettison/sim/Reason.h>
#include <jettison/sim/SaveGame.h>
#include <jettison/sim/SimWorld.h>
#include <jettison/sim/Stepper.h>
#include <jettison/time/Clock.h>
#include <jettison/ui/Published.h>
#include <jettison/ui/UiSystem.h>
#include <jettison/vfs/FileSystem.h>
#include <jettison/video/Films.h>

#include "ConsoleSocket.h"
#include "CostList.h"
#include "DisplayControl.h"
#include "FramePacer.h"
#include "GlfwInput.h"
#include "HudPanels.h"
#include "ModActions.h"
#include "ModFiles.h"
#include "ModMidi.h"
#include "ModScreens.h"
#include "ModSettings.h"
#include "Mods.h"
#include "ModsScreen.h"
#include "PadMotors.h"
#include "Recorder.h"
#include "Saves.h"
#include "Settings.h"
#include "StepThread.h"
#include "SubtitlesScreen.h"
#include "ViewList.h"
#include "ViewsPanel.h"

namespace Jettison::Jobs
{
class IoWorker;
class WorkerPool;
} // namespace Jettison::Jobs
namespace Jettison::Resource
{
class ResourceManager;
}
namespace Jettison::Render
{
class IRenderer;
}
namespace Jettison::Scene
{
class Scene;
}
namespace Jettison::Profile
{
struct Frame;
}

namespace Jettison::Physics
{
class PhysicsWorld;
class SnapshotPicker;
struct CastHit;
} // namespace Jettison::Physics

namespace Jettison::App
{

// The app shell: what the engine is when it runs. It owns the subsystems, opens the window, runs
// the frame loop, and owns the teardown.
//
// The lifecycle is explicit and total. Init() builds the subsystems in stages that each have a
// name, so a start-up that fails says which stage it failed in; RunFrameLoop() is the frame loop;
// Shutdown() releases in the reverse order, from the destructor as well as from the loop: the
// threads and the session that step the world are stopped in an order the members' destructors
// alone do not give. GPU objects free themselves: the renderer waits for its last frame as it goes.
//
// The state machine is private and exists for one reason: Shutdown() is guarded by it, so the
// loop and ~Application can both ask for teardown and the second one is free.
//
// A game composed into it (Game) is given its points in the lifecycle, and reads the shell through
// Shell; with none, the shell is the engine with no game, and its hooks are Game's own, which do
// nothing.
class Application final : private Shell
{
	// The app suite's view of the shell's stages, which it runs without a window (GameTests.cpp).
	friend struct ApplicationProbe;

  public:
	// The world is the game's (Host::Game), started in the resources stage; none is the shell's own.
	Application(
	    AppArguments arguments, std::string windowTitle, Game *game = nullptr,
	    std::unique_ptr<Host::Game> world = {});

	~Application();

	Application(const Application &) = delete;

	Application &operator=(const Application &) = delete;

	// Init, the frame loop, Shutdown, then the headless sequence's verdict. A sequence that did
	// not walk its stages throws: it is the render test's gate, and a run that got there by
	// skipping a stage has to fail. Teardown has run by the time this throws, and ~Application
	// covers the paths that throw earlier.
	void Run();

  private:
	enum class State
	{
		Uninitialised,
		Initialising,
		Ready,
		Running,
		Stopping,
		Stopped
	};

	// The stages of Init(), in dependency order: the resource manager loads the scene's rigs and
	// the renderer's models, materials and textures, and the scene needs no device, so it loads
	// before the renderer opens the window.
	void Init();

	// The whole run of --describe: the content brought as far as the world, and told.
	void DescribeContent();

	// The whole run of --check: all that is wrong with the content told, and thrown as one if anything
	// is.
	void CheckContent();

	// Every definition presentation reads, the shell's and the game's, for a run that looks at them
	// alone.
	void LoadPresentationDefinitions(Sim::DefinitionRegistry &definitions) const;

	// Where the user's files are: AppArguments::userDirectory, or the XDG directories.
	void FindUserPaths();

	// The same, and the settings and bindings read from them.
	void InitUser();

	// The mounts, the resource manager, the world's session over the mounts (Host::Session) and the
	// mods' scripts on its world.
	void InitResources();

	void InitScene();

	// Loads the scene, then the game's hook (Game::SceneLoaded).
	void LoadScene();

	// The scene the run has: the content's by its path, or the name of --scene's file.
	std::string SceneName() const;

	// The scene's set of sound ranks is the level's, and what was asked for over the last one's goes.
	void TakeLevelRanks();

	// The smoke sequence's reload: the game told the scene is going (Game::SceneUnloading), and it
	// loaded again.
	void ReloadScene();

	void InitRenderer();

	void InitWindow();

	// The game UI over the window (docs/ui.md): its fonts, the saved games' data model
	// and document, read through the asset tree, then the game's (Game::OpenUi).
	void InitUi();

	// The game's sound (docs/audio.md): the mixer, its buses' volumes from the
	// settings, the event sounds the definitions name, and the music. Needs no window.
	void InitAudio();

	// The shakes the definitions name, listened for (docs/ui.md, "Rumble"). Needs no window.
	void InitRumble();

	// The ground near where the frame is seen from brought in, and what it has left let go.
	void StreamTerrain();

	// The clips' and the sequences' events of the frame sent as cues, and every cue sent since the last
	// frame's delivered: the listener is put at the camera first, as their sounds start.
	void DeliverCues(const entt::registry &registry);

	// What the gamepads' motors are to do this frame, of so many seconds: nothing, and every shake
	// over, while the window has not the focus or the world stands still.
	PadLevels ShakePads(double seconds, bool focused);

	// Whether the world has stood still for longer than a frame may wait for it.
	bool Paused() const;

	// Has each cue a scene's emitters burst on listened for, from the first frame one names it.
	void HearForEmitters(const entt::registry &registry);

	// The moment this frame shows its lights at.
	Scene::LightMoment Moment() const;

	// The scene's sources and the mixer's frame.
	void UpdateAudio(entt::registry &registry, double deltaTime);

	// The rooms heard from the listener's place, the scene's air, and what answers in it by the bodies
	// in the frame the game picks in: nothing does for a game that picks in none.
	void HearOutdoors(
	    const entt::registry &registry, const glm::dvec3 &listener,
	    std::span<const Audio::HeardRoom> rooms);

	// What stands before a sound (Obstruction), in the frame the game picks in: nothing does for a game
	// that picks in none.
	std::optional<std::string_view> SoundObstructed(
	    const glm::dvec3 &listener, const glm::dvec3 &sound, entt::entity emitter) const;

	// A bus's volume, or the rooms', from the settings, or 1 when they name none.
	float SettingVolume(std::string_view name);

	// Where presentation shows a simulation's entity this frame: between the last two steps, as the
	// scene does.
	std::optional<glm::dvec3> ShownAt(entt::entity entity) const;

	// The frame's systems, one or two to a phase; registered in the constructor, so a mistake in
	// the order is a start-up error, before a window opens.
	void RegisterFrameSystems();

	// The frame loop, and one frame of it: the scheduler's phases in order (Ecs::kTickPhases).
	void RunFrameLoop();

	// The run's end, where a failure is still the run's and not the teardown's: the steps under way
	// beside the last frame taken in and the renderer's last frames finished, then what JudgeRun and
	// the benchmark's report read after the teardown. Throws what either failed with.
	void FinishRun();

	// What the run did, read after its teardown: throws std::runtime_error naming a screenshot that
	// was not written, or the headless sequence's or a check's failure, which the exit status says.
	void JudgeRun() const;

	void Tick();

	// Runs a --run line as typed into the console; a line the console refuses throws, since a frame
	// captured from the wrong place is worse than none.
	void RunCommandLine(const std::string &line);

	// The frame drawn, for a recorded run: only what the recording draws, kept once it is whole.
	void RenderRecorded(std::span<const Render::ScreenSource> screens, double presentationTime);

	// The recording's frames drawn by now handed to the recorder (IRenderer::TakeSample).
	void TakeSamples(bool all);

	// Runs the --run lines that fall due at the start of this frame.
	void RunDueCommands();

#ifndef NDEBUG
	// Runs the lines that came to the socket since the last frame. One that the console refuses is told
	// so to whoever sent it, and the run goes on.
	void ServeLines();
#endif

	void PollInput();

	// The frame's camera input, into the scene's orbit rigs.
	void DriveCameras(entt::registry &registry, double deltaTime);

	// Moves each orbit camera to the next target (OrbitTarget), with a transition.
	void NextCameraTarget(entt::registry &registry);

	// Points the orbit camera at the target, out to three of its radii, eased from wherever the camera
	// is.
	void FrameTarget(entt::registry &registry, entt::entity camera, entt::entity target);

	// The console's orbit command: every orbit camera placed at once at a yaw, pitch and distance,
	// about the target named if one is. Throws, saying why, on what it cannot do.
	void PlaceOrbitCamera(std::span<const std::string> arguments);

	// The console's shape command: a shape's weight set by its name on the scene's entity of that id
	// (Animation::ShapeWeightsComponent), or given back to its clip by off. Throws, saying why, for an
	// entity the scene lacks or a weight that is not a number.
	void SetShapeWeight(std::span<const std::string> arguments);

	// The console's display command: a UI document on a screen of its own, shown at a place of the
	// scene's entity of that id (Scene::ScreensComponent). Throws, saying why, for an entity the scene
	// lacks, and as the UI does for a size or a document it refuses, leaving what the place showed.
	void SetDisplay(std::span<const std::string> arguments);

	// The console's setting: a display setting set, or said, or all of them said.
	void SayDisplaySetting(Console::Console &console, std::span<const std::string> arguments);

	// A setting of the player's into the settings and their file, or a warning that it is not kept.
	void Keep(std::string_view key, std::string value);

	// The console's film command: a film looped on a screen of its own at a place of the scene's entity
	// of that id, its sound from the entity, from a time in seconds. Throws, saying why, as SetDisplay
	// does and for a film refused (Video::Film::Film), leaving what the place showed.
	void PlayFilm(std::span<const std::string> arguments);

	// The console's camera command: what a camera of the scene's sees, drawn onto a screen of its own
	// at a place of the scene's entity of that id (Scene::ScreenCameraComponent). Throws, saying why,
	// as SetDisplay does and for an entity that is no camera.
	void ShowCamera(std::span<const std::string> arguments);

	// A screen a console command made, shown at a place of the scene's entity of that id, or for null
	// in the UI's images of that name; the one a command put there before goes.
	void PutScreen(
	    const std::string &id, const std::string &place, entt::entity entity,
	    Scene::ScreenHandle screen, float brightness);

	// The scene's entity of that id; throws std::invalid_argument, saying so, for one it lacks.
	entt::entity SceneEntity(std::string_view id) const;

	// The console's tag command: a tag held once more on the scene's entity of that id
	// (Cues::HoldTag), or one hold on it let go by off. Throws, saying why, for an
	// entity the scene lacks, a tag that is not one, or one it does not hold.
	void SetTag(std::span<const std::string> arguments);

	// The console's say command: a line of dialogue on the scene's entity of that id, in place of any
	// sound it has (Audio::SoundComponent). Throws, saying why, for an entity the scene lacks.
	void SayLine(std::span<const std::string> arguments);

	// The console's cue command: a cue of that name from the scene's entity of that id, or from the
	// listener's place. Throws, saying why, for a name that is not one or an entity the scene lacks.
	void SendCue(std::span<const std::string> arguments);

	// The console's rooms command: the rooms heard at the camera said, or their boxes drawn or not.
	void ShowRooms(Console::Console &console, std::span<const std::string> arguments);

	// The console's ranks command: the set of ranks in force, and every sound it holds for and its
	// place; or asks for a set, or goes back to the level's.
	void ChooseRanks(Console::Console &console, std::span<const std::string> arguments);

	// The console's helmet command: which the listener wears, once they have put on or taken off what
	// is asked.
	void WearHelmet(Console::Console &console, std::span<const std::string> arguments);

	// The console's headphones command: whether they are listened with, once that is set and saved.
	void UseHeadphones(Console::Console &console, std::span<const std::string> arguments);

	// The console's decal command (Scene::LayDecal). Throws, saying why, for what is not as it asks.
	void LayDecal(std::span<const std::string> arguments);

	// The console's locomotion command: the velocity, on its model's axes, the blend spaces of the
	// scene's entity of that id play by (Animation::LocomotionComponent), or none by off. Throws,
	// saying why, for an entity the scene lacks or a velocity that is not three numbers.
	void SetLocomotion(std::span<const std::string> arguments);

	// The console's value command: a value the control file of the scene's entity of that id asks for
	// (Animation::ValuesComponent), or none by off. Throws, saying why, for an entity the scene lacks
	// or what is not a number.
	void SetValue(std::span<const std::string> arguments);

	// The console's look command: the point, in its model's space, the scene's entity of that id looks
	// at (Animation::PoseTargetsComponent), or none by off. Throws, saying why, for an entity the scene
	// lacks or a point that is not three numbers.
	void SetLook(std::span<const std::string> arguments);

	// The console's reach command: the point, in its model's space, a limb of the scene's entity of
	// that id reaches for, or none by off. Throws as SetLook does; a limb its control file does not
	// name reaches nothing.
	void SetReach(std::span<const std::string> arguments);

	// The console's grade: the scene's colour grade set, replaced or taken away.
	void SetGrade(std::span<const std::string> arguments);

	// The console's language: the screens read again in the language given, kept in the settings, or
	// with none, the language they are in and those there are tables for.
	void SetLanguage(Console::Console &console, std::span<const std::string> arguments);

	void DrawUI();

	// The presentation phase: the game's screens made again (Game::UpdateUi), and the game UI laid
	// out and drawn into its overlay.
	void UpdateGameUi(const entt::registry &registry, double deltaTime);

	// The words of what plays this frame, and the document that shows them told where they changed.
	void ShowSubtitles(const entt::registry &registry, double deltaTime);

	// Whether hot reload is on and the poll interval has passed since the last poll of that kind,
	// which it then moves to now.
	bool ReloadDue(std::chrono::steady_clock::time_point &lastPoll) const;

	// The window's events since the last frame, to the game UI, unless the dev tools have the mouse or
	// the keyboard.
	void FeedGameUi();

	// What is held as the keyboard passed to a mod's window or back is let go for both, once for each
	// pass (Ui::UiSystem::KeyboardPasses).
	void NoteKeyboardPass();

	void ModScreensCommand(Console::Console &console, std::span<const std::string> arguments);

	// What the player's list now says done at once, for the mods that come and go as the game runs:
	// their scripts, windows, panels, keys, texts and looks. Not from inside an event of the UI's.
	void ApplyMods();

	std::vector<ModStatus> ModStatuses();

	ModWays WaysOfMods();

	bool ModsShown() const;

	// A gamepad's presses to the mod's window that has the keyboard, and the two actions over any: the
	// keyboard taken and given back, and the window closed.
	void PollModWindows();

	// The keys and the gamepad to the panel that is arranged.
	void PollArranging(double deltaTime);

	// The saved-games screen, its list read again from the user mount as it is shown.
	void ShowSaves(bool shown);

	void DrawRendererPanel();

	void DrawScenePanel();

	// The cues sent that nothing answers, and those listened for and never sent (docs/cues.md).
	void DrawCuesPanel();

	// What each control file has its entity doing, and why (Scene::DescribeControl).
	void DrawAnimationPanel();

	// The frame's end: what took it is said if it took too long, and kept if it is among a benchmark's
	// slowest.
	void FinishFrame(const Profile::Frame &frame);

	void AdvanceBenchmark();

	// A timed frame of the benchmark's into m_benchmarkCpu, by what each phase took with its waits.
	void AddToBenchmark(
	    const Profile::Frame &frame, std::span<const double, Ecs::kTickPhases.size()> phaseSeconds);

	void ReportBenchmark() const;

	// Pushes and pops the input contexts to match the game's (SetGameContext), whether the panels are
	// arranged or a mod's window has the keyboard, and whether the console is open: the console's over
	// theirs, over the game's, over the shell's.
	void SyncContexts();

	void PlaySequence(std::string_view name, double from) override;

	// The sequence playing, cut short: the camera is its rigs' at once.
	void StopSequence();

	// What the playing sequence shows over the frame: its fade and its bars.
	void ShowSequence(entt::registry &registry);
	void ShowShotsHair(bool cinematic);

	// The exposure value over the scene's: the console's while it holds one, or else the shot's.
	void ShowExposure();

	// The frame's one fade: a full one while the scene is held for its models (HoldForModels), or else
	// the stronger of the game's and the sequence's, so neither has to set its own again.
	void ApplyFade();

	// Begins the loaded scene's hold (HoldForModels), once there is a renderer to ask.
	void BeginPrefetch();

	// Asks for the loaded scene's models and keeps it behind a full fade until they are in, or
	// kPrefetchSeconds have passed (of the run's frames, with --frame-step).
	void HoldForModels();

	// Picking (docs/physics.md): a left click casts a ray from the camera through the cursor against
	// the snapshots as they were drawn, where the game says (Game::PickIn), answered at once, paused or
	// not. Picks through the point, in window pixels, and says whether it did: not where the game has
	// no pick space.
	bool Pick(const glm::dvec2 &point);

	// What a ray through the window's point meets, against the snapshots as the last frame drew them,
	// in the frame the game picks in: nothing where it picks in none, or meets nothing.
	std::optional<Physics::CastHit> CastThrough(const glm::dvec2 &point) const;

	// What is at a point of the window, or of a screenshot of it brought down to a width that is not 0,
	// in words: the console's at. Throws std::invalid_argument for one outside.
	std::string WhatIsAt(glm::dvec2 point, std::uint32_t pictureWidth);

	// What the cursor is over, each frame, for its outline.
	void Hover();

	// What was picked forgotten, and the pick waiting for its answer too.
	void ClearPick();

	// The sync phase: the steps' events, to the scripts and the sounds.
	void TakeEvents();

	// The stepper, the pick and the scripts' snapshot made over the world shown.
	void FollowWorld();

	// The steps under way beside the frame waited for (Game::StepsBesideFrame): before anything
	// reaches the world. Nothing when none are; what a step threw, again each time once one has.
	void FinishStep();

	// The same, then what the steps made shown, their snapshots published and their events taken: in
	// the simulation phase, so a frame shows one pair of snapshots throughout, and before what
	// replaces the world or the scene or ends the run.
	void PublishStep();

	void DrawPicked();

	// The overlays the shell has of its own, into m_views.
	void AddOverlays();

	void AddOverlay(ViewOverlay overlay) override;

	void SetCostMarks(const Render::CostMarks &marks) override;

	// What is at the pointer as the view of cost that is on has it, in words; empty for nothing.
	std::string DescribeCost() const;

	// What the game calls what a drawn entity is of, or else its id in its scene file.
	std::optional<std::string> NameDrawn(entt::entity entity) const;

	// The panel's list of what costs most, measured now; and the console's "costs".
	void MeasureCosts();

	void ListCosts(Console::Console &console, std::span<const std::string> arguments);

	// An overlay on or off, as a command that is for it alone asks, or the other way for no argument.
	void SwitchOverlay(std::string_view name, std::span<const std::string> arguments);

	// Why this run cannot have a painted view (ViewList::Missing).
	std::string WhyNoView(const Render::DebugViewInfo &view) const;

	// What the settings keep of the views, read, and written where it changed.
	void ReadViews();
	void KeepViews();

	// Each mesh's axes, and each light's reach.
	void DrawLights();

	// The bodies of the frame the game picks in, as Jolt draws their shapes, where the snapshots draw
	// them (SnapshotPicker::DrawBodies), to so many metres from the camera.
	void DrawBodies(float distance);

	// The navigation meshes read, once. Throws what Ai::LoadNavigation does.
	void LoadNavigation();

	// The meshes walkers go by in the frame the game picks in (Ai::NavigationMesh), round what stands
	// on them, with the ways the walkers know of; every mesh there is, in the frame's own axes, while
	// none walks.
	void DrawNavigation();

	// An entity as the log names it: the game's name for it (Game::Describe), or its number.
	std::string Describe(entt::entity simEntity) const;

	// The session's scripts, once the steps under way are waited for.
	Script::ScriptHost &Scripts();

	void RequestClose();

	// Saves (docs/persistence.md): the world, the scripts' store and the game's
	// sections and details (Game::WriteSave), as a Sim::SaveGame on the user mount under
	// saves/<name>.save. Each throws std::runtime_error saying why it did not: a save that cannot be
	// written, or one that does not load (one the game refuses, of a version this build cannot read,
	// of a world that does not fit), which leaves the world as it was. A game's restore that fails
	// once the world is the save's (Game::Loaded) fails every later reach for the world too, as a
	// failed step does. The console's save and load throw, so a --run line that fails fails the run.
	void Save(std::string_view name);

	void Load(std::string_view name);

	// Save and Load for the keys and the saves screen, which the player can try again: whether it
	// did, and why not logged.
	bool SaveTo(std::string_view name);

	bool LoadFrom(std::string_view name);

	// Release every subsystem the shell made, in the reverse order of Init, from the last fence of
	// the frame loop to GLFW. Idempotent, and noexcept: it runs from the destructor, which is how
	// a run that throws out of a frame gets its teardown.
	void Shutdown() noexcept;

	// The headless sequence's side effects, bound to this shell's window and scene.
	SmokeActions MakeSmokeActions();

	// The shell as the game reads it (Shell).
	Sim::SimWorld &World() override;

	void Show(Sim::SimWorld *world, ShownSteps steps) override;

	void Resync() override;

	Scene::Scene &Scene() override;

	const Sim::Snapshot &Snapshot() const override;

	const Sim::Snapshot &Previous() const override;

	double Alpha() const override;

	entt::entity ActiveCamera() const override;

	void SetFade(const glm::vec3 &colour, float amount) override;
	void SetCinematicHair(bool enabled) override;

	bool SceneReady() const override;

	Vfs::FileSystem &Assets() override;

	Resource::ResourceManager &Resources() override;

	Input::InputSystem &Input() override;

	Video::Films *Films() override;

	const Ui::Subtitles *Subtitles() const override;

	Audio::AudioSystem *Audio() override;

	Audio::Rooms *Rooms() override;

	void GiveModsMidi(Input::MidiExchange *pExchange) override;

	Cues::CueQueue &Cues() override;

	void SetGameContext(std::string_view context) override;

	void HoldMouse(bool held) override;

	void GiveModsPlace(std::string_view name, Scene::ScreenHandle screen) override;

	void AllowPanel(Ui::DocumentHandle document) override;

	bool ArrangePanels(bool arranging) override;

	void ShowMods(bool shown) override;

	void SetServerMods(const Host::WorldContent *pServer) override;

	Sim::Controller Player() const override;

	void SetPalette(std::string_view name) override;

	std::string_view Palette() const override;

	std::vector<DisplaySetting> DisplaySettings() const override;

	void SetDisplaySetting(std::string_view key, std::string_view value) override;

	Core::Config &UserSettings() override;

	// The joysticks the bindings name are named first.
	void SaveSettings() override;

	AppArguments m_arguments;
	std::string m_windowTitle;

	// The game composed into the shell, or the shell's own Game, which does nothing; and its world,
	// held until the session starts it.
	Game m_noGame;
	Game *m_pGame;
	std::unique_ptr<Host::Game> m_pWorldGame;
	State m_state{State::Uninitialised};

	// The user's directories: the XDG ones of Game::UserDirectoryName, or the ones under
	// AppArguments::userDirectory. The headless run with none named makes a directory of its own
	// (m_scratchUser) and removes it in Shutdown.
	Platform::Paths m_userPaths;
	std::filesystem::path m_scratchUser;

	// None where the state directory cannot be written.
	std::optional<Platform::RunLog> m_runLog;

	// The settings file in the configuration directory, read in InitUser, and the joysticks' names
	// in it, which the input feed reads its devices through.
	std::optional<Settings> m_settings;

	// The display's among them, over the renderer, and its limit on the frames.
	std::optional<DisplayControl> m_display;
	FramePacer m_pacer;

	// The asset tree: the asset directory as the base mount, and the user's data directory over it,
	// writable, which saves go to. The scene's files and the renderer's
	// programs are found through it, so a mount added above the base can replace one.
	Vfs::FileSystem m_assets;

	// The mods mounted, in order, with their versions: what a save records it was made with.
	std::vector<Sim::ModVersion> m_mods;

	// Every mod there is, and the player's list of them.
	Mods m_modList;

	// The game's parts that the player allows a mod or not (Game::Areas).
	std::vector<Area> m_areas;

	// Given each fault of the content as --check starts the world; none for any other run.
	std::function<void(const std::string &fault)> m_told;

	// The resources read from it on the I/O worker - the scene's rigs, the renderer's models,
	// materials and textures - which hot-reload in a development build. Updated once a frame,
	// before the render. The worker outlives the manager, and the manager the scene and the
	// renderer, which hold its handles.
	std::unique_ptr<Jobs::IoWorker> m_pIoWorker;

	// The threads the frame's per-item work is shared out to: the scene's transforms and the
	// renderer's draws.
	std::unique_ptr<Jobs::WorkerPool> m_pWorkers;
	std::unique_ptr<Resource::ResourceManager> m_pResources;

	// Where a run at the desktop keeps the dev tools' windows' places, a name ImGui holds on to until
	// the renderer goes.
	std::string m_devToolsLayout;

	// The subsystems, in the order Init builds them. The renderer is the interface alone: the
	// window, the device and everything on it are behind it.
	std::unique_ptr<Scene::Scene> m_pScene;
	std::unique_ptr<Render::IRenderer> m_pRenderer;

	// Built when the frame loop starts, so its frame count and its watchdog begin with the loop.
	// Null in every interactive run, which is the shell's normal shape: an interactive run has no
	// sequence to satisfy.
	std::unique_ptr<SmokeSequence> m_smokeSequence;

	// Whether this frame of a smoke run counts neither for its stages nor for the --run lines given a
	// frame: something is loading, or no frame has yet asked for what the scene just loaded draws.
	bool m_smokeWaits{false};
	bool m_smokeSceneNew{true};

	// The scene's update: made with the resource manager, which it reads the rigs from.
	std::optional<Scene::SceneUpdateSystem> m_sceneUpdateSystem;

	// What the clothes were last seen from, for whether the picture cut.
	std::optional<Render::CameraView> m_clothesSeen;
	std::optional<Render::CameraStep> m_clothesStep;

	// What happens, for whatever answers: the scene's tags are sent to it too, so it outlives the
	// scene.
	Cues::CueQueue m_cues;

	// The cues listened for on the emitters' part: a listener stays as long as the queue.
	std::set<std::string> m_burstCues;

	// The presentation time up to which the lights' arcs have been sent.
	double m_lightsHeardTo{0.0};

	// The events the scene's update and its sequences crossed this frame, to send as cues.
	std::vector<Scene::ClipEventFired> m_clipEvents;
	std::vector<Scene::SequenceEventFired> m_sequenceEvents;

	// The cinematics' player, after the camera rigs; made with the resource manager it reads them
	// from.
	std::optional<Scene::SequenceSystem> m_sequences;

	// A scene loaded and its model files not all settled yet (SceneReady), and since when.
	bool m_prefetching{false};
	std::chrono::steady_clock::time_point m_prefetchStart{};
	// The holds asked for since the hold began, a frame's each but the first, the load's.
	std::uint64_t m_prefetchFrames{0};

	// The fades asked for, which ApplyFade shows one of.
	struct Fade
	{
		glm::vec3 colour{0.0f};
		float amount{0.0f};
	};
	Fade m_gameFade;
	Fade m_sequenceFade;

	// The frame delta for animation. Ticked once when the loop starts, so the first frame does not
	// include the time start-up took.
	Time::RealClock m_frameClock;

	// When the frame started, read once and handed to everything the frame times.
	Time::RealClock::Clock::time_point m_frameStart{};

	// When the frame loop started: the presentation time the materials' time-driven parameters
	// read is the frame's start less this, in seconds, as a double.
	Time::RealClock::Clock::time_point m_loopStart{};

	// The clocks' seconds since the loop started, when each frame moves them a fixed step
	// (AppArguments::frameStep).
	double m_fixedTime{0.0};

	// Frames ticked, held ones included, but for those a smoke run waits through (m_smokeWaits):
	// against m_fixedTime, how many a load held. In a recording, its whole frame (RecordTick::frame).
	std::uint64_t m_frameIndex{0};

	// The seconds the frames before this one moved the run on, which times the --run lines given
	// a time. Not a world's clock, which another world's time may replace.
	double m_runSeconds{0.0};

	// The recording the run is for, which sets its clocks (AppArguments::record); none for no such run.
	std::optional<Recorder> m_recorder;
	std::uint64_t m_runSteps{0};

	// Frames in a row begun with nothing loading, and whether the screenshot the run was asked for
	// has been taken.
	std::uint32_t m_quietFrames{0};
	bool m_screenshotTaken{false};

	// The --run lines given a frame or a run time that have not run yet, in the order given.
	std::vector<RunCommand> m_pendingCommands;

	// Whether this frame's render recreated the swapchain, for the headless sequence.
	bool m_frameResized{false};

	// The benchmark's frames so far, warm-up included, and when the timed ones began.
	std::uint32_t m_benchmarkFrame{0};
	Time::RealClock::Clock::time_point m_benchmarkStart{};
	double m_benchmarkSeconds{0.0};

	// Its timed frames' sums, in seconds: what the CPU did in each phase and its waits for the device
	// apart, the last with all that is in no phase, and of it the recording; and how old the input was
	// as each frame was sent.
	struct BenchmarkCpu
	{
		std::array<double, Ecs::kTickPhases.size()> phases{};
		double waited{0.0};
		double recorded{0.0};
		double inputAge{0.0};
		double oldestInput{0.0};
	};
	BenchmarkCpu m_benchmarkCpu;

	// When the window was last asked for the player's input.
	std::chrono::steady_clock::time_point m_inputRead;

	// Its slowest frames, each frame's seconds and what took them, the slowest first.
	std::vector<std::pair<double, std::string>> m_slowestFrames;

	// Past this a frame says what took it (the console's slow_frame): three refreshes of a 60 Hz
	// monitor, which is seen as a hitch, where a device that draws 30 frames a second all the time says
	// nothing.
	double m_slowFrameMilliseconds{50.0};

	// The frame's phases: input, the simulation's steps, the sync of its snapshots into the
	// scene, animation and UI, then render (docs/architecture.md, "Frame and tick structure").
	// Each system runs on the scene's registry, which is the presentation world.
	Ecs::Scheduler m_frame;

	// The authoritative world, run as if it were a local server: the game's Host::Game started through
	// a session over the asset tree's read-only mounts, as its server starts it, so the world is the
	// server's to the byte. The scene shows it through Scene::SimProxyComponents, from the stepper's
	// snapshots, and never holds a reference into it. Sixty steps a second, and the seed is fixed
	// until a game or a save chooses one. Made in InitResources; what follows holds into it.
	static constexpr double kSimStep = 1.0 / 60.0;
	static constexpr std::uint64_t kSimSeed = 0;
	std::optional<Reflect::RegistrationClosed> m_registrationClosed;
	std::unique_ptr<Host::Session> m_pSession;

	// What the session's scripts keep for the player.
	std::optional<ModSettings> m_modSettings;
	std::optional<ModFiles> m_modFiles;
	std::optional<ModMidi> m_modMidi;

	// The keys and the console commands of the mods' own.
	std::optional<ModActions> m_modActions;
	std::optional<Sim::Stepper> m_simStepper;

	// A world the game shows in place of the session's (Shell::Show), or null, and how it steps.
	Sim::SimWorld *m_pShown{nullptr};
	ShownSteps m_shownSteps;

	// The thread the world steps on beside the frame, where the game asks for it and no script is
	// loaded, and whether steps started there are not yet taken in. Before the stepper and the session
	// are released, Shutdown waits for it.
	std::optional<StepThread> m_stepThread;
	bool m_stepping{false};
	bool m_publishPending{false};

	// The real seconds the frames have asked no time of the world for: a game that is paused.
	double m_stoodSeconds{0.0};
	std::exception_ptr m_stepError;

	// The event sounds' definitions (Audio::EventSound), presentation's alone, read through the
	// asset tree in InitAudio.
	std::optional<Sim::DefinitionRegistry> m_soundDefinitions;

	// Whether and how often the scripts' modules, the game UI's files, the renderer's programs and the
	// scene's groups are looked at for a change: the resources' rule.
	bool m_hotReload{false};
	std::chrono::milliseconds m_hotReloadPoll{0};
	std::chrono::steady_clock::time_point m_lastScriptPoll;
	std::chrono::steady_clock::time_point m_lastUiPoll;
	std::chrono::steady_clock::time_point m_lastProgramPoll;
	std::chrono::steady_clock::time_point m_lastGroupPoll;

	// The simulation time presentation showed last frame, which the camera a pick is drawn from
	// showed, and which the pick is cast at.
	double m_shownTime{0.0};

	// A click this frame, picked in the commands phase; where the cursor is over the scene, not a
	// window over it, for the hover; what it is over, and the proxy outlined for it.
	std::optional<glm::dvec2> m_clicked;
	std::optional<glm::dvec2> m_hoverCursor;
	entt::entity m_hovered{entt::null};
	entt::entity m_hoverOutlined{entt::null};

	// Picks against the snapshots, with the physics world's shapes (docs/physics.md, "Picking"): null
	// for a world with no physics, which nothing picks in.
	std::unique_ptr<Physics::SnapshotPicker> m_pPicker;

	// What the last answer hit, where, and its normal.
	struct PickedMark
	{
		entt::entity entity{entt::null};
		double distance{0.0};
		glm::dvec3 point{0.0};
		glm::vec3 normal{0.0f};
	};
	std::optional<PickedMark> m_picked;

	// The outline on what was picked, placed on its proxy each frame (MarkScene), and the proxy the
	// shell placed it on, to take it off again.
	entt::entity m_outlined{entt::null};

	// What costs most, the console's last list of it, and the outlines on the line that is lit,
	// likewise.
	CostsPanelState m_costs;
	Render::SceneCosts m_listedCosts;
	std::vector<entt::entity> m_lit;

	void MarkScene(entt::registry &registry);

	// What the scene shows a simulation's entity by, null for nothing.
	static entt::entity ProxyOf(const entt::registry &registry, entt::entity simEntity);

	// The shell's own actions, in a "shell" context at the bottom of the stack: F1 toggles the
	// dev tools, ` the console, and Escape closes the console, then the dev tools, then the
	// window. Defined in the constructor, so they exist before Init and need no window. While the
	// console is open its opaque context is on top, binding the same three, so nothing below sees
	// the keys typed into it.
	Input::InputSystem m_input;
	Input::ShellActions m_actions;
	GlfwInput m_glfwInput;

	// Whether the game asks for the mouse (HoldMouse).
	bool m_mouseAsked{false};

	// The shakes under way, and the motors they turn; none before InitRumble, and none after Shutdown.
	std::optional<Rumble> m_rumble;
	std::optional<PadMotors> m_padMotors;

	// The keys down the game UI is not given (GivenToUi).
	UiKeys m_uiKeys;
	std::uint64_t m_keyboardPasses{0};
	SceneMouse m_sceneMouse;
	bool m_consoleContext{false};

	// "arranging", "windows" or neither, as pushed.
	std::string_view m_overContext;

	// The game's context, and the one pushed.
	std::string m_gameContext;
	std::string m_pushedGameContext;

	// The dev tools' theme, declared before the console that binds it as `dev.*` variables and holds
	// references to it: members go in reverse order, so the console is destroyed first and its
	// references never outlast what they refer to.
	DevTools::ThemeSettings m_theme;

	// The console captures the log from construction, so start-up's messages are in it.
	Console::Console m_console;

#ifndef NDEBUG
	// Only where the run was asked to listen.
	std::unique_ptr<ConsoleSocket> m_pConsoleSocket;
#endif
	DevTools::DevToolsState m_devTools;

	// The dev tools window. On by default in the headless run, with the demo and the console,
	// because a run that renders ImGui windows exercises the UI path in the render test.
	bool m_showUI{false};

	// The frame's debug lines: cleared as the frame starts, added to by any system, drawn by the
	// renderer.
	Render::DebugDraw m_debugDraw;

	// What the dev tools show of the scene. F2 turns the axes and the lights on and off, which the
	// headless run has on, so both line pipelines are in what the render test walks.
	ViewList m_views{[this](const Render::DebugViewInfo &view) { return WhyNoView(view); }};
	ViewsPanelState m_viewsPanel;

	// Read as they are first shown.
	std::optional<Ai::NavigationMeshes> m_navigation;

	// The renderer's cluster check over the run, which the headless run turns on and judges once the
	// renderer is gone: copied out of it as the frame loop ends.
	Render::ClusterCheckTotals m_clusterChecks;

	// The meshlet check's, likewise.
	Render::MeshletCheckTotals m_meshletChecks;

	// The ray check's, likewise.
	Render::RayCheckTotals m_rayChecks;

	// What the game publishes for mods, which the UI's documents read.
	Ui::Published m_published;

	// The game UI: RmlUi, drawing into the overlay the renderer draws over the scene. Made after the
	// window, so its size is the frame's, and released before the renderer.
	std::unique_ptr<Ui::UiSystem> m_pUi;

	// The HUD's panels on it, which the mods' screens add theirs to.
	std::unique_ptr<HudPanels> m_pPanels;

	// The mods' screens on it, which join it to the session's scripts; before both on the way down.
	std::unique_ptr<ModScreens> m_pModScreens;

	// The screen the player has all the mods on.
	std::unique_ptr<ModsScreen> m_pModsScreen;

	// The game's sound, which the events of the player's own vehicle play through. Released before the
	// UI; it holds nothing of the renderer's.
	std::unique_ptr<Audio::AudioSystem> m_pAudio;
	std::optional<Audio::EventSounds> m_eventSounds;
	Audio::SoundSources m_soundSources;
	std::optional<Audio::DrivenSounds> m_drivenSounds;
	std::optional<Audio::Rooms> m_rooms;
	Audio::Echoes m_echoes;

	// The simulation entity the listener is in or follows (Scene::CameraCarriedBy), or null.
	entt::entity m_listenerBody{entt::null};

	// Whether the run has no device and mixes each frame's time itself, and what it mixed.
	bool m_mixesFrames{false};
	std::vector<float> m_mixed;

	// The films on the scene's screens, their sound through the audio: made after it, released before.
	std::unique_ptr<Video::Films> m_pFilms;

	// The warnings and errors the audio logged over the run, and the sounds that would not play,
	// which the headless run holds at none.
	std::size_t m_audioProblems{0};
	Ui::DataModel *m_pSavesModel{nullptr};

	// Over the UI's string tables, so released before it; and what its model shows of them, and whether
	// the content has a document that does.
	std::unique_ptr<Ui::Subtitles> m_pSubtitles;
	Ui::DataModel *m_pSubtitlesModel{nullptr};
	SubtitlesScreen m_subtitlesScreen;
	bool m_hasSubtitlesDocument{false};
	Ui::DocumentHandle m_savesDocument;
	bool m_showSaves{false};

	// The documents the console's document command has loaded, by path, kept open for the run.
	std::map<std::string, Ui::DocumentHandle, std::less<>> m_consoleDocuments;

	// The screens its display command has made, by the entity's id and the place, until the next there
	// or the scene goes.
	std::map<std::pair<std::string, std::string>, Scene::ScreenHandle> m_consoleScreens;

	// The film command's films, by the same entity and place.
	std::map<std::pair<std::string, std::string>, Video::FilmHandle> m_consoleFilms;
	SavesScreen m_savesScreen;

	// The warnings and errors RmlUi logged over the run, which the headless run holds at none.
	std::size_t m_uiProblems{0};

	// The screenshots asked for that were not written, the run's own among them (FinishRun).
	std::size_t m_screenshotsFailed{0};

	// The frame's size the UI was last given, in pixels.
	glm::ivec2 m_uiSize{0};

	// The renderer's timings and counts as the frame loop left them, for the benchmark's report.
	std::vector<Render::PassTiming> m_passTimings;
	bool m_benchmarkAmbientOcclusion{false};
	Render::FrameStats m_frameStats;

	// What hair was before the shot that has it at its best, while one has.
	std::optional<bool> m_hairBeforeShot;

	// The exposure value the console holds, while it does.
	std::optional<float> m_heldExposure;
	std::uint64_t m_measuredFrames{0};

	// What the benchmark ran on: the device, and the frame's size in pixels.
	std::string m_deviceName;
	std::uint32_t m_frameWidth{0};
	std::uint32_t m_frameHeight{0};
};
} // namespace Jettison::App
