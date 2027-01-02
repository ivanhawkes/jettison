#pragma once

#include <entt/entt.hpp>
#include <glm/vec3.hpp>

#include <cstdint>
#include <functional>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#include <jettison/app/Areas.h>
#include <jettison/app/DisplaySettings.h>
#include <jettison/app/ViewOverlay.h>
#include <jettison/core/Handle.h>
#include <jettison/scene/Components.h>
#include <jettison/sim/Controller.h>

namespace Jettison::Audio
{
class AudioSystem;
class Rooms;
} // namespace Jettison::Audio
namespace Jettison::Console
{
class Console;
}
namespace Jettison::Core
{
class Config;
}
namespace Jettison::Cues
{
class CueQueue;
struct Cue;
} // namespace Jettison::Cues
namespace Jettison::Ecs
{
class Scheduler;
}
namespace Jettison::Host
{
struct WorldContent;
}
namespace Jettison::Input
{
class InputSystem;
class MidiExchange;
enum class PlayerDevice : std::uint8_t;
} // namespace Jettison::Input
namespace Jettison::Resource
{
class ResourceManager;
}
namespace Jettison::Scene
{
class Scene;
}
namespace Jettison::Sim
{
class DefinitionRegistry;
class SimWorld;
struct SaveGame;
struct SimEvent;
struct Snapshot;
} // namespace Jettison::Sim
namespace Jettison::Ui
{
class Published;
class Subtitles;
class UiSystem;
struct DocumentTag;
using DocumentHandle = Core::Handle<DocumentTag>;
} // namespace Jettison::Ui
namespace Jettison::Vfs
{
class FileSystem;
}
namespace Jettison::Video
{
class Films;
}

namespace Jettison::App
{
struct SmokeActions;

// The longest the shell holds a scene just loaded behind its fade for its models (Shell::SceneReady),
// in seconds; past it, the scene is shown as it stands and the wait logged. A run with --frame-step
// counts it in its own frames, so a slow machine shows the same frame as a fast one.
inline constexpr double kPrefetchSeconds = 5.0;

// The player the shell's controls are for, in the first slot, which Shell::Player returns: whom a
// game's initial state (Host::Game::CreateInitialState) seats where the player plays.
inline constexpr Sim::Controller kLocalPlayer{Sim::ControllerKind::Player, 0};

// A scene entity the shell's orbit camera frames, out to three of its radii in metres and no nearer
// than 50 m: C moves the camera from one to the next, in entity order, and the console's orbit names
// one. A game marks them; not written to the scene file.
struct OrbitTarget
{
	std::string name;
	double radius{0.0};
};

// Where a pick is cast (docs/physics.md): the frame of the world's physics it is cast
// in, the entity it passes through, which the camera is inside, whether what it picks is a target,
// outlined as one (Scene::OutlineStyle::Targeted), rather than a selection, and whether static bodies
// (the ground, buildings) are picked and hovered too, or only what moves.
struct PickSpace
{
	std::uint64_t frame{0};
	entt::entity ignore{entt::null};
	bool targeting{false};
	bool statics{true};
};

// How a world the game shows in place of its session's (Shell::Show) is stepped: at the game's pace
// and through its step rather than the wall clock and SimWorld::Step, as a networked client's
// prediction steps at its server's measured rate (its --speed and catching up followed) and only
// through its Sim::Predictor.
struct ShownSteps
{
	// The simulation seconds a frame's real seconds make, not negative, which the shell's
	// accumulator turns into the frame's steps and Alpha as it does its own (Sim::Stepper): once a
	// frame, in the simulation phase, on the frame's thread, after the last frame's steps are taken
	// in. The world is shown Alpha of a step past its clock's step, so (target - step - Alpha) fixed
	// steps of seconds run the steps to a target the game counts, a fraction of a step past them shown.
	std::function<double(double realSeconds)> seconds;

	// One step of the world shown, such as Sim::Predictor::Step; on the thread beside the frame where
	// the game asks for it (Game::StepsBesideFrame), so the game reaches the world only through
	// Shell::World, which waits for it.
	std::function<void()> step;
};

// What the shell shows and follows, as a game composed into it (Game) reads it. The shell outlives
// what a hook registers with it (frame systems, console commands, smoke actions), which may keep a
// reference to it; what it returns is not kept past the call.
class Shell
{
  public:
	// The world the shell steps and shows: the one the game's Host::Game composed, which the shell
	// starts through a Host::Session in its resources stage (not there before it), or one the game
	// shows in its place.
	virtual Sim::SimWorld &World() = 0;

	// A world the shell shows and picks in from now on in place of its session's, stepped as steps
	// says (both given), or the session's again for null, which steps on as the shell paces it: one of
	// the same content, whose entities the scene's proxies name, such as a networked client's
	// prediction of its server's. The steps under way beside the frame are taken in first, and the
	// snapshots are taken from the world given. The session's scripts act on the session's world, so
	// they are not given its events. The shell holds the world and steps until it is shown another or
	// none, or the shell is shut down, so the game destroys them no sooner.
	virtual void Show(Sim::SimWorld *world, ShownSteps steps) = 0;

	// The snapshots taken again from the world, after a game changed it outside a step.
	virtual void Resync() = 0;

	// The scene shown, which is presentation's world: there once the shell has started
	// (Game::SceneLoaded), and replaced as it reloads or the game loads another.
	virtual Scene::Scene &Scene() = 0;

	// The newest snapshot and the one before it, which presentation shows the world between, Alpha of
	// the way from the earlier to the newer.
	virtual const Sim::Snapshot &Snapshot() const = 0;

	virtual const Sim::Snapshot &Previous() const = 0;

	virtual double Alpha() const = 0;

	// The scene's entity whose camera is active (Scene::CameraComponent::active), or null.
	virtual entt::entity ActiveCamera() const = 0;

	// The screen faded towards a colour, by 0 (none) to 1 (all of it), until it is set again: under
	// the hold of a scene's first loads (SceneReady) and a sequence's fade while that is the stronger,
	// and shown again after them.
	virtual void SetFade(const glm::vec3 &colour, float amount) = 0;

	// Hair at its best, or everyday (Render::IRenderer::SetCinematicHair), from the next frame: for a
	// close-up of the game's own, where a sequence's shot asks for itself
	// (Scene::SequenceShot::cinematicHair). The player's setting is where it starts. Nothing in a shell
	// with no renderer, as a test's.
	virtual void SetCinematicHair(bool /*enabled*/)
	{
	}

	// Lets the mods' scripts that ask for "midi" listen and send to the player's instruments, by this
	// exchange (docs/midi-mods.md), until it is given null. The game makes it, leaves out of it the
	// ports that are no mod's, and updates it and the output under it each frame; it outlives the shell
	// or is taken back. In OpenUi, so the scripts have it from their first frame. None is given by
	// itself, and the scripts then find no ports. Nothing in a shell with no scripts, as a test's.
	virtual void GiveModsMidi(Input::MidiExchange * /*pExchange*/)
	{
	}

	// Whether the scene loaded last has every model file it names loaded, or failed: until then the
	// shell holds it behind a full fade, for kPrefetchSeconds at most, so its first frame shown draws
	// complete. A game can wait on it too, holding an effect over a change of scene.
	virtual bool SceneReady() const = 0;

	// The asset tree, its mounts and the user's writable one, and the resources read through it.
	virtual Vfs::FileSystem &Assets() = 0;

	virtual Resource::ResourceManager &Resources() = 0;

	virtual Input::InputSystem &Input() = 0;

	// The films on the scene's screens (docs/video.md), played on a screen the game made through the
	// UI; null in a shell with none, as a test's.
	virtual Video::Films *Films()
	{
		return nullptr;
	}

	// The game's sound (docs/audio.md), for what a game sets of it itself: a bus it muffles, how much
	// Doppler shifts, or the set of sound ranks a part of the play has over the level's. The volumes of
	// the buses are the player's settings. Null in a shell with none, as a test's, and before the shell
	// has started.
	virtual Audio::AudioSystem *Audio()
	{
		return nullptr;
	}

	// The rooms heard, by their definitions (docs/audio.md, "Rooms"), for a tool that tunes them as
	// they are heard. Null where Audio is.
	virtual Audio::Rooms *Rooms()
	{
		return nullptr;
	}

	// What is said and heard in words (docs/ui.md, "Subtitles"), brought up to this frame before
	// Game::UpdateUi, for a game that draws them itself: on a cabin's screen, say, or by the way a line
	// is said from. A content's ui/subtitles.rml shows them with no code. Null in a shell with no UI,
	// as a test's.
	virtual const Ui::Subtitles *Subtitles() const
	{
		return nullptr;
	}

	// What happens, for presentation to answer (docs/cues.md): the shell sends the events the player
	// hears, the clips' and the sequences' and the scene's tags', and delivers them all in the
	// presentation phase (the system cues.deliver); the game sends its own, and listens
	// (Game::Register) for any.
	virtual Cues::CueQueue &Cues() = 0;

	// An input context of the game's, which the shell keeps over its own and under the console's; an
	// empty name for none.
	virtual void SetGameContext(std::string_view context) = 0;

	// Whether the mouse is the game's alone, to look about by, until it lets go: hidden, held in the
	// window, and over no document. The console, the dev tools and the saves have it back while one is
	// open. Nothing in a shell with no window, as a test's.
	virtual void HoldMouse(bool /*held*/)
	{
	}

	// A screen the game made (Ui::UiSystem::CreateScreen) that mods may show a document of theirs on,
	// by the name a script opens it in (docs/scripts.md, "A screen of the mod's own"): a cabin's
	// console, say. One mod has it at a time, and nothing of the game's is on it. Null takes it back,
	// before the screen is destroyed or for good. Once Game::OpenUi is called; nothing in a shell with
	// no UI, as a test's.
	virtual void GiveModsPlace(std::string_view /*name*/, Scene::ScreenHandle /*screen*/)
	{
	}

	// A document of the game's own, on the frame, that the player may move, size and hide among the
	// mods' panels (docs/ui.md, "Panels on the HUD"): its body is as large as what it shows, and the
	// game goes on showing and hiding it as it did. From Game::OpenUi on. Nothing in a shell with no
	// UI.
	virtual void AllowPanel(Ui::DocumentHandle /*document*/)
	{
	}

	// Begins arranging the panels or ends it, for a game's menu: the shell's action arrange does the
	// same. False where there is no panel to arrange.
	virtual bool ArrangePanels(bool /*arranging*/)
	{
		return false;
	}

	// The screen of the player's mods, for a game's menu: the shell's action toggle_mods does the same.
	// From Game::OpenUi on; nothing in a shell with no UI.
	virtual void ShowMods(bool /*shown*/)
	{
	}

	// The world content that the server the player is on sent in its welcome
	// (Host::DescribeWorldContent), by which that screen says which mods the server asks for; null once
	// the player has left it.
	virtual void SetServerMods(const Host::WorldContent * /*pServer*/)
	{
	}

	// An overlay of the game's own among the dev tools' (docs/rendering.md, "The debug views"), which
	// the Views panel, the debug key, the console and a run's --view have as they have the engine's.
	// From Game::Register on. Throws std::invalid_argument for a name that is none or is taken. Nothing
	// in a shell with no dev tools, as a test's.
	virtual void AddOverlay(ViewOverlay /*overlay*/)
	{
	}

	// What the dev tools' views of cost hold the game's things against (docs/rendering.md, "The views
	// of cost"). Nothing in a shell with no dev tools.
	virtual void SetCostMarks(const Render::CostMarks & /*marks*/)
	{
	}

	// The player the shell's controls are for.
	virtual Sim::Controller Player() const = 0;

	// A sequence in cinematics/<name>.sequence.yaml played on the active camera from a time in
	// seconds; the console's sequence does the same.
	virtual void PlaySequence(std::string_view name, double from) = 0;

	// The player's palette, one of the dev tools' four by name (latte, frappe, macchiato or mocha):
	// the game UI's stylesheets' @media (theme: ...) blocks and the dev tools are drawn in it from the
	// next frame, and the settings keep it (ui.palette) for the starts after. What a game's settings
	// screen offers (docs/ui.md, "The game UI's palette"). Settings that cannot keep it are logged,
	// and the run is in it all the same. Throws std::invalid_argument for a name of no palette, and
	// changes nothing.
	virtual void SetPalette(std::string_view name) = 0;

	virtual std::string_view Palette() const = 0;

	// The player's display settings as they stand (docs/app-shell.md, "Display settings"): each one's
	// value, those this run can have and why not the others, and whether a change takes a restart,
	// for a game's screen to list as they come. None in a shell with no renderer, as a test's.
	virtual std::vector<DisplaySetting> DisplaySettings() const
	{
		return {};
	}

	// Sets one, by its key and one of its choices' values or a number between its least and most, and
	// keeps it in the settings for the starts after; what does not take a restart is so from the next
	// frame. Settings that cannot keep it are logged, and the run is in it all the same. Throws
	// std::invalid_argument, saying why, for a key or a value that is none, or that this run cannot
	// have, and changes nothing. Setting several, ray tracing goes before what is drawn on it, and
	// shadows before reflections.
	virtual void SetDisplaySetting(std::string_view key, std::string_view /*value*/)
	{
		throw std::invalid_argument{"this shell has no display setting " + std::string{key}};
	}

	// The player's settings file (Game::UserDirectoryName), read once Game::Register and AddCommands
	// have returned: the bindings under input., the shell's own, and whatever a game keeps under a
	// name of its own. Throws std::logic_error before it is read.
	virtual Core::Config &UserSettings() = 0;

	// What UserSettings holds written to the file, with the bindings. Throws std::runtime_error naming
	// the file when it cannot be written.
	virtual void SaveSettings() = 0;

  protected:
	~Shell() = default;
};

// A game's presentation composed into the shell (RunRenderApplication): its input, commands, scenes,
// UI and saves' details, at the shell's points. Its world is not here: the game composes that once,
// as the Host::Game its server and tests start too, and the shell starts it through a Host::Session.
// The shell without one draws the world with nothing of a game's over it. Every hook does nothing by
// default.
class Game
{
  public:
	virtual ~Game() = default;

	// As the shell is made, before its world is: the game's input actions (Shell::Input), bound
	// before the settings' bindings are read.
	virtual void Register(Shell &shell);

	// The name of the player's directories for this game (Platform::ResolvePaths): its settings and
	// bindings, saves, mods, log and crash reports. One path component; jettison unless the game
	// names another, so the engine's own programs keep theirs apart from any game's.
	virtual std::string_view UserDirectoryName() const;

	// A save loaded into the world: what an older save of the game lacks, and what the game read of it
	// (ReadSave) applied. The world, the scripts' keys and the snapshots are the save's already; what
	// it changes in the world is published to the snapshots once it returns. A save the game refuses
	// is refused in ReadSave, before the world is replaced: an exception from here ends the run, as a
	// failed step does, since the world before it is gone.
	virtual void Loaded(Shell &shell);

	// The game's console commands, which run with the shell they are given.
	virtual void AddCommands(Console::Console &console, Shell &shell);

	// As the shell is made, once its own frame systems are registered: the game's, in the shell's
	// phases, ordered against the shell's by name (Ecs::SystemDescription::after and before). The
	// shell validates the order once this returns, so a system naming none there is, or closing a
	// cycle, throws from the shell's constructor.
	virtual void RegisterFrame(Ecs::Scheduler &frame, Shell &shell);

	// The definitions the game's presentation reads beside its world's, loaded into the registry: for
	// the game's own use too, and what --describe tells of them.
	virtual void LoadDefinitions(Sim::DefinitionRegistry &definitions) const;

	// The scene a run of no --scene loads, by virtual path: scene/main.yaml unless the
	// game names another. Without the file the scene is empty.
	virtual std::string_view DefaultScene() const;

	// Each scene the shell loads, once it is loaded, and before the shell replaces it: as it starts and
	// as it reloads.
	virtual void SceneLoaded(Shell &shell);

	virtual void SceneUnloading(Shell &shell);

	// Whether the world steps beside the frame rather than in it: each frame's steps run on a thread
	// of their own from the simulation phase on, while the frame draws the snapshots of the steps
	// before them, so the frame costs the longer of the two rather than their sum, and shows the
	// world a frame later. The world steps to the same states either way. Anything that reaches the
	// world through Shell::World meanwhile waits for the steps, so it is never read part-way; a game
	// that keeps a reference to the world's registry or a service across frames must not read it in
	// the frame's later phases. Refused, and logged, while any script is loaded, as a script reads
	// the input and runs on the thread it was made on. False, the default.
	virtual bool StepsBesideFrame() const;

	// A save the shell writes: the game's sections beside the shell's, and its details, which the
	// saves' list shows and a load reads first. A section of a name already taken throws, and nothing
	// is saved.
	virtual void WriteSave(Sim::SaveGame &save, Shell &shell);

	// A save the shell is about to load, before anything of the world is replaced: the game reads its
	// sections and checks its details, and throws, saying why, for a save not its own or one that does
	// not fit, which leaves the world as it was. What it read it applies once the world has loaded
	// (Loaded).
	virtual void ReadSave(const Sim::SaveGame &save, Shell &shell);

	// What any mod may show of the game on a panel of its own (docs/ui.md, "A HUD mod with no code"):
	// bind the values it is content for every player to have on the screen, each with a line for a
	// mod's author. Before OpenUi, and for --describe, which has no UI; the values are presentation's,
	// and last as long as the shell. None, the default.
	virtual void Publish(Ui::Published &values);

	// The parts of the game that the player says of, a mod at a time, whether it may look, act or
	// neither (docs/files-and-mods.md, "How far a mod may go"). Asked once, after Register. None, the
	// default: a mod has all that it asks for.
	virtual std::vector<Area> Areas() const;

	// Once the game UI is made: the game's data models and documents.
	virtual void OpenUi(Ui::UiSystem &ui, Shell &shell);

	// The input phase, the game's actions read; and Escape, which closes what the game has open
	// before the shell's panels, saying whether it closed anything.
	virtual void PollInput(const Input::InputSystem &input, Shell &shell);

	virtual bool Back(Shell &shell);

	// The presentation phase, before the game UI lays out.
	virtual void UpdateUi(Shell &shell);

	// Whether the player hears an event, which the shell then sends as a cue (Scene::SendEvent), for
	// its sound (audio/EventSounds.h) and whatever else answers it: one about what they follow, as the
	// game names it (EventEntity). None, the default.
	virtual bool Hears(const Sim::SimEvent &event) const;

	// Whether the player at this screen asked for what the event tells, by a key or a button they
	// pressed: a mod's window that opens as its script hears one has the keyboard at once, and one that
	// opens at any other event waits for them (docs/ui.md, "A mod's own screens"). No, the default.
	virtual bool AskedByPlayer(const Sim::SimEvent &event) const;

	// Whose gamepad shakes for a cue that a shake answers (docs/ui.md, "Rumble"): the device of the
	// player it happened to, or none for what is nobody's to feel. A player on the keyboard feels
	// nothing. The game's one player, by default, for every cue: a game of several, or one that sends
	// cues for what happens to others, says.
	virtual std::optional<Input::PlayerDevice> Feels(const Cues::Cue &cue) const;

	// An entity as the log names it, where the game names it; none leaves it to the shell, which
	// names it by its number.
	virtual std::optional<std::string> Describe(entt::entity entity) const;

	// Where the player's click picks, or none, the default, and the shell does not pick.
	virtual std::optional<PickSpace> PickIn(const Shell &shell) const;

	// The render test's stages (SmokeSequence) the game drives: the shell's actions, which it replaces
	// where it drives a stage itself. The shell's game UI stage has no screen to drive.
	virtual void DriveSmoke(SmokeActions &actions, Shell &shell);
};

// The entity an event names in a reflected field of that name, or null for an event with no such
// field or one that does not hold an entity.
entt::entity EventEntity(const Sim::SimEvent &event, std::string_view field);

} // namespace Jettison::App
