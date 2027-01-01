#include "HudPanels.h"

#include <algorithm>
#include <cmath>
#include <format>
#include <stdexcept>
#include <utility>

#include <jettison/core/Config.h>
#include <jettison/core/Text.h>
#include <jettison/reflect/Reflect.h>

#include <RmlUi/Core/Context.h>

namespace Jettison::App
{
namespace
{
constexpr std::string_view kSettings = "panels.";

// The settings of one panel (Ui::PanelPlace).
constexpr std::string_view kAcross = ".across";
constexpr std::string_view kDown = ".down";
constexpr std::string_view kWidth = ".width";
constexpr std::string_view kHeight = ".height";
constexpr std::string_view kHidden = ".hidden";

// The room a name takes over its panel's outline, in density-independent pixels (ui/arrange.rml).
constexpr float kNameHeight = 22.0f;


// Two numbers of a setting, or none where either is missing or is no number a place can have.
std::optional<glm::vec2> Pair(
    const Core::Config &settings, const std::string &key, std::string_view x, std::string_view y)
{
	const std::optional<double> first = settings.GetNumber(key + std::string{x});
	const std::optional<double> second = settings.GetNumber(key + std::string{y});
	if (!first || !second || !std::isfinite(*first) || !std::isfinite(*second))
		return std::nullopt;
	return glm::vec2{*first, *second};
}


void KeepPair(
    Core::Config &settings, const std::string &key, std::string_view x, std::string_view y,
    const std::optional<glm::vec2> &pair)
{
	if (pair)
	{
		settings.SetNumber(key + std::string{x}, pair->x);
		settings.SetNumber(key + std::string{y}, pair->y);
		return;
	}
	settings.Unset(key + std::string{x});
	settings.Unset(key + std::string{y});
}


glm::vec2 NumbersOf(const std::string &x, const std::string &y)
{
	const std::optional<float> first = Core::ParseNumber<float>(x);
	const std::optional<float> second = Core::ParseNumber<float>(y);
	if (!first || !second || !std::isfinite(*first) || !std::isfinite(*second))
		throw std::invalid_argument{std::format("'{}' and '{}' are not two numbers", x, y)};
	return {*first, *second};
}
} // namespace


void RegisterArrangeScreenTypes()
{
	static const bool registered = []
	{
		Reflect::RegisterType<ArrangedPanel>("Shell.ArrangedPanel")
		    .Field<&ArrangedPanel::name>("name")
		    .Field<&ArrangedPanel::left>("left")
		    .Field<&ArrangedPanel::top>("top")
		    .Field<&ArrangedPanel::width>("width")
		    .Field<&ArrangedPanel::height>("height")
		    .Field<&ArrangedPanel::hidden>("hidden")
		    .Field<&ArrangedPanel::chosen>("chosen")
		    .Field<&ArrangedPanel::nameWithin>("nameWithin");
		Reflect::RegisterType<ArrangeScreen>("Shell.ArrangeScreen")
		    .Field<&ArrangeScreen::panels>("panels");
		return true;
	}();
	(void)registered;
}


HudPanels::HudPanels(Ui::UiSystem &ui, Core::Config &settings, std::function<void()> save)
    : m_ui{ui}, m_settings{settings}, m_save{std::move(save)}, m_model{ui.CreateDataModel("arrange")}
{
	m_model.Bind("screen", &m_screen);
	BindScreen();
}


void HudPanels::BindScreen()
{
	// Each but the last three is of the panel its first argument numbers.
	const auto bind = [this](std::string_view event, auto handler)
	{
		m_model.BindEvent(
		    event,
		    [this, handler](const Rml::VariantList &arguments)
		    {
			    const auto panel =
			        arguments.empty() ? m_panels.size() : arguments[0].Get<std::size_t>();
			    if (panel >= m_panels.size())
				    return;
			    m_chosen = panel;
			    handler(arguments);
		    });
	};
	const auto mouse = [](const Rml::VariantList &arguments, std::size_t from)
	{ return glm::vec2{arguments.at(from).Get<float>(), arguments.at(from + 1).Get<float>()}; };
	bind("choose", [](const Rml::VariantList &) {});
	bind("toggle", [this](const Rml::VariantList &) { ToggleHidden(); });
	bind("put_back", [this](const Rml::VariantList &) { PutBack(); });
	bind(
	    "take",
	    [this, mouse](const Rml::VariantList &arguments)
	    {
		    const std::optional<Ui::PanelInfo> info = m_ui.Panel(m_panels[m_chosen].document);
		    if (!info)
			    return;
		    const bool sizing = arguments.at(1).Get<bool>();
		    const Ui::FrameBox &box = info->box;
		    const glm::vec2 corner{
		        box.left + (sizing ? box.width : 0.0f), box.top + (sizing ? box.height : 0.0f)};
		    m_hold = Hold{.panel = m_chosen, .sizing = sizing, .offset = corner - mouse(arguments, 2)};
	    });
	m_model.BindEvent(
	    "drag",
	    [this, mouse](const Rml::VariantList &arguments)
	    {
		    if (!m_hold || m_hold->panel >= m_panels.size())
			    return;
		    const Entry &entry = m_panels[m_hold->panel];
		    const glm::vec2 corner = mouse(arguments, 0) + m_hold->offset;
		    const std::optional<Ui::PanelInfo> info = m_ui.Panel(entry.document);
		    if (info && m_hold->sizing)
			    SizeTo(entry, corner - glm::vec2{info->box.left, info->box.top});
		    else if (info)
			    MoveTo(entry, corner);
	    });
	m_model.BindEvent("drop", [this](const Rml::VariantList &) { m_hold.reset(); });
	m_model.BindEvent(
	    "put_all_back",
	    [this](const Rml::VariantList &)
	    {
		    for (const Entry &entry : m_panels)
			    Place(entry, {});
	    });
	m_model.BindEvent("done", [this](const Rml::VariantList &) { Arrange(false); });
}


std::string HudPanels::KeyOf(std::string_view path)
{
	std::string key{kSettings};
	for (const char character : path)
	{
		const bool kept = (character >= 'a' && character <= 'z') ||
		                  (character >= 'A' && character <= 'Z') ||
		                  (character >= '0' && character <= '9');
		if (kept)
			key += character;
		else
			key += std::format("_{:02x}", static_cast<unsigned char>(character));
	}
	return key;
}


Ui::PanelPlace HudPanels::Kept(const std::string &key) const
{
	return {
	    .at = Pair(m_settings, key, kAcross, kDown),
	    .size = Pair(m_settings, key, kWidth, kHeight),
	    .hidden = m_settings.GetBool(key + std::string{kHidden}).value_or(false)};
}


void HudPanels::Add(Ui::DocumentHandle document, std::string_view whose)
{
	// A panel first, for its path.
	m_ui.PlacePanel(document, {});
	const std::optional<Ui::PanelInfo> info = m_ui.Panel(document);
	if (!info)
		return;
	m_panels.push_back({document, std::string{whose}, KeyOf(info->path)});
	m_ui.PlacePanel(document, Kept(m_panels.back().key));
}


void HudPanels::Place(const Entry &entry, const Ui::PanelPlace &place)
{
	m_ui.PlacePanel(entry.document, place);
	const std::optional<Ui::PanelInfo> info = m_ui.Panel(entry.document);
	if (!info)
		return;
	KeepPair(m_settings, entry.key, kAcross, kDown, info->place.at);
	KeepPair(m_settings, entry.key, kWidth, kHeight, info->place.size);
	if (info->place.hidden)
		m_settings.Set(entry.key + std::string{kHidden}, "true");
	else
		m_settings.Unset(entry.key + std::string{kHidden});
	m_moved = true;
}


void HudPanels::MoveTo(const Entry &entry, const glm::vec2 &corner)
{
	const std::optional<Ui::PanelInfo> info = m_ui.Panel(entry.document);
	if (!info)
		return;
	Ui::PanelPlace place = info->place;
	place.at = Ui::PlaceIn({corner.x, corner.y, info->box.width, info->box.height}, m_ui.PanelRoom());
	Place(entry, place);
}


void HudPanels::SizeTo(const Entry &entry, const glm::vec2 &size)
{
	const std::optional<Ui::PanelInfo> info = m_ui.Panel(entry.document);
	if (!info)
		return;

	// From its corner to the room's far one at the most, so that it grows from where it stands.
	const Ui::FrameBox room = m_ui.PanelRoom();
	const Ui::FrameBox &box = info->box;
	const float pixelsPerDp = m_ui.Context().GetDensityIndependentPixelRatio();
	const float least = Ui::kLeastPanelSide * pixelsPerDp;
	const auto held = [least](float side, float most) { return std::max(std::min(side, most), least); };
	const glm::vec2 sides{
	    held(size.x, room.left + room.width - box.left),
	    held(size.y, room.top + room.height - box.top)};
	Ui::PanelPlace place = info->place;
	place.size = sides / pixelsPerDp;
	place.at = Ui::PlaceIn({box.left, box.top, sides.x, sides.y}, room);
	Place(entry, place);
}


bool HudPanels::Arranging() const
{
	return m_ui.IsShown(m_document);
}


bool HudPanels::Arrange(bool arranging)
{
	if (arranging == Arranging())
		return true;
	m_hold.reset();
	m_carried = {};
	if (!arranging)
	{
		m_ui.Hide(m_document);
		return true;
	}
	if (!Chosen())
		Choose(1);
	if (!Chosen())
		return false;
	if (!m_ui.IsOpen(m_document))
		m_document = m_ui.LoadDocument(kArrangeDocument);
	m_ui.ReturnKeyboard();
	Fill();
	m_ui.Show(m_document);
	return true;
}


const HudPanels::Entry *HudPanels::Chosen() const
{
	if (m_chosen >= m_panels.size())
		return nullptr;
	const std::optional<Ui::PanelInfo> info = m_ui.Panel(m_panels[m_chosen].document);
	return info && info->shown ? &m_panels[m_chosen] : nullptr;
}


void HudPanels::Choose(int step)
{
	// Past those their owners do not show.
	const std::size_t count = m_panels.size();
	for (std::size_t tried = 0; tried < count; ++tried)
	{
		m_chosen = (m_chosen + count + (step > 0 ? 1 : count - 1)) % count;
		if (Chosen())
			return;
	}
}


glm::vec2 HudPanels::WholePixels(const glm::vec2 &by)
{
	m_carried += by * m_ui.Context().GetDensityIndependentPixelRatio();
	const glm::vec2 whole{std::trunc(m_carried.x), std::trunc(m_carried.y)};
	m_carried -= whole;
	return whole;
}


void HudPanels::Move(const glm::vec2 &by)
{
	const Entry *pEntry = Chosen();
	const glm::vec2 pixels = WholePixels(by);
	if (pEntry == nullptr || pixels == glm::vec2{0.0f})
		return;
	const Ui::FrameBox box = m_ui.Panel(pEntry->document)->box;
	MoveTo(*pEntry, glm::vec2{box.left, box.top} + pixels);
}


void HudPanels::Size(const glm::vec2 &by)
{
	const Entry *pEntry = Chosen();
	const glm::vec2 pixels = WholePixels(by);
	if (pEntry == nullptr || pixels == glm::vec2{0.0f})
		return;
	const Ui::FrameBox box = m_ui.Panel(pEntry->document)->box;
	SizeTo(*pEntry, glm::vec2{box.width, box.height} + pixels);
}


void HudPanels::ToggleHidden()
{
	if (const Entry *pEntry = Chosen())
	{
		Ui::PanelPlace place = m_ui.Panel(pEntry->document)->place;
		place.hidden = !place.hidden;
		Place(*pEntry, place);
	}
}


void HudPanels::PutBack()
{
	if (const Entry *pEntry = Chosen())
		Place(*pEntry, {});
}


std::string HudPanels::NameOf(const Entry &entry, const Ui::PanelInfo &info) const
{
	const std::string &name = info.title.empty() ? info.path : info.title;
	return entry.whose.empty() ? name : std::format("{}: {}", entry.whose, name);
}


void HudPanels::Fill()
{
	const float nameHeight = kNameHeight * m_ui.Context().GetDensityIndependentPixelRatio();
	ArrangeScreen screen;
	for (std::size_t index = 0; index < m_panels.size(); ++index)
	{
		// One its owner does not show has a place among them still, so that the numbers stay the
		// panels'.
		const Ui::PanelInfo info = m_ui.Panel(m_panels[index].document).value();
		ArrangedPanel &panel = screen.panels.emplace_back();
		if (!info.shown)
			continue;
		panel = {
		    .name = NameOf(m_panels[index], info),
		    .left = info.box.left,
		    .top = info.box.top,
		    .width = info.box.width,
		    .height = info.box.height,
		    .hidden = info.place.hidden,
		    .chosen = index == m_chosen,
		    .nameWithin = info.box.top < nameHeight};
	}
	if (screen == m_screen)
		return;
	m_screen = std::move(screen);
	m_model.Changed("screen");
}


void HudPanels::Update()
{
	const Ui::DocumentHandle chosen =
	    m_chosen < m_panels.size() ? m_panels[m_chosen].document : Ui::DocumentHandle{};
	const auto gone = [this](const Entry &entry) { return !m_ui.IsOpen(entry.document); };
	if (std::erase_if(m_panels, gone) > 0)
	{
		m_hold.reset();
		const auto still = std::ranges::find(m_panels, chosen, &Entry::document);
		m_chosen = still != m_panels.end() ? static_cast<std::size_t>(still - m_panels.begin()) : 0;
	}
	if (Arranging())
	{
		if (!Chosen())
			Choose(1);

		// A mod's window the player asked for has the keyboard, and needs the mouse.
		if (!Chosen() || m_ui.ModHasKeyboard())
			Arrange(false);
		else
			Fill();
	}

	// Not at each pixel of a drag.
	m_unsaved = m_unsaved || m_moved;
	if (!std::exchange(m_moved, false) && !m_hold && std::exchange(m_unsaved, false))
		m_save();
}


void HudPanels::Flush()
{
	const bool moved = std::exchange(m_moved, false);
	if (std::exchange(m_unsaved, false) || moved)
		m_save();
}


const HudPanels::Entry &HudPanels::Named(std::string_view path) const
{
	for (const Entry &entry : m_panels)
		if (const std::optional<Ui::PanelInfo> info = m_ui.Panel(entry.document);
		    info && info->path == path)
			return entry;
	throw std::invalid_argument{std::format("there is no panel '{}'", path)};
}


void HudPanels::Command(std::span<const std::string> arguments)
{
	if (arguments.empty())
		return;
	const std::string &way = arguments[0];
	constexpr std::size_t kOfPanel = 2;
	constexpr std::size_t kWithNumbers = 4;
	if (arguments.size() == 1 && (way == "arrange" || way == "done"))
	{
		if (!Arrange(way == "arrange"))
			throw std::invalid_argument{"there is no panel to arrange"};
		return;
	}
	if (arguments.size() == kWithNumbers && (way == "move" || way == "size"))
	{
		const Entry &entry = Named(arguments[1]);
		const glm::vec2 numbers = NumbersOf(arguments[2], arguments[3]);
		Ui::PanelPlace place = m_ui.Panel(entry.document)->place;
		(way == "move" ? place.at : place.size) = numbers;
		Place(entry, place);
		return;
	}
	if (arguments.size() == kOfPanel && (way == "hide" || way == "show" || way == "reset"))
	{
		const Entry &entry = Named(arguments[1]);
		Ui::PanelPlace place = way == "reset" ? Ui::PanelPlace{} : m_ui.Panel(entry.document)->place;
		place.hidden = way == "hide";
		Place(entry, place);
		return;
	}
	throw std::invalid_argument{
	    "takes arrange, done, move or size with a panel and two numbers, or hide, "
	    "show or reset with a panel"};
}


std::vector<std::string> HudPanels::Describe() const
{
	std::vector<std::string> lines;
	for (const Entry &entry : m_panels)
	{
		const std::optional<Ui::PanelInfo> info = m_ui.Panel(entry.document);
		if (!info)
			continue;
		const Ui::FrameBox &box = info->box;
		std::string line = std::format(
		    "{}: {}, {} by {} pixels at {}, {}", info->path, NameOf(entry, *info), box.width,
		    box.height, box.left, box.top);
		if (info->place.at)
			line += std::format(", moved to {:.3f} {:.3f}", info->place.at->x, info->place.at->y);
		if (info->place.size)
			line += std::format(", sized {:.0f} by {:.0f}", info->place.size->x, info->place.size->y);
		if (info->place.hidden)
			line += ", hidden by the player";
		if (!info->shown)
			line += ", not shown now";
		lines.push_back(std::move(line));
	}
	return lines;
}
} // namespace Jettison::App
