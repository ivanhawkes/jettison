#pragma once

#include <functional>
#include <map>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include <jettison/input/Actions.h>
#include <jettison/script/ScriptEvents.h>

namespace Jettison::Console
{
class Console;
}

namespace Jettison::Script
{
struct ScriptAction;
}

namespace Jettison::App
{
class Settings;

// The keys of the mods' own (docs/scripts.md, "Keys of the mod's own"): each action their scripts
// declare, defined in the input system under its mod's name, on what the player's settings have it on,
// and on nothing until they do; and a console command a mod, by the mod's name, which does what its
// keys do.
class ModActions
{
  public:
	// Tells a script of an action of its own.
	using Press = std::function<void(std::string_view script, Script::ActionPressed pressed)>;

	// Once the game's own actions, commands and bindings are there, so that no mod takes one. What is
	// left out or given up is logged, naming the mod and what has it. What it is given outlives it.
	ModActions(
	    Input::InputSystem &input, Settings &settings, Console::Console &console,
	    std::span<const Script::ScriptAction> actions, Press press);

	// The actions of the scripts there are now, as mods came and went while the game runs. A mod that
	// is gone keeps its keys, which do nothing until it is back. shortcut: no other mod can have them
	// meanwhile, until the next start; a mod's keys would be let go once the input system can forget an
	// action.
	void Take(std::span<const Script::ScriptAction> actions);

	ModActions(const ModActions &) = delete;

	ModActions &operator=(const ModActions &) = delete;

	// Once a frame, after the input's poll: what was pressed is told to the scripts that declare it.
	void Poll() const;

  private:
	struct Action
	{
		std::string name;
		Input::ActionId id;
		std::vector<std::string> scripts;
	};
	using Actions = std::vector<Action>;

	// The mod's command: its actions listed with their keys, or one pressed, with the values after it.
	void Run(Console::Console &console, const std::string &mod, std::span<const std::string> arguments)
	    const;

	Input::InputSystem &m_input;
	Settings &m_settings;
	Console::Console &m_console;
	Press m_press;

	// By the mods' names.
	std::map<std::string, Actions> m_mods;

	// The mods whose command was registered, or refused.
	std::set<std::string> m_commands;
};
} // namespace Jettison::App
