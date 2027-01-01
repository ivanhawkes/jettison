#include <jettison/ui/UiSystem.h>

#include <RmlUi/Core.h>

#include <algorithm>
#include <cmath>
#include <optional>
#include <utility>
#include <vector>

#include "UiState.h"

// The panels of the HUD, held where the player has them.
namespace Jettison::Ui
{
namespace
{
// Nearer than this a panel is where it should be: its offset comes back from RmlUi with a rounding.
constexpr float kHeldWithin = 0.01f;


float ShareOf(float from, float length, float roomFrom, float roomLength)
{
	const float beside = roomLength - length;
	return beside > 0.0f ? std::clamp((from - roomFrom) / beside, 0.0f, 1.0f) : 0.0f;
}


void SetPixels(Rml::ElementDocument &document, Rml::PropertyId property, float pixels)
{
	document.SetProperty(property, Rml::Property{pixels, Rml::Unit::PX});
}


void SetSides(Rml::ElementDocument &document, const glm::vec2 &size)
{
	document.SetProperty(Rml::PropertyId::BoxSizing, Rml::Property{Rml::Style::BoxSizing::BorderBox});
	SetPixels(document, Rml::PropertyId::Width, size.x);
	SetPixels(document, Rml::PropertyId::Height, size.y);
}


// As its document has it, but for a size the player gave it, to be measured.
void SetFree(const Detail::DocumentSlot &slot, const FrameBox &room, float pixelsPerDp)
{
	Rml::ElementDocument &document = *slot.pDocument;
	for (const Rml::PropertyId property :
	     {Rml::PropertyId::Left, Rml::PropertyId::Right, Rml::PropertyId::Top, Rml::PropertyId::Bottom,
	      Rml::PropertyId::BoxSizing, Rml::PropertyId::Width, Rml::PropertyId::Height})
		document.RemoveProperty(property);
	if (const std::optional<glm::vec2> &size = slot.panel->place.size)
		SetSides(
		    document, {std::min(size->x * pixelsPerDp, room.width),
		               std::min(size->y * pixelsPerDp, room.height)});
}


// Stood at the box's corner. Its other edges are let go, or one its document holds by the bottom would
// be stretched up to there; but where both edges size it, the far one goes along.
void StandAt(Rml::ElementDocument &document, const Detail::Panel &panel, const FrameBox &box)
{
	// RmlUi places the margin's edge.
	const Rml::Box &edges = document.GetBox();
	const auto margin = [&](Rml::BoxEdge edge) { return edges.GetEdge(Rml::BoxArea::Margin, edge); };
	const Rml::Vector2i frame = document.GetContext()->GetDimensions();
	SetPixels(document, Rml::PropertyId::Left, box.left - margin(Rml::BoxEdge::Left));
	SetPixels(document, Rml::PropertyId::Top, box.top - margin(Rml::BoxEdge::Top));
	const auto far = [&](Rml::PropertyId property, bool spans, float pixels)
	{
		if (spans)
			SetPixels(document, property, pixels);
		else
			document.SetProperty(property, Rml::Property{Rml::Style::Right::Auto});
	};
	far(Rml::PropertyId::Right, panel.spansAcross,
	    static_cast<float>(frame.x) - box.left - box.width - margin(Rml::BoxEdge::Right));
	far(Rml::PropertyId::Bottom, panel.spansDown,
	    static_cast<float>(frame.y) - box.top - box.height - margin(Rml::BoxEdge::Bottom));
}
} // namespace


glm::vec2 PlaceIn(const FrameBox &box, const FrameBox &room)
{
	return {
	    ShareOf(box.left, box.width, room.left, room.width),
	    ShareOf(box.top, box.height, room.top, room.height)};
}


FrameBox BoxAt(const glm::vec2 &at, const glm::vec2 &size, const FrameBox &room)
{
	return {
	    std::round(room.left + at.x * std::max(room.width - size.x, 0.0f)),
	    std::round(room.top + at.y * std::max(room.height - size.y, 0.0f)), size.x, size.y};
}


FrameBox Detail::BoxOf(const Rml::Element &element)
{
	// RmlUi's reads of a laid-out element are not const.
	auto &laidOut = const_cast<Rml::Element &>(element);
	const Rml::Vector2f at = laidOut.GetAbsoluteOffset(Rml::BoxArea::Border);
	const Rml::Vector2f size = laidOut.GetBox().GetSize(Rml::BoxArea::Border);
	return {at.x, at.y, size.x, size.y};
}


void Detail::HoldPanels(UiState &state, Surface &surface)
{
	std::vector<DocumentSlot *> panels;
	for (DocumentSlot &slot : state.documents)
		if (slot.panel && slot.pDocument != nullptr && slot.pDocument->GetContext() == surface.pContext)
			panels.push_back(&slot);
	if (panels.empty())
		return;

	const std::pair within{state.PanelRoom(), surface.pContext->GetDensityIndependentPixelRatio()};
	const auto &[room, pixelsPerDp] = within;
	std::vector<DocumentSlot *> measured;
	for (DocumentSlot *pSlot : panels)
		if (pSlot->panel->measuredIn != within)
		{
			SetFree(*pSlot, room, pixelsPerDp);
			measured.push_back(pSlot);
		}
	if (!measured.empty())
		surface.pContext->Update();
	for (DocumentSlot *pSlot : measured)
	{
		Panel &panel = *pSlot->panel;
		panel.own = PlaceIn(BoxOf(*pSlot->pDocument), room);
		panel.measuredIn = within;
		const auto &style = pSlot->pDocument->GetComputedValues();
		using Edge = Rml::Style::LengthPercentageAuto;
		const auto isSet = [](const Edge &edge) { return edge.type != Edge::Auto; };
		panel.spansAcross = isSet(style.left()) && isSet(style.right());
		panel.spansDown = isSet(style.top()) && isSet(style.bottom());
	}

	// Each frame, since what a panel shows may make it larger.
	bool moved = false;
	for (const DocumentSlot *pSlot : panels)
	{
		Rml::ElementDocument &document = *pSlot->pDocument;
		const FrameBox box = BoxOf(document);
		const glm::vec2 size{std::min(box.width, room.width), std::min(box.height, room.height)};
		if (size.x < box.width || size.y < box.height)
		{
			SetSides(document, size);
			moved = true;
		}
		const FrameBox stands = BoxAt(pSlot->panel->place.at.value_or(pSlot->panel->own), size, room);
		if (std::abs(stands.left - box.left) <= kHeldWithin &&
		    std::abs(stands.top - box.top) <= kHeldWithin)
			continue;
		StandAt(document, *pSlot->panel, stands);
		moved = true;
	}
	if (moved)
		surface.pContext->Update();
}


FrameBox Detail::UiState::PanelRoom() const
{
	const Rml::Vector2i size = frame.pContext->GetDimensions();
	const auto width = static_cast<float>(size.x);
	const auto height = static_cast<float>(size.y);
	return {
	    roomShares.left * width, roomShares.top * height, roomShares.width * width,
	    roomShares.height * height};
}


DocumentHandle UiSystem::OpenPanel(ModHandle mod, std::string_view virtualPath)
{
	return OpenOn(mod, m_pState->Get(mod).panels, virtualPath, false);
}


void UiSystem::PlacePanel(DocumentHandle document, const PanelPlace &place)
{
	Rml::ElementDocument *pDocument = m_pState->Find(document);
	if (pDocument == nullptr)
		return;
	std::optional<Detail::Panel> &panel = m_pState->documents[document.index].panel;
	if (!panel)
		panel.emplace().shown = pDocument->IsVisible();
	PanelPlace held = place;
	if (held.at)
		held.at = {std::clamp(held.at->x, 0.0f, 1.0f), std::clamp(held.at->y, 0.0f, 1.0f)};
	if (held.size)
		held.size = {std::max(held.size->x, kLeastPanelSide), std::max(held.size->y, kLeastPanelSide)};
	if (held.size != panel->place.size)
		panel->measuredIn.reset();
	panel->place = held;
	const bool shown = panel->shown && !held.hidden;
	if (shown == pDocument->IsVisible())
		return;
	const Detail::Acting acting{*m_pState, m_pState->SurfaceOf(pDocument->GetContext())};
	if (shown)
		pDocument->Show(Rml::ModalFlag::None, Rml::FocusFlag::None);
	else
		pDocument->Hide();
}


void UiSystem::SetPanelRoom(const FrameBox &shares)
{
	m_pState->roomShares = shares;
}


FrameBox UiSystem::PanelRoom() const
{
	return m_pState->PanelRoom();
}


std::optional<PanelInfo> UiSystem::Panel(DocumentHandle document) const
{
	const Rml::ElementDocument *pDocument = m_pState->Find(document);
	if (pDocument == nullptr)
		return std::nullopt;
	const Detail::DocumentSlot &slot = m_pState->documents[document.index];
	if (!slot.panel)
		return std::nullopt;
	return PanelInfo{
	    .path = slot.path,
	    .title = pDocument->GetTitle(),
	    .box = Detail::BoxOf(*pDocument),
	    .place = slot.panel->place,
	    .shown = slot.panel->shown};
}
} // namespace Jettison::Ui
