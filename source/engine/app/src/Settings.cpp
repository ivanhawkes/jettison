#include "Settings.h"

#include <algorithm>
#include <format>
#include <stdexcept>
#include <system_error>
#include <utility>
#include <vector>

#include <jettison/core/Log.h>
#include <jettison/core/Text.h>
#include <jettison/input/Actions.h>

namespace Jettison::App
{
namespace
{
constexpr Core::Category kSettings{"settings"};


// The context and the action a command names, as the input system has them.
Input::ActionId Named(
    const Input::InputSystem &input, std::span<const std::string> arguments, std::string_view usage)
{
	if (arguments.size() < 2)
		throw std::runtime_error{std::format("usage: {}", usage)};
	try
	{
		const Input::ActionId action = input.Action(arguments[1]);

		// Throws for a context that is not defined.
		(void)input.Bindings(arguments[0], action);
		return action;
	}
	catch (const std::logic_error &error)
	{
		throw std::runtime_error{error.what()};
	}
}
} // namespace


Settings::Settings(std::filesystem::path file) : m_file{std::move(file)}
{
}


void Settings::Load(Input::InputSystem &input)
{
	try
	{
		m_config.Load(m_file);

		// Both parsed before either applies: the joysticks into a map of their own first.
		Input::JoystickMap joysticks;
		joysticks.Load(m_config);
		input.LoadBindings(m_config);
		m_joysticks = std::move(joysticks);
	}
	catch (const std::runtime_error &error)
	{
		Core::Log(
		    Core::Severity::Warning, kSettings,
		    "The settings were not applied, and the defaults stand: {}", error.what());
		m_unread = true;
		return;
	}
	Core::Log(Core::Severity::Info, kSettings, "Settings from {}", m_file.string());
}


void Settings::LoadModBindings(Input::InputSystem &input)
{
	try
	{
		input.LoadBindings(m_config, Input::kModContext);
	}
	catch (const std::runtime_error &error)
	{
		Core::Log(
		    Core::Severity::Warning, kSettings, "The mods' actions are on nothing: {}", error.what());
		m_unread = true;
	}
}


void Settings::Save(const Input::InputSystem &input)
{
	if (m_unread)
		KeepUnread(m_file);
	m_unread = false;
	input.SaveBindings(m_config);
	m_joysticks.Save(m_config);
	m_config.Save(m_file);
}


void KeepUnread(const std::filesystem::path &file)
{
	std::filesystem::path aside = file;
	aside += ".unread";
	std::error_code error;
	if (!std::filesystem::exists(file, error))
		return;
	std::filesystem::copy_file(file, aside, std::filesystem::copy_options::overwrite_existing, error);
	if (error)
		throw std::runtime_error{std::format(
		    "{} did not read, and could not be kept aside as {}: {}", file.string(), aside.string(),
		    error.message())};
	Core::Log(
	    Core::Severity::Warning, kSettings, "The settings that did not read are kept as {}",
	    aside.string());
}


std::string DescribeBinding(
    const Input::InputSystem &input, std::string_view context, const Input::NamedAction &action)
{
	const std::vector<Input::Binding> &bindings = input.Bindings(context, action.action);
	std::string text = std::format(
	    "{}.{} is {}", context, action.name,
	    bindings.empty() ? "on nothing" : Input::FormatBindings(bindings));
	if (context == Input::kModContext)
		for (const Input::Binding &binding : bindings)
			if (const std::optional<std::string> holder = input.GivesUpTo(action.action, binding))
				text +=
				    std::format(", and gives {} up to {}", Input::FormatBindings({binding}), *holder);
	return text;
}


std::vector<std::string> ListBindings(const Input::InputSystem &input, std::string_view context)
{
	std::vector<std::string> contexts = input.Contexts();
	if (!context.empty())
	{
		if (std::ranges::find(contexts, context) == contexts.end())
			throw std::runtime_error{
			    std::format("there is no context '{}': {}", context, Core::Join(contexts, ", "))};
		contexts = {std::string{context}};
	}
	std::ranges::stable_partition(
	    contexts, [](const std::string &each) { return each != Input::kModContext; });
	std::vector<std::string> lines;
	for (const std::string &each : contexts)
		for (const Input::NamedAction &action : input.ActionsOf(each))
			lines.push_back(DescribeBinding(input, each, action));
	return lines;
}


std::vector<std::string> GivenUpBindings(const Input::InputSystem &input)
{
	std::vector<std::string> lines;
	const std::vector<std::string> contexts = input.Contexts();
	if (std::ranges::find(contexts, Input::kModContext) == contexts.end())
		return lines;
	for (const Input::NamedAction &action : input.ActionsOf(Input::kModContext))
		if (std::ranges::any_of(
		        input.Bindings(Input::kModContext, action.action), [&](const Input::Binding &binding)
		        { return input.GivesUpTo(action.action, binding).has_value(); }))
			lines.push_back(DescribeBinding(input, Input::kModContext, action));
	return lines;
}


BindResult Bind(Input::InputSystem &input, std::span<const std::string> arguments)
{
	constexpr std::string_view kUsage = "bind <context> <action> [bindings...]";
	const Input::ActionId action = Named(input, arguments, kUsage);
	const std::string &context = arguments[0];
	const Input::NamedAction named{action, arguments[1]};
	if (arguments.size() == 2)
		return {DescribeBinding(input, context, named), false};

	const std::string text = Core::Join(arguments.subspan(2), ",");
	const std::optional<std::vector<Input::Binding>> bindings = Input::ParseBindings(text);
	if (!bindings)
		throw std::runtime_error{std::format("'{}' is not bindings", text)};
	const std::vector<std::string> before = GivenUpBindings(input);
	try
	{
		input.Rebind(context, action, *bindings);
	}
	catch (const std::logic_error &error)
	{
		throw std::runtime_error{error.what()};
	}
	std::string message = DescribeBinding(input, context, named);

	// A mod whose key the player has just given to the game stops hearing it, so that is said.
	if (context != Input::kModContext)
		for (const std::string &line : GivenUpBindings(input))
			if (std::ranges::find(before, line) == before.end())
				message += "; " + line;
	return {std::move(message), true};
}


BindResult Unbind(Input::InputSystem &input, std::span<const std::string> arguments)
{
	const Input::ActionId action = Named(input, arguments, "unbind <context> <action>");
	if (arguments.size() != 2)
		throw std::runtime_error{"usage: unbind <context> <action>"};
	input.ResetBindings(arguments[0], action);
	const std::vector<Input::Binding> &defaults = input.Bindings(arguments[0], action);
	return {
	    std::format(
	        "{}.{} is back to {}", arguments[0], arguments[1],
	        defaults.empty() ? "nothing" : Input::FormatBindings(defaults)),
	    true};
}
} // namespace Jettison::App
