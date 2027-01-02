#include "DocumentElements.h"

#include <RmlUi/Core/ComputedValues.h>
#include <RmlUi/Core/ElementDocument.h>
#include <RmlUi/Core/ElementText.h>
#include <RmlUi/Core/Elements/ElementFormControl.h>

#include <algorithm>
#include <array>
#include <format>
#include <map>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <utility>

namespace Jettison::Ui::Detail
{
namespace
{
// The kinds a click does something to of itself. A slider is dragged and a field is typed into.
constexpr std::array<std::string_view, 7> kPressed{"button", "checkbox", "option", "radio",
                                                   "select", "submit",   "tab"};

// RmlUi's attribute for a control, and the class ui/base.rcss greys a button by.
constexpr const char *kDisabled = "disabled";

// An element of a document, with the name it is told and pressed by.
struct Named
{
	Rml::Element *pElement;
	std::string name;

	// What a click on it presses: itself, the nearest it is in, or nothing.
	const Rml::Element *pPressed;

	// Whether it is shown, as all it is in is too.
	bool visible;

	// Whether its text is told with that of one it is in.
	bool inText;
};


std::string KindOf(const Rml::Element &element)
{
	const std::string &tag = element.GetTagName();
	return tag == "input" ? element.GetAttribute<Rml::String>("type", "text") : tag;
}


bool TakesPress(const Rml::Element &element)
{
	return element.GetComputedValues().pointer_events() != Rml::Style::PointerEvents::None &&
	       (std::ranges::find(kPressed, KindOf(element)) != kPressed.end() ||
	        element.HasAttribute("data-event-click") || element.HasAttribute("onclick"));
}


bool IsDisabled(const Rml::Element &element)
{
	return element.HasAttribute(kDisabled) || element.IsClassSet(kDisabled);
}


// A select's options are among the elements RmlUi keeps apart from the document's own. The other
// controls' are their workings, such as the dots of a password.
int CountChildren(const Rml::Element &element)
{
	return element.GetNumChildren(element.GetTagName() == "select");
}


// The words of the element's own text, or of all shown in it, each after a space: a row's cells have
// none between them.
std::string TextOf(const Rml::Element &element, bool ownAlone)
{
	std::string text;
	for (int index = 0; index < CountChildren(element); ++index)
	{
		Rml::Element *const pChild = element.GetChild(index);
		if (!pChild->IsVisible())
			continue;
		const auto *const pText = rmlui_dynamic_cast<const Rml::ElementText *>(pChild);
		std::istringstream words{
		    pText != nullptr ? pText->GetText()
		    : ownAlone       ? std::string{}
		                     : TextOf(*pChild, false)};
		for (std::string word; words >> word;)
			text += (text.empty() ? "" : " ") + word;
	}
	return text;
}


bool HasText(const Rml::Element &element)
{
	return !TextOf(element, true).empty();
}


// The element and all below it, in the document's order. An id is the first element's that has it,
// since each copy of a repeated row has the ids written in it.
void AddNamed(Named named, std::set<std::string> &ids, std::vector<Named> &all)
{
	all.push_back(named);
	const Rml::Element &element = *named.pElement;
	const bool inText = named.inText || named.pPressed == &element || HasText(element);
	std::map<std::string, int> counts;
	for (int index = 0; index < CountChildren(element); ++index)
	{
		Rml::Element *const pChild = element.GetChild(index);
		if (rmlui_dynamic_cast<const Rml::ElementText *>(pChild) != nullptr)
			continue;
		const int place = ++counts[pChild->GetTagName()];
		const std::string &id = pChild->GetId();
		AddNamed(
		    {.pElement = pChild,
		     .name = !id.empty() && ids.insert(id).second
		                 ? id
		                 : std::format("{}/{}[{}]", named.name, pChild->GetTagName(), place),
		     .pPressed = TakesPress(*pChild) ? pChild : named.pPressed,
		     .visible = named.visible && pChild->IsVisible(),
		     .inText = inText},
		    ids, all);
	}
}


std::vector<Named> NameAll(Rml::ElementDocument &document)
{
	std::vector<Named> all;
	const std::string name = document.GetId().empty() ? document.GetTagName() : document.GetId();
	std::set<std::string> ids{name};
	AddNamed(
	    {.pElement = &document,
	     .name = name,
	     .pPressed = TakesPress(document) ? &document : nullptr,
	     .visible = document.IsVisible(),
	     .inText = false},
	    ids, all);
	return all;
}


ElementInfo Describe(const Named &named)
{
	const Rml::Element &element = *named.pElement;
	ElementInfo info{
	    .name = named.name,
	    .kind = KindOf(element),
	    .text = TextOf(element, false),
	    .value = {},
	    .enabled = {},
	    .chosen = {}};
	if (info.kind == "checkbox" || info.kind == "radio")
		info.value = element.HasAttribute("checked") ? "on" : "off";
	else if (const auto *pControl = rmlui_dynamic_cast<const Rml::ElementFormControl *>(&element);
	         pControl != nullptr && info.kind != "password")
		info.value = pControl->GetValue();
	if (named.pPressed == &element)
		info.enabled = !IsDisabled(element);
	if (element.IsClassSet("chosen") || (info.kind == "tab" && element.IsPseudoClassSet("selected")))
		info.chosen = true;
	return info;
}


bool IsTold(const Named &named)
{
	const Rml::Element &element = *named.pElement;
	return named.visible && (named.pPressed == &element ||
	                         rmlui_dynamic_cast<const Rml::ElementFormControl *>(&element) != nullptr ||
	                         (HasText(element) && (!named.inText || named.name == element.GetId())));
}
} // namespace


std::vector<ElementInfo> TellElements(Rml::ElementDocument &document)
{
	std::vector<ElementInfo> told;
	for (const Named &named : NameAll(document))
		if (IsTold(named))
			told.push_back(Describe(named));
	return told;
}


ElementInfo PressElement(Rml::ElementDocument &document, std::string_view name)
{
	const std::vector<Named> all = NameAll(document);
	const auto found = std::ranges::find(all, name, &Named::name);
	const std::string_view refused = found == all.end()             ? "is no element of the document"
	                                 : !found->visible              ? "is hidden"
	                                 : found->pPressed == nullptr   ? "does nothing when it is pressed"
	                                 : IsDisabled(*found->pPressed) ? "is disabled"
	                                                                : "";
	if (!refused.empty())
		throw std::invalid_argument{std::format("'{}' {}", name, refused)};

	// Before the click, which may close the document.
	ElementInfo pressed = Describe(*found);
	found->pElement->Click();
	return pressed;
}
} // namespace Jettison::Ui::Detail
