#include "ViewList.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <format>
#include <iterator>
#include <stdexcept>
#include <utility>

#include <jettison/core/Config.h>
#include <jettison/core/Text.h>

namespace Jettison::App
{
namespace
{
constexpr char kNameSeparator = ',';
constexpr char kSetSeparator = ';';
constexpr char kSetNameEnd = '=';

// The console's words, which no view or overlay may be named by.
constexpr std::array<std::string_view, 5> kWords{"off", "next", "set", "key", "mark"};

const Render::DebugViewInfo *FindPainted(std::string_view name)
{
	const auto found = std::ranges::find(Render::kDebugViews, name, &Render::DebugViewInfo::name);
	return found == Render::kDebugViews.end() ? nullptr : &*found;
}


bool Named(std::span<const ViewOverlay> overlays, std::string_view name)
{
	return std::ranges::find(overlays, name, &ViewOverlay::name) != overlays.end();
}


std::invalid_argument Refused(std::string_view name, std::string_view why)
{
	return std::invalid_argument{std::format("'{}' cannot be shown: {}", name, why)};
}


void Takes(std::span<const std::string> arguments, std::size_t count, std::string_view what)
{
	if (arguments.size() != count)
		throw std::invalid_argument{std::format("{} takes {}", arguments[0], what)};
}


float ParseAmount(const std::string &text)
{
	const std::optional<float> value = Core::ParseNumber<float>(text);
	if (!value)
		throw std::invalid_argument{std::format("'{}' is not a number", text)};
	return *value;
}


bool ParseOn(const std::string &text)
{
	const std::optional<bool> on = Core::ParseSwitch(text);
	if (!on)
		throw std::invalid_argument{"takes on or off"};
	return *on;
}
} // namespace


std::vector<std::string> SplitNames(std::string_view text)
{
	std::vector<std::string> names;
	while (!text.empty())
	{
		const std::size_t end = std::min(text.find(kNameSeparator), text.size());
		if (end != 0)
			names.emplace_back(text.substr(0, end));
		text.remove_prefix(std::min(end + 1, text.size()));
	}
	return names;
}


std::string JoinNames(std::span<const std::string> names)
{
	std::string text;
	for (const std::string &name : names)
	{
		if (!text.empty())
			text += kNameSeparator;
		text += name;
	}
	return text;
}


ViewList::ViewList(Missing missing) : m_missing{std::move(missing)}
{
}


void ViewList::AddOverlay(ViewOverlay overlay)
{
	const auto ofName = [](char letter)
	{ return (letter >= 'a' && letter <= 'z') || (letter >= '0' && letter <= '9') || letter == '-'; };
	if (overlay.name.empty() || !std::ranges::all_of(overlay.name, ofName))
		throw std::invalid_argument{std::format(
		    "'{}' is no overlay's name: lower-case letters, digits and hyphens", overlay.name)};
	if (FindPainted(overlay.name) != nullptr || Named(m_overlays, overlay.name) ||
	    std::ranges::find(kWords, overlay.name) != kWords.end())
		throw std::invalid_argument{std::format("The overlay name '{}' is taken", overlay.name)};
	m_overlays.push_back(std::move(overlay));
	m_on.push_back(false);
}


ViewOverlay &ViewList::Overlay(std::string_view name)
{
	const auto found = std::ranges::find(m_overlays, name, &ViewOverlay::name);
	if (found == m_overlays.end())
		throw std::invalid_argument{
		    std::format("there is no view or overlay '{}': view alone lists them", name)};
	return *found;
}


bool ViewList::OverlayOn(std::string_view name) const
{
	const auto found = std::ranges::find(m_overlays, name, &ViewOverlay::name);
	return found != m_overlays.end() && m_on[static_cast<std::size_t>(found - m_overlays.begin())];
}


void ViewList::Paint(std::string_view name)
{
	const Render::DebugViewInfo *pView = FindPainted(name);
	if (pView == nullptr)
		throw std::invalid_argument{std::format("there is no view '{}'", name)};
	if (const std::string why = WhyNot(*pView); !why.empty())
		throw Refused(name, why);
	m_painted = pView->view;
}


void ViewList::TurnOverlay(std::string_view name, bool on)
{
	const ViewOverlay &overlay = Overlay(name);
	if (const std::string why = on ? WhyNot(overlay) : std::string{}; !why.empty())
		throw Refused(name, why);
	m_on[static_cast<std::size_t>(&overlay - m_overlays.data())] = on;
}


void ViewList::Set(std::string_view overlay, std::string_view setting, float value)
{
	std::vector<ViewSetting> &settings = Overlay(overlay).settings;
	const auto found = std::ranges::find(settings, setting, &ViewSetting::name);
	if (found == settings.end())
		throw std::invalid_argument{std::format("'{}' has no setting '{}'", overlay, setting)};
	if (!(value >= found->least && value <= found->most))
		throw std::invalid_argument{
		    std::format("'{}' of '{}' is from {} to {}", setting, overlay, found->least, found->most)};
	found->value = value;
}


void ViewList::SetMark(std::string_view view, const Render::CostMark &mark)
{
	const Render::DebugViewInfo *pView = FindPainted(view);
	if (pView == nullptr || pView->pMark == nullptr)
		throw std::invalid_argument{std::format("'{}' is no view that is held against a mark", view)};
	if (!(mark.right > 0.0f) || !std::isfinite(mark.right) || !(mark.span > 1.0f) ||
	    !std::isfinite(mark.span))
		throw std::invalid_argument{"a mark is over 0, and far too much is over 1 times it"};
	marks.*pView->pMark = mark;
}


void ViewList::Show(std::string_view name)
{
	if (FindPainted(name) != nullptr)
		Paint(name);
	else
		TurnOverlay(name, true);
}


void ViewList::AllOff()
{
	m_painted = Render::DebugView::Shaded;
	m_on.assign(m_on.size(), false);
	m_stepped.reset();
}


void ViewList::StepPainted(bool forwards)
{
	constexpr std::size_t kViews = Render::kDebugViews.size();
	auto index = static_cast<std::size_t>(&Render::InfoOf(m_painted) - Render::kDebugViews.data());
	do
		index = (index + (forwards ? 1 : kViews - 1)) % kViews;
	while (!WhyNot(Render::kDebugViews[index]).empty());
	m_painted = Render::kDebugViews[index].view;
}


void ViewList::Step()
{
	std::size_t next = 0;
	if (m_stepped)
	{
		m_on[*m_stepped] = false;
		next = *m_stepped + 1;
		m_stepped.reset();
	}
	else
	{
		StepPainted(true);
		if (m_painted != Render::DebugView::Shaded)
			return;
	}
	for (; next < m_overlays.size(); ++next)
		if (!m_on[next] && WhyNot(m_overlays[next]).empty())
		{
			m_painted = Render::DebugView::Shaded;
			m_on[next] = true;
			m_stepped = next;
			return;
		}
}


std::string ViewList::WhyNot(const Render::DebugViewInfo &view) const
{
	return m_missing ? m_missing(view) : std::string{};
}


std::string ViewList::WhyNot(const ViewOverlay &overlay)
{
	return overlay.missing ? overlay.missing() : std::string{};
}


std::vector<std::string> ViewList::On() const
{
	std::vector<std::string> names;
	if (m_painted != Render::DebugView::Shaded)
		names.emplace_back(Render::InfoOf(m_painted).name);
	for (std::size_t index = 0; index < m_overlays.size(); ++index)
		if (m_on[index])
			names.push_back(m_overlays[index].name);
	return names;
}


void ViewList::KeepSet(std::string_view name)
{
	if (!Core::Config::IsKeySegment(name))
		throw std::invalid_argument{
		    std::format("'{}' is no name for a set: letters, digits and underscores", name)};
	m_sets.insert_or_assign(std::string{name}, On());
}


std::vector<std::string> ViewList::UseSet(std::string_view name)
{
	const auto found = m_sets.find(name);
	if (found == m_sets.end())
		throw std::invalid_argument{std::format("there is no set '{}'", name)};
	AllOff();
	std::vector<std::string> left;
	for (const std::string &view : found->second)
		try
		{
			Show(view);
		}
		catch (const std::invalid_argument &why)
		{
			left.emplace_back(why.what());
		}
	return left;
}


void ViewList::ForgetSet(std::string_view name)
{
	const auto found = m_sets.find(name);
	if (found == m_sets.end())
		throw std::invalid_argument{std::format("there is no set '{}'", name)};
	m_sets.erase(found);
}


std::string ViewList::SetsText() const
{
	std::string text;
	for (const auto &[name, views] : m_sets)
	{
		if (!text.empty())
			text += kSetSeparator;
		text += name + kSetNameEnd + JoinNames(views);
	}
	return text;
}


void ViewList::ReadSets(std::string_view text)
{
	m_sets.clear();
	while (!text.empty())
	{
		const std::size_t end = std::min(text.find(kSetSeparator), text.size());
		const std::string_view set = text.substr(0, end);
		if (const std::size_t name = set.find(kSetNameEnd);
		    name != std::string_view::npos && Core::Config::IsKeySegment(set.substr(0, name)))
			m_sets.insert_or_assign(std::string{set.substr(0, name)}, SplitNames(set.substr(name + 1)));
		text.remove_prefix(std::min(end + 1, text.size()));
	}
}


std::vector<std::string> ViewList::Command(std::span<const std::string> arguments)
{
	std::vector<std::string> lines;
	if (arguments.empty())
	{
		const auto say =
		    [&](std::string_view name, std::string_view title, bool on, const std::string &why)
		{
			lines.push_back(
			    std::format(
			        "{} {}: {}{}", on ? "[on] " : "[  ] ", name, title,
			        why.empty() ? "" : std::format(" (not in this run: {})", why)));
		};
		for (const Render::DebugViewInfo &view : Render::kDebugViews)
		{
			say(view.name, view.title, view.view == m_painted, WhyNot(view));
			if (view.pMark != nullptr)
				lines.push_back(
				    std::format(
				        "       mark {} {:g} {:g}: {}, and how many times that is far too much",
				        view.name, (marks.*view.pMark).right, (marks.*view.pMark).span, view.unit));
		}
		for (std::size_t index = 0; index < m_overlays.size(); ++index)
		{
			const ViewOverlay &overlay = m_overlays[index];
			say(overlay.name, overlay.title, m_on[index], WhyNot(overlay));
			for (const ViewSetting &setting : overlay.settings)
				lines.push_back(
				    std::format(
				        "       set {} {} {:g}: {}", overlay.name, setting.name, setting.value,
				        setting.title));
		}
		return lines;
	}
	const std::string &word = arguments[0];
	if (word == "off")
	{
		Takes(arguments, 1, "nothing");
		AllOff();
	}
	else if (word == "next")
	{
		Takes(arguments, 1, "nothing");
		Step();
	}
	else if (word == "set")
	{
		Takes(arguments, 4, "an overlay, its setting and a number");
		Set(arguments[1], arguments[2], ParseAmount(arguments[3]));
	}
	else if (word == "mark")
	{
		Takes(arguments, 4, "a view of cost, what is right, and how many times that is far too much");
		SetMark(arguments[1], {ParseAmount(arguments[2]), ParseAmount(arguments[3])});
	}
	else if (word == "key")
	{
		Takes(arguments, 2, "on or off");
		showKey = ParseOn(arguments[1]);
	}
	else if (arguments.size() == 1)
		Show(word);
	else
	{
		Takes(arguments, 2, "on or off");
		const bool on = ParseOn(arguments[1]);
		const Render::DebugViewInfo *pPainted = FindPainted(word);
		if (pPainted == nullptr)
			TurnOverlay(word, on);
		else if (on)
			Paint(word);
		else if (pPainted->view == m_painted)
			m_painted = Render::DebugView::Shaded;
	}
	lines.push_back(SayOn());
	return lines;
}


std::vector<std::string> ViewList::SetsCommand(std::span<const std::string> arguments)
{
	std::vector<std::string> lines;
	const std::string word = arguments.empty() ? std::string{} : arguments[0];
	if (word == "keep")
	{
		Takes(arguments, 2, "a name for the set");
		KeepSet(arguments[1]);
	}
	else if (word == "use")
	{
		Takes(arguments, 2, "the name of a set");
		lines = UseSet(arguments[1]);
		lines.push_back(SayOn());
		return lines;
	}
	else if (word == "forget")
	{
		Takes(arguments, 2, "the name of a set");
		ForgetSet(arguments[1]);
	}
	else if (word == "again")
	{
		Takes(arguments, 2, "on or off");
		again = ParseOn(arguments[1]);
	}
	else if (!arguments.empty())
		throw std::invalid_argument{
		    "takes keep, use or forget and a set's name, or again and on or off"};
	for (const auto &[name, views] : m_sets)
		lines.push_back(std::format("{}: {}", name, JoinNames(views)));
	lines.push_back(std::format("the last views again at the next start: {}", again ? "on" : "off"));
	return lines;
}


std::string ViewList::SayOn() const
{
	const std::vector<std::string> names = On();
	return "on: " + (names.empty() ? std::string{"nothing"} : JoinNames(names));
}


void ViewList::Draw(Render::DebugDraw &draw) const
{
	for (std::size_t index = 0; index < m_overlays.size(); ++index)
		if (m_on[index])
			m_overlays[index].draw(draw, m_overlays[index].settings);
}
} // namespace Jettison::App
