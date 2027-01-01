#include "ModActions.h"

#include <algorithm>
#include <format>
#include <stdexcept>
#include <utility>

#include <jettison/console/Console.h>
#include <jettison/core/Log.h>
#include <jettison/core/Text.h>
#include <jettison/script/ScriptHost.h>

#include "ModScreens.h"
#include "Settings.h"

namespace Jettison::App
{
namespace
{
constexpr Core::Category kModActions{"mods"};
} // namespace


ModActions::ModActions(
    Input::InputSystem &input, Settings &settings, Console::Console &console,
    std::span<const Script::ScriptAction> actions, Press press)
    : m_input{input}, m_settings{settings}, m_console{console}, m_press{std::move(press)}
{
	Take(actions);
}


void ModActions::Take(std::span<const Script::ScriptAction> actions)
{
	for (auto &[mod, own] : m_mods)
		for (Action &action : own)
			action.scripts.clear();
	bool defined = false;
	for (const Script::ScriptAction &declared : actions)
	{
		const std::string mod{ModName(declared.mod)};
		Actions &own = m_mods[mod];
		const auto same = std::ranges::find(own, declared.name, &Action::name);
		if (same != own.end())
		{
			same->scripts.push_back(declared.script);
			continue;
		}
		try
		{
			own.push_back(
			    {declared.name, m_input.DefineModAction(mod, declared.name), {declared.script}});
			defined = true;
		}
		catch (const std::logic_error &error)
		{
			Core::Log(
			    Core::Severity::Warning, kModActions, "The mod '{}' goes without its action '{}': {}",
			    mod, declared.name, error.what());
		}
	}
	if (!defined)
		return;
	m_settings.LoadModBindings(m_input);
	for (const std::string &line : GivenUpBindings(m_input))
		Core::Log(Core::Severity::Warning, kModActions, "{}", line);

	for (const auto &[mod, own] : m_mods)
	{
		if (own.empty() || !m_commands.insert(mod).second)
			continue;
		const std::string command = Input::ModSegment(mod);
		try
		{
			m_console.RegisterCommand(
			    command,
			    std::format(
			        "Does what a key of the mod {0}'s does, or lists them: {1} [<action> [value...]]",
			        mod, command),
			    [this, mod](Console::Console &from, std::span<const std::string> arguments)
			    { Run(from, mod, arguments); });
		}
		catch (const std::logic_error &error)
		{
			Core::Log(
			    Core::Severity::Warning, kModActions, "The mod '{}' goes without a console command: {}",
			    mod, error.what());
		}
	}
}


void ModActions::Poll() const
{
	for (const auto &[mod, own] : m_mods)
		for (const Action &action : own)
			if (m_input.WasPressedThisFrame(action.id))
				for (const std::string &script : action.scripts)
					m_press(script, {action.name, {}});
}


void ModActions::Run(
    Console::Console &console, const std::string &mod, std::span<const std::string> arguments) const
{
	Actions own = m_mods.at(mod);
	std::erase_if(own, [](const Action &action) { return action.scripts.empty(); });
	if (own.empty())
		throw std::invalid_argument{std::format("the mod '{}' is off", mod)};
	if (arguments.empty())
	{
		for (const Action &action : own)
			console.Print(DescribeBinding(
			    m_input, Input::kModContext,
			    {action.id, std::format("{}.{}", Input::ModSegment(mod), action.name)}));
		return;
	}
	const auto action = std::ranges::find(own, arguments[0], &Action::name);
	if (action == own.end())
		throw std::invalid_argument{std::format(
		    "the mod '{}' has no action '{}': {}", mod, arguments[0],
		    Core::Join(own, ", ", [](const Action &each) { return std::string_view{each.name}; }))};
	const std::vector<Script::ScreenArgument> values = PressedValues(arguments.subspan(1));
	for (const std::string &script : action->scripts)
		m_press(script, {action->name, values});
}
} // namespace Jettison::App
