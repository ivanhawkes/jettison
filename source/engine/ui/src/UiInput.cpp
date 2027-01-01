#include <jettison/ui/UiSystem.h>

#include <RmlUi/Core.h>

#include <algorithm>
#include <array>
#include <optional>
#include <ranges>
#include <utility>
#include <vector>

#include "UiState.h"

// The window's input and the keyboard, among the frame's documents and the mods' under them.
namespace Jettison::Ui
{
namespace
{
constexpr std::array<std::pair<Rml::Input::KeyIdentifier, Rml::PropertyId>, 4> kArrows{{
    {Rml::Input::KI_UP, Rml::PropertyId::NavUp},
    {Rml::Input::KI_DOWN, Rml::PropertyId::NavDown},
    {Rml::Input::KI_LEFT, Rml::PropertyId::NavLeft},
    {Rml::Input::KI_RIGHT, Rml::PropertyId::NavRight},
}};


// The context's root is hovered when no document is under the mouse.
bool IsHovered(const Detail::Surface &surface)
{
	const Rml::Element *pHover = surface.pContext->GetHoverElement();
	return pHover != nullptr && pHover != surface.pContext->GetRootElement();
}


Detail::Surface *Hovered(Detail::UiState &state)
{
	const std::vector<Detail::Surface *> surfaces = state.OverFrame();
	const auto found =
	    std::ranges::find_if(surfaces, [](const Detail::Surface *pEach) { return IsHovered(*pEach); });
	return found != surfaces.end() ? *found : nullptr;
}


// The arrows move from any element of a mod's, in a table with a field over it say, whose stylesheet
// does not say where they go.
void LetArrowsMove(const Detail::Surface &surface, Rml::Input::KeyIdentifier key)
{
	const auto arrow =
	    std::ranges::find(kArrows, key, &std::pair<Rml::Input::KeyIdentifier, Rml::PropertyId>::first);
	Rml::Element *pFocus = surface.pContext->GetFocusElement();
	if (arrow == kArrows.end() || pFocus == nullptr || pFocus == surface.pContext->GetRootElement() ||
	    pFocus->GetLocalProperty(arrow->second) != nullptr)
		return;
	pFocus->SetProperty(arrow->second, Rml::Property{Rml::Style::Nav::Auto});
}


void Extend(std::optional<FrameBox> &bounds, const Rml::Element &element)
{
	const FrameBox box = Detail::BoxOf(element);
	if (box.width <= 0.0f || box.height <= 0.0f)
		return;
	if (!bounds)
	{
		bounds = box;
		return;
	}
	const float right = std::max(bounds->left + bounds->width, box.left + box.width);
	const float bottom = std::max(bounds->top + bounds->height, box.top + box.height);
	bounds->left = std::min(bounds->left, box.left);
	bounds->top = std::min(bounds->top, box.top);
	bounds->width = right - bounds->left;
	bounds->height = bottom - bounds->top;
}


void AddBounds(std::optional<FrameBox> &bounds, Rml::Element &element)
{
	if (!element.IsVisible())
		return;
	if (element.GetComputedValues().pointer_events() != Rml::Style::PointerEvents::None)
		return Extend(bounds, element);
	for (int child = 0; child < element.GetNumChildren(); ++child)
		AddBounds(bounds, *element.GetChild(child));
}
} // namespace


std::vector<Detail::Surface *> Detail::UiState::OverFrame()
{
	std::vector<Surface *> surfaces{&frame};
	for (Mod *pMod : std::ranges::reverse_view(order))
		surfaces.push_back(&pMod->surface);
	surfaces.push_back(&behind);
	return surfaces;
}


std::vector<Detail::Surface *> Detail::UiState::Drawn()
{
	std::vector<Surface *> surfaces = OverFrame();
	for (const std::unique_ptr<Mod> &pMod : mods)
		surfaces.insert(surfaces.end() - 1, &pMod->panels);
	return surfaces;
}


void Detail::UiState::GiveKeyboard(Surface *pSurface)
{
	if (pSurface == nullptr && pKeyboard == nullptr)
		return;

	// A field of the one before shows no cursor while another has the keys.
	if (pSurface != pKeyboard)
	{
		Surface &before = pKeyboard != nullptr ? *pKeyboard : frame;
		const Acting acting{*this, before};
		if (Rml::Element *pFocus = before.pContext->GetFocusElement())
			pFocus->Blur();
		for (DocumentSlot &slot : documents)
			slot.given = false;
	}
	pKeyboard = pSurface;
	++keyboardPasses;
}


void Detail::UiState::MarkGiven(const Rml::ElementDocument *pDocument)
{
	const auto slot = std::ranges::find(documents, pDocument, &DocumentSlot::pDocument);
	if (slot != documents.end())
		slot->given = true;
}


bool Detail::UiState::IsWithoutKeyboard(const Surface &surface)
{
	const std::vector<Surface *> surfaces = OverFrame();
	return &surface != (pKeyboard != nullptr ? pKeyboard : &frame) &&
	       std::ranges::find(surfaces, &surface) != surfaces.end();
}


Detail::Surface *Detail::UiState::Captor() const
{
	const auto held =
	    std::ranges::find_if(pressed, [](const auto &each) { return each.second != nullptr; });
	return held != pressed.end() ? held->second : nullptr;
}


void Detail::UiState::BringForward(const Surface &surface)
{
	const auto found =
	    std::ranges::find_if(order, [&](const Mod *pMod) { return &pMod->surface == &surface; });
	if (found != order.end())
		std::rotate(found, found + 1, order.end());
}


void Detail::UiState::CheckKeyboard()
{
	if (pKeyboard == nullptr)
		return;
	const auto isGiven = [this](const Rml::ElementDocument *pDocument)
	{
		const auto slot = std::ranges::find(documents, pDocument, &DocumentSlot::pDocument);
		return slot != documents.end() && slot->given && pDocument->IsVisible();
	};
	Rml::Context &context = *pKeyboard->pContext;
	Rml::ElementDocument *pFront = nullptr;
	for (int index = 0; index < context.GetNumDocuments(); ++index)
		if (isGiven(context.GetDocument(index)))
			pFront = context.GetDocument(index);
	if (pFront == nullptr)
		return GiveKeyboard(nullptr);

	// As one closes RmlUi gives the focus to the one that had it before, which may be one that waits.
	const Rml::Element *pFocus = context.GetFocusElement();
	if (pFocus != nullptr && pFocus->GetOwnerDocument() != nullptr &&
	    isGiven(pFocus->GetOwnerDocument()))
		return;
	const Acting acting{*this, *pKeyboard};
	pFront->GetFocusLeafNode()->Focus();
}


void UiSystem::MouseMove(int x, int y, int modifiers)
{
	// The one under the mouse has it, or the one with the press, and it leaves the others.
	const Detail::Surface *pCaptor = m_pState->Captor();
	bool taken = false;
	for (Detail::Surface *pSurface : m_pState->OverFrame())
	{
		const Detail::Acting acting{*m_pState, *pSurface};
		const bool others = pCaptor != nullptr && pCaptor != pSurface;
		if (taken || others)
		{
			pSurface->pContext->ProcessMouseLeave();
			continue;
		}
		pSurface->pContext->ProcessMouseMove(x, y, modifiers);
		taken = IsHovered(*pSurface);
	}
}


void UiSystem::MouseLeave()
{
	for (Detail::Surface *pSurface : m_pState->OverFrame())
	{
		const Detail::Acting acting{*m_pState, *pSurface};
		pSurface->pContext->ProcessMouseLeave();
	}
}


void UiSystem::MouseButton(int button, bool pressed, int modifiers)
{
	const Detail::ByPlayer byPlayer{*m_pState};
	Detail::Surface *pHovered = Hovered(*m_pState);
	Detail::Surface &surface = pHovered != nullptr ? *pHovered : m_pState->frame;
	if (!pressed)
	{
		// RmlUi clicks what a press before armed, so a release never goes where its press did not.
		const auto press = m_pState->pressed.extract(button);
		Detail::Surface &released = press.empty()               ? surface
		                            : press.mapped() != nullptr ? *press.mapped()
		                                                        : m_pState->frame;
		const Detail::Acting acting{*m_pState, released};
		released.pContext->ProcessMouseButtonUp(button, modifiers);
		return;
	}
	m_pState->pressed.insert_or_assign(button, pHovered);
	m_pState->BringForward(surface);
	const Rml::ElementDocument *pPressed =
	    pHovered != nullptr ? pHovered->pContext->GetHoverElement()->GetOwnerDocument() : nullptr;
	{
		const Detail::Acting acting{*m_pState, surface};
		surface.pContext->ProcessMouseButtonDown(button, modifiers);
	}
	Detail::Surface *pKeyboard = surface.pReach != nullptr ? &surface : nullptr;
	if (pKeyboard != m_pState->pKeyboard)
		m_pState->GiveKeyboard(pKeyboard);
	if (pKeyboard != nullptr)
		m_pState->MarkGiven(pPressed);
}


void UiSystem::MouseWheel(float down, int modifiers)
{
	Detail::Surface *pHovered = Hovered(*m_pState);
	Detail::Surface &surface = pHovered != nullptr ? *pHovered : m_pState->frame;
	const Detail::Acting acting{*m_pState, surface};
	surface.pContext->ProcessMouseWheel(down, modifiers);
}


void UiSystem::Key(Rml::Input::KeyIdentifier key, bool pressed, int modifiers)
{
	Detail::Surface &surface = m_pState->pKeyboard != nullptr ? *m_pState->pKeyboard : m_pState->frame;
	const Detail::Acting acting{*m_pState, surface};
	const Detail::ByPlayer byPlayer{*m_pState};
	if (&surface != &m_pState->frame)
		LetArrowsMove(surface, key);
	if (pressed)
		surface.pContext->ProcessKeyDown(key, modifiers);
	else
		surface.pContext->ProcessKeyUp(key, modifiers);
}


void UiSystem::Text(char32_t character)
{
	if (!WantsKeyboard())
		return;
	Detail::Surface &surface = m_pState->pKeyboard != nullptr ? *m_pState->pKeyboard : m_pState->frame;
	const Detail::Acting acting{*m_pState, surface};
	const Detail::ByPlayer byPlayer{*m_pState};
	surface.pContext->ProcessTextInput(static_cast<Rml::Character>(character));
}


bool UiSystem::WantsMouse() const
{
	return Hovered(*m_pState) != nullptr;
}


bool UiSystem::TakeKeyboard(DocumentHandle document)
{
	const std::vector<DocumentHandle> documents = ModDocuments();
	const auto found = document.IsNull() ? documents.begin() : std::ranges::find(documents, document);
	if (found == documents.end())
		return false;
	Rml::ElementDocument &front = *m_pState->Find(*found);
	Detail::Surface &surface = m_pState->SurfaceOf(front.GetContext());
	m_pState->GiveKeyboard(&surface);
	m_pState->MarkGiven(&front);
	m_pState->BringForward(surface);
	const Detail::Acting acting{*m_pState, surface};
	front.PullToFront();
	front.Show(Rml::ModalFlag::Keep, Rml::FocusFlag::Auto);
	return true;
}


void UiSystem::ReturnKeyboard()
{
	m_pState->GiveKeyboard(nullptr);
}


bool UiSystem::ModHasKeyboard() const
{
	return m_pState->pKeyboard != nullptr;
}


std::uint64_t UiSystem::KeyboardPasses() const
{
	return m_pState->keyboardPasses;
}


std::vector<DocumentHandle> UiSystem::ModDocuments() const
{
	// RmlUi's documents are as they are drawn, the front one last.
	std::vector<DocumentHandle> shown;
	for (const Detail::Mod *pMod : std::ranges::reverse_view(m_pState->order))
	{
		Rml::Context &context = *pMod->surface.pContext;
		for (int index = context.GetNumDocuments() - 1; index >= 0; --index)
		{
			const Rml::ElementDocument *pDocument = context.GetDocument(index);
			const auto slot =
			    std::ranges::find(m_pState->documents, pDocument, &Detail::DocumentSlot::pDocument);
			if (slot != m_pState->documents.end() && pDocument->IsVisible())
				shown.push_back(
				    {static_cast<std::uint32_t>(slot - m_pState->documents.begin()), slot->generation});
		}
	}
	return shown;
}


std::optional<FrameBox> UiSystem::Bounds(DocumentHandle document) const
{
	std::optional<FrameBox> bounds;
	if (Rml::ElementDocument *pDocument = m_pState->Find(document))
		AddBounds(bounds, *pDocument);
	return bounds;
}
} // namespace Jettison::Ui
