#pragma once

#include <entt/entt.hpp>

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#include <jettison/script/ScriptDefinition.h>
#include <jettison/sim/Controller.h>

namespace Jettison::Vfs
{
class FileSystem;
}

namespace Jettison::Sim
{
class DefinitionRegistry;
class SimWorld;
struct SimEvent;
struct Snapshot;
} // namespace Jettison::Sim

namespace Jettison::Script
{
class Files;
class Midi;
class Screens;

// The Wasm host for mod behaviour (docs/scripts.md): scripts as definitions, each a
// module read through the VFS from whichever mount has it, run by WAMR's interpreter under a fuel
// limit and a time limit, and given only what its definition grants. It calls a script from two
// places:
//   - events: each of the simulation's events, as presentation takes them once a frame, to each
//     script with a handler for its type. A handler acts through commands it is granted, into the
//     world's queue, applied at the next step and recorded as the player's are, so a replay needs
//     no script to run;
//   - inputs: a decision's consideration names an input a script answers, and WithScripts wraps the
//     game's inputs for an option so that the consideration is worked out by the script, from the
//     option's other inputs. That call is inside the simulation's step, so it is held to the
//     simulation's rules: every input call starts from the module as it was instantiated, and its
//     answer is a function of the option's inputs alone, whatever was called before it.
//
// A call that traps (out of fuel, out of bounds, an unreachable, a host call refused) loses its
// result: a handler's effects stop where it trapped, and an input reads as nothing. The trap is
// logged and the script stays loaded, its handlers' instance made again from the module, since a
// trap leaves the stack it was using where it was. A call past the time limit stops the script for
// the run: it is not called again, which is the one outcome that depends on the machine.
//
// A host is used from one thread, the one that made it; its watchdog is the only other.
using Inputs = std::function<double(std::string_view input)>;

// The ceilings a definition's asking stays within, and the time limit, which is the host's alone.
struct HostLimits
{
	std::uint32_t fuel{10'000'000};
	std::uint32_t memoryPages{256};

	// What a script may keep by key (ScriptStore): its keys and their bytes together, and how many
	// keys, so no mod grows every save. A mod's scripts together may keep as much for the player. A key
	// is 1 to kMaxKeyBytes bytes.
	std::uint32_t storeBytes{64 * 1024};
	std::uint32_t storeKeys{256};

	// What each script may show (Screens): documents open at once, values and lists' columns by name,
	// rows in a list, and the bytes of all its text together. An instrument's sounds are some hundreds,
	// a thousand in a large one.
	std::uint32_t documents{4};
	std::uint32_t values{64};
	std::uint32_t rows{1024};
	std::uint32_t textBytes{64 * 1024};

	// Timers a script may have running at once (Advance).
	std::uint32_t timers{8};

	// Entities one find gives, so that an answer has a size whatever the world holds.
	std::uint32_t found{256};

	// Actions a script may declare: as many as a player would find keys for.
	std::uint32_t actions{16};

	// What one mod's script hands another's, a value with its text and its lists: half of the heap the
	// host copies it into, so that one always fits beside the caller's name.
	std::uint32_t handedBytes{32 * 1024};

	// How deep the calls of one mod to another go within one handler: a few services over one another,
	// and no more of the program's own stack than that.
	std::uint32_t calls{8};

	// Events of its own one script may tell in a frame, each to every script that hears it.
	std::uint32_t told{64};

	// What each script may have of MIDI (Midi): ports open, messages and questions that wait their turn
	// at them, the bytes of those, and what it is told of in a frame, messages and their bytes. An
	// instrument's whole memory goes in one message, and a clock with a player at the keys is some
	// hundreds in a second.
	std::uint32_t midiPorts{8};
	std::uint32_t midiWaiting{64};
	std::uint32_t midiBytes{4 * 1024 * 1024};
	std::uint32_t midiHeard{512};

	// The files a mod may have (Files), how large one may be, and all of them: some hundreds of an
	// instrument's dumps.
	std::uint32_t files{256};
	std::uint32_t fileBytes{4 * 1024 * 1024};
	std::uint32_t filesBytes{64 * 1024 * 1024};

	// A call's wall time. Fuel bounds what a script does; this bounds what fuel cannot see (a
	// machine stalled, a definition with fuel enough for seconds), well past what the most fuel
	// takes in a sanitised Debug build.
	std::chrono::milliseconds time{250};
};

// What scripts keep by key through the store and load imports, by script, then key: each script's
// own, in an encoding it chooses and migrates itself, by a version under a key of its own should it
// want one, so the host never needs its types. Not the instance's memory saved whole, which is up to
// megabytes a script and which a module rebuilt would no longer read. Handlers run outside the step,
// so this is a section of the save game (kStoreSection) and not the world's state, its hash or a
// replay. Ordered by name, so the same keys write the same bytes.
using ScriptKeys = std::map<std::string, std::vector<std::byte>, std::less<>>;
using ScriptStore = std::map<std::string, ScriptKeys, std::less<>>;

inline constexpr std::string_view kStoreSection = "Script.Store";
inline constexpr std::uint32_t kStoreVersion = 1;
inline constexpr std::size_t kMaxKeyBytes = 64;

// How long a timer may run, in seconds: the shortest is as often as a reading is worth reading anew,
// and keeps a script from being called every frame; the longest, a day, past any run that matters.
inline constexpr double kLeastTimerSeconds = 0.1;
inline constexpr double kMostTimerSeconds = 86'400.0;

// The store as a binary archive of the format kStoreSection, at kStoreVersion.
std::vector<std::byte> WriteStore(const ScriptStore &store);

// Throws FormatError for data that does not fit, a key that is empty or too long among it, and
// FormatVersionError for another version.
ScriptStore ReadStore(std::span<const std::byte> bytes);

// What the mods keep for the player (ScriptHost::Settings), as a file of its own: the same, by mount,
// of the format kSettingsFormat.
inline constexpr std::string_view kSettingsFormat = "Script.Settings";

std::vector<std::byte> WriteSettings(const ScriptStore &settings);

ScriptStore ReadSettings(std::span<const std::byte> bytes);

// What of the game's a script needs and there is not, where that is why it does not load.
enum class Lack : std::uint8_t
{
	None,
	Command,
	Component,
	Event,

	// Another mod's, which has others and not that one.
	Function,
};

// A script that does not load: a module that does not parse, an import not granted, an export
// missing or of the wrong signature, a command, a component or an event it needs that the game does not
// have, or a function that the other mod has not. Names the script.
class ScriptError : public std::runtime_error
{
  public:
	explicit ScriptError(const std::string &message, Lack lack = Lack::None, std::string lacking = {})
	    : std::runtime_error{message}, m_lack{lack}, m_lacking{std::move(lacking)}
	{
	}

	Lack WhatLacks() const
	{
		return m_lack;
	}

	// The registered name of the type it needs, or the function, "tally/add".
	const std::string &Lacking() const
	{
		return m_lacking;
	}

  private:
	Lack m_lack;
	std::string m_lacking;
};

// A script LoadAll left out, and why.
struct ScriptRefusal
{
	std::string script;

	// The name of the mount that has its definition.
	std::string mod;
	Lack lack{Lack::None};
	std::string lacking;
	std::string message;
};

// What became of a loaded script, for the console and the tests.
struct ScriptStatus
{
	std::string name;

	// The name of the mount that has its module.
	std::string mod;
	std::uint64_t calls{0};
	std::uint64_t traps{0};

	// Past its time limit, and not called again.
	bool stopped{false};

	// The fuel its last call used, and the most one call has used, of its definition's fuel: what
	// a modder sets the fuel by. A call out of fuel used all of it.
	std::uint32_t lastFuel{0};
	std::uint32_t mostFuel{0};

	// What it keeps by key: the keys, and their bytes and the values' together.
	std::size_t storedKeys{0};
	std::size_t storedBytes{0};

	// The last trap's message, or the reason it stopped.
	std::string lastTrap;

	// The mods it calls on or hears that are off, were stopped or are not there, by their names.
	std::vector<std::string> missing;
};

// An action a loaded script declares, and the name of its mod's mount.
struct ScriptAction
{
	std::string mod;
	std::string script;
	std::string name;
};

// A function a loaded script offers, and the name others know its mod by. The shapes are registered
// names, empty for nothing.
struct ScriptOffer
{
	std::string mod;
	std::string script;
	std::string name;
	std::string takes;
	std::string answers;

	// What an event or a value is of is what it takes.
	OfferKind kind{OfferKind::Function};
};

// What a mod's loaded scripts offer, for what calls on it to be built against: "tally.h" and
// "tally.rs", beside WriteHeader's and WriteRustModule's.
struct LibraryBindings
{
	std::string mod;
	std::string header;
	std::string rust;
};

class ScriptHost
{
  public:
	explicit ScriptHost(const Vfs::FileSystem &fileSystem, HostLimits limits = {});

	~ScriptHost();

	ScriptHost(const ScriptHost &) = delete;

	ScriptHost &operator=(const ScriptHost &) = delete;

	// Who a handler's commands are from, the game's to say call by call: for the event it was called
	// for, the controller the event is for (the player whose vehicle docked, the agent whose order
	// filled), or none. Asked once an event, before its first handler; an export called through Call
	// is asked with an event of no type.
	using Sender = std::function<std::optional<Sim::Controller>(const Sim::SimEvent &event)>;

	// Where scripts' commands go: the world's queue, for a command type the world applies and
	// Reflect marks Script. Without a world, a definition granting a command does not load.
	//
	// A command's sender is the host's to say, not the script's: every Sim::Controller it holds, in
	// its fields, the classes they nest and the elements of its arrays, is replaced by the sender the
	// game gives for the call. With none, a command holding one is refused as it is sent, a trap, so
	// a script cannot command as no one in particular (which MayCommand lets command anything), nor as
	// a player or an NPC the game did not name.
	void SendCommandsTo(Sim::SimWorld &world, Sender sender);

	// The same, every call's sender the one given, or none.
	void SendCommandsTo(Sim::SimWorld &world, std::optional<Sim::Controller> sender = std::nullopt);

	// What a handler reads the world through: the newest stepped snapshot, never the step's state
	// (docs/decisions.md, "Scripts"). One granted "find:<Component>" is told which entities have it
	// there. A script granted "read:<Component>", for a component Reflect marks Script and the world
	// given to SendCommandsTo shows in its snapshots, reads an entity's copy of it here, as the
	// snapshot is when the read is made, so a stepper's current snapshot is given once; it outlives the
	// host or is given again. Without one a read finds nothing. An input may not read: its answer is
	// the option's inputs' alone.
	void ReadFrom(const Sim::Snapshot &snapshot);

	// What scripts granted "ui" show their screens on, which outlives the host or is taken back with
	// null. Each hears ScreenReady at the next TellReady. Without one, as on a server, an open says no
	// and what is set goes nowhere, so a script goes on.
	void ShowOn(Screens *pScreens);

	// ScreenReady, once, to each script granted "ui" that has not heard it since its instance was made:
	// what shows the screens calls it once a frame. Nothing while there is nothing to show them on.
	void TellReady();

	// Gives an event to that script alone, if it has a handler for its type; nothing for a script not
	// loaded. What it sends is from whom the game's Sender says for the event, as in Dispatch. With a
	// message, that is what the handler reads by its midi import.
	void Tell(
	    std::string_view script, entt::meta_any event, std::span<const std::uint8_t> message = {});

	// What has the machine's MIDI, until it is given null: each script granted "midi" has ports by it.
	// Without, they find none. What was of one it replaces is gone.
	void PlayOn(Midi *pMidi);

	// What has the player's folder, until it is given null: each script granted "files" has its mod's
	// own there. Without, none is kept and none is found.
	void KeepFilesBy(Files *pFiles);

	// Presentation's seconds, which never go back, given once a frame by what drives the host, before
	// the scripts' screens: each script whose handlers have not heard ScriptReady since their instance
	// was made hears it, and then TimerDue for each of its timers that is due. One several times
	// overdue, as after a long frame, is heard once. What a script granted "time" reads is the seconds
	// given last.
	void Advance(double seconds);

	double Seconds() const
	{
		return m_seconds;
	}

	// The step the snapshot handlers read is after (ReadFrom), 0 without one.
	std::uint64_t Step() const;

	const HostLimits &Limits() const
	{
		return m_limits;
	}

	// The name of one of the mounts the scripts are read from.
	std::string_view MountOf(std::size_t mount) const;

	// What ShowOn gave, null for none, and PlayOn and KeepFilesBy.
	Screens *ShownOn() const
	{
		return m_pScreens;
	}

	Midi *PlayedOn() const
	{
		return m_pMidi;
	}

	Files *KeptBy() const
	{
		return m_pFiles;
	}

	// Loads a script under its name: its definition checked against the host's limits, its module
	// read and parsed, every import checked against what it is granted, every handler's and input's
	// export against its signature, and an instance made. Throws ScriptError naming the script and
	// what does not fit, and then nothing of it is kept. A name already loaded is replaced,
	// but for one of the other reach, which is refused. So is one that calls on a function of a mod
	// that is loaded and has not got it, or has it in other shapes than the module was built against;
	// one whose mod is not loaded is called on in vain until it is.
	void Load(std::string_view name, const ScriptDefinition &definition, Reach reach = Reach::World);

	// Every script the registry defines, in name order. One that does not load is logged and left
	// out, as a mod that cannot be mounted is, and the rest load. Returns how many did. With
	// directories, one whose module is under none of them does not load. Called again, as mods come and
	// go while the game runs, a script as it was stays and goes on, and one of this reach that the
	// registry defines no more is unloaded.
	std::size_t LoadAll(
	    const Sim::DefinitionRegistry &definitions, std::span<const std::string_view> directories = {},
	    Reach reach = Reach::World);

	// Loads again each script whose module has changed since it loaded, its file or the mount that
	// shadows it, as the resource manager reloads a file: for a modder rebuilding a script while the
	// game runs, in development. A script loaded again keeps its keys, its handlers' instance made
	// afresh, and answers its inputs from the new module from then on, so a run that
	// reloads is not one a replay repeats. One whose new module does not load stays as it was, the
	// failure logged, and is tried again only once the module changes again. Returns how many were
	// loaded again.
	std::size_t ReloadChanged();

	// What the player keeps from a mod, by its mount's name and the types' registered names, from now
	// on and whatever is loaded: a command it may not send is dropped, a component it may not see is on
	// no entity, and an event of one is not told to it. Empty for nothing. A name of no type is passed
	// over.
	void Withhold(
	    std::string_view mod, std::span<const std::string> sent, std::span<const std::string> seen);

	// Those of every reach that the last LoadAll of it left out, in name order.
	std::vector<ScriptRefusal> Refused() const;

	void Unload(std::string_view name);

	// Gives the event to each script with a handler for its type, in the scripts' name order.
	void Dispatch(const Sim::SimEvent &event);

	bool Answers(std::string_view input) const;

	// The input from the script that answers it, which may ask game for the option's other inputs;
	// nothing for a call that trapped or a script stopped. Throws std::invalid_argument for an input
	// no script answers.
	double Input(std::string_view input, const Inputs &game);

	// The scripts' inputs over the game's: an input a script answers is the script's, and any other
	// the game's. The host outlives what it returns.
	Inputs WithScripts(Inputs game);

	// Calls an export taking and returning i32s, under the script's limits: the console's and the
	// tests' way in. Nothing when the call trapped, the reason logged; throws std::invalid_argument
	// for a script not loaded or a function it does not export with that many i32s.
	std::optional<std::vector<std::int32_t>> Call(
	    std::string_view script, std::string_view function, std::span<const std::int32_t> arguments);

	// What every script keeps by key, loaded or not: a script unloaded, or left out of a run, keeps
	// its keys for when it loads again.
	const ScriptStore &Store() const;

	// Replaces every script's keys, as a save's are loaded (ReadStore), and makes each loaded
	// script's handlers' instance again from its module, so what a script holds in memory is the
	// loaded game's and nothing of the game before it: it reads its keys again. A script whose
	// instance cannot be made is stopped, as after a trap.
	void SetStore(ScriptStore store);

	// What the scripts granted "settings" keep for the player and not in a save, by the name of the
	// mod's mount and then by key: a mod's scripts share theirs. One not mounted this run keeps its
	// own. What has the player's directory sets them once, before the scripts are first called, and
	// writes them when the revision has moved, as one is changed; without that, as on a server, they
	// last the run.
	const ScriptStore &Settings() const;

	std::uint64_t SettingsRevision() const;

	void SetSettings(ScriptStore settings);

	// The scripts loaded, in name order.
	std::vector<ScriptStatus> Scripts() const;

	// The actions the loaded scripts declare, in the scripts' name order.
	std::vector<ScriptAction> Actions() const;

	// What they offer other mods, likewise.
	std::vector<ScriptOffer> Offers() const;

	std::size_t LoadedModules() const;

	// The bindings for script authors over every class Reflect marks Script, with a send import for
	// each that the world applies and a read import for each it shows: the C header (Script::Header)
	// and the Rust module (Script::RustModule).
	std::string WriteHeader();

	std::string WriteRustModule();

	// In the mods' name order.
	std::vector<LibraryBindings> WriteLibraries() const;

	struct Script;

  private:
	// The types among these the world applies as commands, and those it shows in its snapshots.
	std::vector<entt::meta_type> Commands(std::span<const entt::meta_type> types) const;

	std::vector<entt::meta_type> Reads(std::span<const entt::meta_type> types) const;

	const Vfs::FileSystem &m_fileSystem;
	HostLimits m_limits;
	Sim::SimWorld *m_pWorld{nullptr};
	Sender m_sender;
	const Sim::Snapshot *m_pSnapshot{nullptr};
	Screens *m_pScreens{nullptr};
	Midi *m_pMidi{nullptr};
	Files *m_pFiles{nullptr};
	double m_seconds{0.0};

	// The sender the call running now sends as.
	std::optional<Sim::Controller> m_calling;
	struct Impl;
	std::unique_ptr<Impl> m_pImpl;
};
} // namespace Jettison::Script
