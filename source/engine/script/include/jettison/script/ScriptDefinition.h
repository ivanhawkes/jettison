#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace Jettison::Sim
{
class DefinitionRegistry;
}

namespace Jettison::Script
{
// A script: defs/scripts/<name>.yaml, loaded through Sim::DefinitionRegistry, so a mod adds one
// with a file and changes another's grants or fuel with a patch, as it would a good's price. It
// names its module (a .wasm through the VFS, usually beside it in the same mod), what each call
// may spend, what the module is granted, and which of its exports the host calls, and for what
// (docs/scripts.md).

// A handler: the exported function called with each event of the type, by the type's registered
// name ("Dock.Landed"), as void handler(const Dock_Landed *event), or with what another mod tells, by
// that mod's name and its own ("tally/changed"). Registered as "Script.EventHandler".
struct EventHandler
{
	std::string event;
	std::string function;

	bool operator==(const EventHandler &) const = default;
};

// An input the script answers for a decision's considerations: the name a consideration asks for,
// and the exported function that works it out, as double input(void), reading the option's other
// inputs through jettison_input. Registered as "Script.InputFunction".
struct InputFunction
{
	std::string input;
	std::string function;

	bool operator==(const InputFunction &) const = default;
};

// A function other mods' scripts may call, each as it is granted "call:<mod>/<name>" (docs/scripts.md,
// "Mods that serve other mods"). Registered as "Script.FunctionOffer".
struct FunctionOffer
{
	// Letters, digits and underscores; with "@2" and on for a version of it that what was built against
	// the one before cannot use, which may be offered beside it.
	std::string name;

	// The export: const <answers> *function(const <takes> *value, const jettison_string *caller), or
	// void for one that answers nothing. The caller is the mod's name (ModName).
	std::string function;

	// The registered names of types scripts see, empty for nothing.
	std::string takes;
	std::string answers;

	bool operator==(const FunctionOffer &) const = default;
};

// A name with the registered type, one that scripts see, of what goes by it. Registered as
// "Script.NamedShape".
struct NamedShape
{
	// As FunctionOffer's.
	std::string name;
	std::string type;

	bool operator==(const NamedShape &) const = default;
};

// What a mod may have for others.
enum class OfferKind : std::uint8_t
{
	Function,
	Event,
	Value
};

// Registered as "Script.ScriptDefinition", every field Saved.
struct ScriptDefinition
{
	// The module's virtual path.
	std::string module;

	// The interpreter's instructions a call may run before it traps: the same count on every run,
	// so a script out of fuel stops at the same place in every build.
	std::uint32_t fuel{100'000};

	// The most the module's linear memory may grow to, in 64 KiB pages, its stack and the host's
	// heap for what it is given among them.
	std::uint32_t memoryPages{16};

	// What the module may ask of the host beyond its inputs' (docs/scripts.md, "Imports are
	// capabilities"): "log", "store", "settings", "time", "actions", "ui", "midi", "files", "send:",
	// "read:" or "find:" with the registered name of the command or the component, and "call:" with a
	// function of another mod's, "tally/add".
	std::vector<std::string> capabilities;
	std::vector<EventHandler> events;
	std::vector<InputFunction> inputs;

	// Keys of the mod's own, by name, for one granted "actions": each on nothing until the player binds
	// it, and heard as ActionPressed.
	std::vector<std::string> actions;

	// What other mods may have of it: functions to call, events it tells and values it publishes for
	// their documents to show. What is not listed is not to be had.
	std::vector<FunctionOffer> offers;
	std::vector<NamedShape> tells;
	std::vector<NamedShape> publishes;

	bool operator==(const ScriptDefinition &) const = default;
};

// The name other mods know a mod by, from its mount's: "tally" for "mod:tally", and a game's content by
// its mount's own.
std::string_view ModName(std::string_view mount);

inline constexpr std::uint32_t kScriptVersion = 1;
inline constexpr std::string_view kScriptDirectory = "defs/scripts";

// Where a mod for the client alone defines its scripts, apart from the world's content: a server loads
// none, and compares none with its players'.
inline constexpr std::string_view kScreenScriptDirectory = "ui/scripts";

// What a script's place lets it reach, whatever it asks for. One of the screen's alone may have every
// capability, "midi" and "files" among them, which are of the player's machine and no other's, since
// what it sends is a command, recorded as the player's own are, but it answers no input: that is inside
// the step, and a server and the other players do not have the script.
enum class Reach : std::uint8_t
{
	World,
	Screen
};

inline constexpr char kLogCapability[] = "log";
inline constexpr char kStoreCapability[] = "store";
inline constexpr char kStoreImport[] = "store";
inline constexpr char kLoadImport[] = "load";
inline constexpr char kInputImport[] = "input";
inline constexpr char kSettingsCapability[] = "settings";
inline constexpr char kSettingStoreImport[] = "setting_store";
inline constexpr char kSettingLoadImport[] = "setting_load";
inline constexpr char kTimeCapability[] = "time";
inline constexpr char kTimeSecondsImport[] = "time_seconds";
inline constexpr char kTimeStepImport[] = "time_step";
inline constexpr char kTimerStartImport[] = "timer_start";
inline constexpr char kTimerStopImport[] = "timer_stop";
inline constexpr char kActionsCapability[] = "actions";
inline constexpr char kMidiCapability[] = "midi";
inline constexpr char kMidiPortImport[] = "midi_port";
inline constexpr char kMidiOpenImport[] = "midi_open";
inline constexpr char kMidiPaceImport[] = "midi_pace";
inline constexpr char kMidiSendImport[] = "midi_send";
inline constexpr char kMidiAskImport[] = "midi_ask";
inline constexpr char kMidiStopImport[] = "midi_stop";
inline constexpr char kMidiReadImport[] = "midi_read";
inline constexpr char kMidiGoneImport[] = "midi_gone";
inline constexpr char kMidiComingImport[] = "midi_coming";
inline constexpr char kFilesCapability[] = "files";
inline constexpr char kFileWriteImport[] = "file_write";
inline constexpr char kFileReadImport[] = "file_read";
inline constexpr char kFileNameImport[] = "file_name";
inline constexpr char kScreenCapability[] = "ui";
inline constexpr char kScreenOpenImport[] = "ui_open";
inline constexpr char kScreenCloseImport[] = "ui_close";
inline constexpr char kScreenTextImport[] = "ui_text";
inline constexpr char kScreenNumberImport[] = "ui_number";
inline constexpr char kScreenFlagImport[] = "ui_flag";
inline constexpr char kScreenRowsImport[] = "ui_rows";

// What a capability, and the import it grants, has before the function of another mod's.
inline constexpr std::string_view kCallPrefix = "call:";

// What a mod that hears another's event is listed as asking for, and its module's layouts name it by.
inline constexpr std::string_view kHearPrefix = "hear:";

// The imports of a script whose definition lists what it tells and publishes.
inline constexpr char kTellImport[] = "tell";
inline constexpr char kPublishImport[] = "publish";

// Registers the types with Reflect, once however often it is called.
void RegisterTypes();

// Every script definition under the directory into the registry, as its only ones. One that does not
// read, as a misspelt field, is logged, naming its file and mount, and left out, as a script whose
// module does not load is (ScriptHost::LoadAll), since a mod's script is optional to the game. Throws
// UnsupportedTypeError as the registry's Load does.
void LoadDefinitions(
    Sim::DefinitionRegistry &definitions, std::string_view directory = kScriptDirectory);
} // namespace Jettison::Script
