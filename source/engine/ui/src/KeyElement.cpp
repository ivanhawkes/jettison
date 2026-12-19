#include "KeyElement.h"

#include <RmlUi/Core/StringUtilities.h>

#include <algorithm>
#include <format>
#include <stdexcept>
#include <vector>

#include <jettison/core/Log.h>
#include <jettison/input/Actions.h>
#include <jettison/ui/InputNames.h>
#include <jettison/ui/StringTable.h>

#include "UiLog.h"

namespace Jettison::Ui::Detail
{
namespace
{
// Which of two an attribute names, the first when it is not given. Throws std::logic_error for any
// other.
bool IsSecond(std::string_view value, std::string_view first, std::string_view second)
{
	if (value != second && value != first && !value.empty())
		throw std::logic_error{std::format("'{}' is neither '{}' nor '{}'", value, first, second)};
	return value == second;
}


// The inputs of an action named as the settings name it, context.action.
std::vector<Input::HeardInput> InputsOf(
    const Input::InputSystem &input, std::string_view action, std::string_view way,
    std::string_view component)
{
	const std::size_t dot = action.find('.');
	if (dot == std::string_view::npos)
		throw std::logic_error{"it is not a context and an action, context.action"};
	return input.InputsOf(
	    action.substr(0, dot), input.Action(action.substr(dot + 1)), IsSecond(way, "+", "-") ? -1 : 1,
	    IsSecond(component, "x", "y") ? 1 : 0);
}
} // namespace


std::string KeyNames::Name(
    std::string_view action, std::string_view way, std::string_view component) const
{
	if (m_pInput == nullptr)
		return std::string{action};
	std::vector<Input::HeardInput> inputs;
	try
	{
		inputs = InputsOf(*m_pInput, action, way, component);
	}
	catch (const std::logic_error &error)
	{
		if (m_unknown.emplace(std::format("{} {} {}", action, way, component)).second)
			Core::Log(
			    Core::Severity::Warning, kUi, "No input can be named for the action '{}': {}", action,
			    error.what());
		return std::string{action};
	}
	if (inputs.empty())
		return std::string{m_strings.Text("input.unset")};
	const auto inHand = std::ranges::find_if(
	    inputs, [used = m_pInput->LastUsed()](const Input::HeardInput &each)
	    { return Input::GroupOf(each.input.device) == used; });
	return InputName(m_strings, inHand == inputs.end() ? inputs.front() : *inHand);
}


std::uint64_t KeyNames::Revision() const
{
	return m_pInput == nullptr ? 0 : m_pInput->Revision() + 1;
}


void KeyElement::OnAttributeChange(const Rml::ElementAttributes &changed)
{
	Rml::Element::OnAttributeChange(changed);
	m_shown.reset();
}


void KeyElement::OnUpdate()
{
	Rml::Element::OnUpdate();
	if (m_shown == m_names.Revision())
		return;
	m_shown = m_names.Revision();

	// A row's data-attr-action has no action until its model is read.
	const auto action = GetAttribute<Rml::String>("action", "");
	SetInnerRML(
	    action.empty() ? ""
	                   : Rml::StringUtilities::EncodeRml(m_names.Name(
	                         action, GetAttribute<Rml::String>("way", ""),
	                         GetAttribute<Rml::String>("component", ""))));
}


Rml::ElementPtr KeyInstancer::InstanceElement(
    Rml::Element * /*pParent*/, const Rml::String &tag, const Rml::XMLAttributes & /*attributes*/)
{
	return Rml::ElementPtr{new KeyElement{tag, m_names}};
}


void KeyInstancer::ReleaseElement(Rml::Element *pElement)
{
	// RmlUi hands back what InstanceElement made.
	delete pElement; // NOLINT(cppcoreguidelines-owning-memory)
}
} // namespace Jettison::Ui::Detail
