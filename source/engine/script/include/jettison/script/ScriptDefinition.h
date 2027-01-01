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
// name ("Dock.Landed"), as void handler(const Dock_Landed *event). Registered as
// "Script.EventHandler".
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

	// What the module may import beyond answering inputs: "log"; "store", for the imports store and
	// load, which keep bytes by key in the game's saves; "settings", for bytes kept for the player and
	// not in a save; "time", for presentation's seconds, the step and timers; "ui", for screens of its
	// own mod's (Screens); and "send:<Command>" for each command it may send, by the command's
	// registered name.
	std::vector<std::string> capabilities;
	std::vector<EventHandler> events;
	std::vector<InputFunction> inputs;

	// Keys of the mod's own, by name, for one granted "actions": each on nothing until the player binds
	// it, and heard as ActionPressed.
	std::vector<std::string> actions;

	bool operator==(const ScriptDefinition &) const = default;
};

inline constexpr std::uint32_t kScriptVersion = 1;
inline constexpr std::string_view kScriptDirectory = "defs/scripts";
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
inline constexpr char kScreenCapability[] = "ui";
inline constexpr char kScreenOpenImport[] = "ui_open";
inline constexpr char kScreenCloseImport[] = "ui_close";
inline constexpr char kScreenTextImport[] = "ui_text";
inline constexpr char kScreenNumberImport[] = "ui_number";
inline constexpr char kScreenFlagImport[] = "ui_flag";
inline constexpr char kScreenRowsImport[] = "ui_rows";

// Registers the types with Reflect, once however often it is called.
void RegisterTypes();

// Every script definition under defs/scripts into the registry. One that does not read, as a misspelt
// field, is logged, naming its file and mount, and left out, as a script whose module does not load
// is (ScriptHost::LoadAll), since a mod's script is optional to the game. Throws UnsupportedTypeError
// as the registry's Load does.
void LoadDefinitions(Sim::DefinitionRegistry &definitions);
} // namespace Jettison::Script
