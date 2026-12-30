#include <jettison/ui/UiSystem.h>

#include <RmlUi/Core.h>
#include <RmlUi/Debugger.h>

#include <freetype/freetype.h>
#include <ft2build.h>

#include <algorithm>
#include <array>
#include <format>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include <jettison/core/Log.h>
#include <jettison/core/Text.h>
#include <jettison/profile/FrameEvents.h>
#include <jettison/render/FontFile.h>
#include <jettison/render/Overlay.h>
#include <jettison/vfs/FileSystem.h>

#include "DocumentElements.h"
#include "UiLog.h"
#include "UiState.h"

namespace Jettison::Ui
{
namespace
{
// RmlUi is one instance a process.
bool g_live = false;

// The files LoadFallbackFonts loads: what RmlUi's FreeType reads.
constexpr std::array<std::string_view, 2> kFontExtensions{".ttf", ".otf"};


bool IsFontPath(std::string_view path)
{
	return std::ranges::any_of(
	    kFontExtensions, [path](std::string_view extension) { return path.ends_with(extension); });
}


// The characters a face maps, read with a FreeType of its own, since RmlUi's font engine answers a
// character no face has with its replacement and says nothing.
std::vector<char32_t> Characters(const std::vector<std::byte> &bytes)
{
	std::vector<char32_t> characters;
	FT_Library library = nullptr;
	if (FT_Init_FreeType(&library) != 0)
		return characters;
	FT_Face face = nullptr;
	const auto *data = reinterpret_cast<const FT_Byte *>(bytes.data());
	if (FT_New_Memory_Face(library, data, static_cast<FT_Long>(bytes.size()), 0, &face) == 0)
	{
		FT_UInt glyph = 0;
		for (FT_ULong character = FT_Get_First_Char(face, &glyph); glyph != 0;
		     character = FT_Get_Next_Char(face, character, &glyph))
			characters.push_back(static_cast<char32_t>(character));
		FT_Done_Face(face);
	}
	FT_Done_FreeType(library);
	return characters;
}


// A document as RmlUi read it, null for one that does not load, and the files it links that did not,
// without which RmlUi gives a document all the same.
struct Loaded
{
	Rml::ElementDocument *pDocument{nullptr};
	std::set<std::string> missing;
};


// The document at the path, hidden. RmlUi hides a document as it reads its head, so one with no head
// would otherwise be shown.
Loaded LoadHidden(Detail::UiState &state, Rml::Context &context, const std::string &path)
{
	const Profile::ScopedEvent event{"documents", path};
	state.fileInterface.TakeMissing();
	Loaded loaded;
	loaded.pDocument = context.LoadDocument(path);
	loaded.missing = state.fileInterface.TakeMissing();
	if (loaded.pDocument)
		loaded.pDocument->Hide();
	return loaded;
}


// The slot's document read again beside it, hidden, for Replace: null for one that does not load, or
// that lacks a stylesheet or a template the slot's has.
Loaded Stage(Detail::UiState &state, const Detail::DocumentSlot &slot)
{
	Loaded staged = LoadHidden(state, *slot.pDocument->GetContext(), slot.path);
	if (staged.pDocument && !std::ranges::includes(slot.missing, staged.missing))
	{
		staged.pDocument->Close();
		staged.pDocument = nullptr;
	}
	return staged;
}


// The slot's document replaced by the one staged, shown if it was.
void Replace(Detail::DocumentSlot &slot, Loaded staged)
{
	const bool shown = slot.pDocument->IsVisible();
	slot.pDocument->Close();
	slot.pDocument = staged.pDocument;
	slot.missing = std::move(staged.missing);
	if (shown)
		slot.pDocument->Show();
}


// The slot's document read again in place, shown if it was. False, logged, and the document as it was,
// for one Stage refuses.
bool ReadAgain(Detail::UiState &state, Detail::DocumentSlot &slot)
{
	Loaded staged = Stage(state, slot);
	if (!staged.pDocument)
	{
		Core::Log(
		    Core::Severity::Warning, kUi, "'{}' did not load again; the document read before stays",
		    slot.path);
		return false;
	}
	Replace(slot, std::move(staged));
	return true;
}


// The surface's documents read again where an image was laid out at another size than it has now.
void ReadOutdated(Detail::UiState &state, Detail::Surface &surface)
{
	const std::vector<std::string> outdated = surface.render.TakeOutdated();
	if (outdated.empty())
		return;
	for (const std::string &source : outdated)
	{
		Core::Log(
		    Core::Severity::Info, kUi,
		    "'{}' changed size as it loaded, and its documents are read again", source);
		Rml::ReleaseTexture(source, &surface.render);
	}
	for (Detail::DocumentSlot &slot : state.documents)
		if (slot.pDocument != nullptr && slot.pDocument->GetContext() == surface.pContext)
			ReadAgain(state, slot);
}


// A slot whose document has gone, for another, and no handle to the one that was.
void Free(Detail::DocumentSlot &slot)
{
	slot.pDocument = nullptr;
	slot.path.clear();
	slot.missing.clear();
	slot.generation = Core::NextGeneration(slot.generation);
}


void LayOut(Detail::Surface &surface)
{
	surface.pContext->Update();
	surface.overlay.Clear();
	surface.pContext->Render();
}


// As UiSystem::ShownDocuments names it.
std::string NameOf(const std::vector<Detail::DocumentSlot> &documents, const Detail::DocumentSlot &slot)
{
	std::size_t place = 1;
	for (const Detail::DocumentSlot &before : documents)
	{
		if (&before == &slot)
			break;
		place += before.path == slot.path ? 1 : 0;
	}
	return place == 1 ? slot.path : std::format("{}#{}", slot.path, place);
}


Rml::ElementDocument &Shown(const std::vector<Detail::DocumentSlot> &documents, std::string_view name)
{
	std::vector<std::string> shown;
	for (const Detail::DocumentSlot &slot : documents)
	{
		if (slot.pDocument == nullptr || !slot.pDocument->IsVisible())
			continue;
		shown.push_back(NameOf(documents, slot));
		if (shown.back() == name)
			return *slot.pDocument;
	}
	throw std::invalid_argument{std::format(
	    "the document '{}' is not shown: {}", name,
	    shown.empty() ? "none is" : "there is " + Core::Join(shown, ", "))};
}
} // namespace


Rml::ElementDocument *Detail::UiState::Find(DocumentHandle document) const
{
	if (document.index >= documents.size())
		return nullptr;
	const DocumentSlot &slot = documents[document.index];
	return slot.generation == document.generation ? slot.pDocument : nullptr;
}


Detail::Surface *Detail::UiState::Find(Scene::ScreenHandle screen)
{
	if (screen.IsNull())
		return &frame;
	if (screen.index >= screens.size())
		return nullptr;
	Surface &surface = *screens[screen.index];
	return surface.pContext != nullptr && surface.generation == screen.generation ? &surface : nullptr;
}


Detail::Surface &Detail::UiState::Get(Scene::ScreenHandle screen)
{
	Surface *pSurface = Find(screen);
	if (pSurface == nullptr)
		throw std::logic_error("UiSystem: the screen is gone");
	return *pSurface;
}


void Detail::UiState::MarkDirty(Rml::ElementDocument &document)
{
	for (const std::unique_ptr<Surface> &pSurface : screens)
		if (pSurface->pContext == document.GetContext())
			pSurface->dirty = true;
}


void Detail::UiState::MarkAllDirty()
{
	for (const std::unique_ptr<Surface> &pSurface : screens)
		pSurface->dirty = true;
}


UiSystem::UiSystem(
    const Vfs::FileSystem &files, int width, int height, Resource::ResourceManager *pResources)
{
	if (g_live)
		throw std::logic_error("UiSystem: there is one UI at a time, and one is already made");
	if (pResources)
		Detail::RegisterImageLoader(*pResources);
	m_pState = std::make_unique<Detail::UiState>(files, pResources);
	Rml::SetSystemInterface(&m_pState->system);
	Rml::SetFileInterface(&m_pState->fileInterface);
	Rml::SetRenderInterface(&m_pState->frame.render);
	if (!Rml::Initialise())
		throw std::runtime_error("UiSystem: RmlUi did not initialise");
	g_live = true;

	// Rml::Shutdown unregisters it, before the state that holds it goes.
	Rml::RegisterPlugin(&m_pState->attributes);
	Rml::Factory::RegisterElementInstancer("key", &m_pState->keyInstancer);
	m_pState->frame.pContext = Rml::CreateContext("main", {width, height});
	if (!m_pState->frame.pContext)
	{
		Rml::Shutdown();
		g_live = false;
		throw std::runtime_error("UiSystem: RmlUi did not make its context");
	}
}


UiSystem::~UiSystem()
{
	// The documents and the data models go with the context, before the interfaces and the
	// definitions the models read through.
	Rml::Shutdown();
	g_live = false;
}


void UiSystem::LoadFont(std::string_view virtualPath, bool fallback)
{
	const std::optional<std::vector<std::byte>> bytes = m_pState->files.Read(virtualPath);
	if (!bytes)
		throw std::runtime_error(std::format("UiSystem: the font '{}' is missing", virtualPath));
	Render::CheckFontFile(*bytes, virtualPath);
	if (!Rml::LoadFontFace(std::string{virtualPath}, fallback))
		throw std::runtime_error(std::format("UiSystem: the font '{}' did not load", virtualPath));
	m_pState->system.Cover(Characters(*bytes));
}


std::size_t UiSystem::LoadFallbackFonts(std::string_view virtualDirectory, std::size_t firstMount)
{
	std::size_t loaded = 0;
	for (const std::string &path : m_pState->files.Enumerate(virtualDirectory))
	{
		const std::optional<Vfs::FileInfo> found = m_pState->files.Find(path);
		if (!IsFontPath(path) || !found || found->mount < firstMount)
			continue;
		LoadFont(path, true);
		++loaded;
	}
	return loaded;
}


void UiSystem::SetTheme(std::string_view theme)
{
	if (theme == m_pState->theme)
		return;
	const auto activate = [this](bool active)
	{
		if (m_pState->theme.empty())
			return;
		m_pState->frame.pContext->ActivateTheme(m_pState->theme, active);
		for (const std::unique_ptr<Detail::Surface> &pSurface : m_pState->screens)
			if (pSurface->pContext != nullptr)
				pSurface->pContext->ActivateTheme(m_pState->theme, active);
	};
	activate(false);
	m_pState->theme = theme;
	activate(true);
	m_pState->MarkAllDirty();
}


Scene::ScreenHandle UiSystem::CreateScreen(int width, int height)
{
	constexpr int kMaxSide = static_cast<int>(Render::kMaxScreenSize);
	if (width < 1 || height < 1 || width > kMaxSide || height > kMaxSide)
		throw std::invalid_argument(
		    std::format(
		        "UiSystem: a screen of {} x {} pixels has a side that is not 1 to {}", width, height,
		        kMaxSide));
	std::vector<std::unique_ptr<Detail::Surface>> &screens = m_pState->screens;
	const auto unused = std::ranges::find_if(
	    screens,
	    [](const std::unique_ptr<Detail::Surface> &pSurface) { return pSurface->pContext == nullptr; });
	const auto index = static_cast<std::uint32_t>(unused - screens.begin());
	if (index == Render::kMaxScreens)
		throw std::runtime_error(
		    std::format("UiSystem: there are {} screens already, the most there can be", index));
	if (index == screens.size())
		screens.push_back(std::make_unique<Detail::Surface>(m_pState->files, m_pState->pResources));
	Detail::Surface &surface = *screens[index];
	surface.pContext =
	    Rml::CreateContext(std::format("screen {}", index), {width, height}, &surface.render);
	if (surface.pContext == nullptr)
		throw std::runtime_error("UiSystem: RmlUi did not make a screen's context");
	if (!m_pState->theme.empty())
		surface.pContext->ActivateTheme(m_pState->theme, true);
	surface.dirty = true;
	return {index, surface.generation};
}


void UiSystem::DestroyScreen(Scene::ScreenHandle screen)
{
	Detail::Surface *pSurface = screen.IsNull() ? nullptr : m_pState->Find(screen);
	if (pSurface == nullptr)
		return;
	for (Detail::DocumentSlot &slot : m_pState->documents)
		if (slot.pDocument != nullptr && slot.pDocument->GetContext() == pSurface->pContext)
			Free(slot);

	// The models go after the context, whose documents read through them.
	Rml::RemoveContext(std::string{pSurface->pContext->GetName()});
	pSurface->pContext = nullptr;
	pSurface->models.clear();
	pSurface->overlay.Clear();
	pSurface->generation = Core::NextGeneration(pSurface->generation);
}


void UiSystem::NameScreen(std::string_view name, Scene::ScreenHandle screen)
{
	m_pState->frame.render.NameScreen(
	    std::string{name}, screen,
	    screen.IsNull() ? Rml::Vector2i{1, 1} : m_pState->Get(screen).pContext->GetDimensions());
}


std::vector<Render::ScreenSource> UiSystem::Screens() const
{
	std::vector<Render::ScreenSource> sources;
	for (std::uint32_t index = 0; index < m_pState->screens.size(); ++index)
	{
		const Detail::Surface &surface = *m_pState->screens[index];
		if (surface.pContext == nullptr)
			continue;
		const Rml::Vector2i size = surface.pContext->GetDimensions();
		sources.push_back(
		    {{index, surface.generation},
		     static_cast<std::uint32_t>(size.x),
		     static_cast<std::uint32_t>(size.y),
		     &surface.overlay,
		     surface.revision});
	}
	return sources;
}


DataModel &UiSystem::CreateDataModel(std::string_view name, Scene::ScreenHandle screen)
{
	Detail::Surface &surface = m_pState->Get(screen);
	const std::string key{name};
	if (surface.models.contains(key))
		throw std::logic_error(std::format("UiSystem: the data model '{}' is made already", name));
	Rml::DataModelConstructor constructor = surface.pContext->CreateDataModel(key);
	if (!constructor)
		throw std::logic_error(std::format("UiSystem: RmlUi refused the data model '{}'", name));
	if (surface.models.empty())
		Detail::RegisterTransforms(constructor, m_pState->system.Strings());
	auto pModel = std::make_unique<DataModel>(
	    std::make_unique<Detail::DataModelState>(key, constructor, surface));
	DataModel &model = *pModel;
	surface.models.emplace(key, std::move(pModel));
	return model;
}


void UiSystem::SetLanguage(std::string_view language)
{
	StringTable strings;
	strings.Load(m_pState->files, language);

	// Every document is read in the new language before any is replaced, so one that fails leaves
	// them all, and the table, in the old. The table is swapped in place, since the transforms hold it.
	std::swap(m_pState->system.Strings(), strings);
	m_pState->MarkAllDirty();
	std::vector<Loaded> staged;
	for (const Detail::DocumentSlot &slot : m_pState->documents)
	{
		if (slot.pDocument == nullptr)
			continue;
		Loaded document = Stage(*m_pState, slot);
		if (!document.pDocument)
		{
			for (const Loaded &each : staged)
				each.pDocument->Close();
			std::swap(m_pState->system.Strings(), strings);
			throw std::runtime_error(
			    std::format("UiSystem: the document '{}' did not load again", slot.path));
		}
		staged.push_back(std::move(document));
	}
	auto next = staged.begin();
	for (Detail::DocumentSlot &slot : m_pState->documents)
		if (slot.pDocument != nullptr)
			Replace(slot, std::move(*next++));
}


const StringTable &UiSystem::Strings() const
{
	return m_pState->system.Strings();
}


DocumentHandle UiSystem::LoadDocument(std::string_view virtualPath, Scene::ScreenHandle screen)
{
	const std::size_t problems = m_pState->system.Problems();
	Loaded loaded = LoadHidden(*m_pState, *m_pState->Get(screen).pContext, std::string{virtualPath});
	if (!loaded.pDocument)
		throw std::runtime_error(std::format("UiSystem: the document '{}' did not load", virtualPath));
	if (m_pState->system.Problems() != problems)
		Core::Log(
		    Core::Severity::Warning, kUi, "'{}' loaded with {} problems, which the log has",
		    virtualPath, m_pState->system.Problems() - problems);
	for (std::uint32_t index = 0; index < m_pState->documents.size(); ++index)
	{
		Detail::DocumentSlot &slot = m_pState->documents[index];
		if (slot.pDocument == nullptr)
		{
			slot.pDocument = loaded.pDocument;
			slot.path = virtualPath;
			slot.missing = std::move(loaded.missing);
			return {index, slot.generation};
		}
	}
	const Detail::DocumentSlot &slot = m_pState->documents.emplace_back(
	    Detail::DocumentSlot{
	        .pDocument = loaded.pDocument,
	        .path = std::string{virtualPath},
	        .missing = std::move(loaded.missing)});
	return {static_cast<std::uint32_t>(m_pState->documents.size() - 1), slot.generation};
}


void UiSystem::Show(DocumentHandle document)
{
	if (Rml::ElementDocument *pDocument = m_pState->Find(document))
	{
		pDocument->Show();
		m_pState->MarkDirty(*pDocument);
	}
}


void UiSystem::Hide(DocumentHandle document)
{
	if (Rml::ElementDocument *pDocument = m_pState->Find(document))
	{
		pDocument->Hide();
		m_pState->MarkDirty(*pDocument);
	}
}


void UiSystem::Close(DocumentHandle document)
{
	Rml::ElementDocument *pDocument = m_pState->Find(document);
	if (!pDocument)
		return;
	m_pState->MarkDirty(*pDocument);
	pDocument->Close();
	Free(m_pState->documents[document.index]);
}


std::size_t UiSystem::ReloadChanged()
{
	// A pack rebuilt on the disk is opened again first, as the resource manager does before it looks.
	m_pState->files.Refresh();
	const std::vector<std::string> changed = m_pState->fileInterface.TakeChanged();
	if (changed.empty())
		return 0;

	// RmlUi keeps each stylesheet and template it has read for the run, by path, and would give a
	// document read again the old one.
	Rml::Factory::ClearStyleSheetCache();
	Rml::Factory::ClearTemplateCache();
	m_pState->MarkAllDirty();
	std::size_t reloaded = 0;
	std::vector<std::string> refused;
	for (Detail::DocumentSlot &slot : m_pState->documents)
	{
		if (slot.pDocument == nullptr)
			continue;
		if (ReadAgain(*m_pState, slot))
			++reloaded;
		else
			refused.push_back(slot.path);
	}
	// Not a font: RmlUi keeps the face it loaded.
	for (const std::string &path : changed)
		if (!IsFontPath(path) && std::ranges::find(refused, path) == refused.end())
			Core::Log(Core::Severity::Debug, Core::kResourceLog, "'{}' reloaded", path);
	return reloaded;
}


void UiSystem::ShowDebugger(bool shown)
{
	if (shown == m_pState->debuggerShown)
		return;
	m_pState->debuggerShown = shown;
	if (shown && !m_pState->debuggerMade)
	{
		// Once: one that fails is logged by RmlUi, which counts as a problem, and the UI goes on
		// without it, SetVisible doing nothing.
		m_pState->debuggerMade = true;
		Rml::Debugger::Initialise(m_pState->frame.pContext);
	}
	Rml::Debugger::SetVisible(shown);
}


bool UiSystem::IsShown(DocumentHandle document) const
{
	const Rml::ElementDocument *pDocument = m_pState->Find(document);
	return pDocument != nullptr && pDocument->IsVisible();
}


std::size_t UiSystem::OpenDocuments() const
{
	std::size_t open = 0;
	for (const Detail::DocumentSlot &slot : m_pState->documents)
		open += slot.pDocument != nullptr ? 1 : 0;
	return open;
}


std::vector<std::string> UiSystem::ShownDocuments() const
{
	std::vector<std::string> shown;
	for (const Detail::DocumentSlot &slot : m_pState->documents)
		if (slot.pDocument != nullptr && slot.pDocument->IsVisible())
			shown.push_back(NameOf(m_pState->documents, slot));
	return shown;
}


std::vector<ElementInfo> UiSystem::Elements(std::string_view document) const
{
	return Detail::TellElements(Shown(m_pState->documents, document));
}


ElementInfo UiSystem::Press(std::string_view document, std::string_view element)
{
	Rml::ElementDocument &shown = Shown(m_pState->documents, document);
	if (shown.GetContext() != m_pState->frame.pContext)
		throw std::invalid_argument{
		    std::format("'{}' is on a screen in the world, which no mouse reaches", document)};
	return Detail::PressElement(shown, element);
}


void UiSystem::SetSize(int width, int height, float pixelsPerDp)
{
	m_pState->frame.pContext->SetDimensions({width, height});
	m_pState->frame.pContext->SetDensityIndependentPixelRatio(pixelsPerDp);
}


Rml::Context &UiSystem::Context()
{
	return *m_pState->frame.pContext;
}


bool UiSystem::WantsMouse() const
{
	const Rml::Element *pHover = m_pState->frame.pContext->GetHoverElement();

	// The context's root is hovered when no document is under the mouse.
	return pHover != nullptr && pHover != m_pState->frame.pContext->GetRootElement();
}


void UiSystem::SetClipboard(Clipboard clipboard)
{
	m_pState->system.SetClipboard(std::move(clipboard));
}


bool UiSystem::WantsKeyboard() const
{
	const Rml::Element *pFocus = m_pState->frame.pContext->GetFocusElement();
	if (pFocus == nullptr)
		return false;
	const Rml::String &tag = pFocus->GetTagName();
	if (tag != "input")
		return tag == "textarea" || tag == "select";

	// A slider, a box to tick or a button takes no text, and has the focus once it is clicked.
	const auto type = pFocus->GetAttribute<Rml::String>("type", "text");
	return type == "text" || type == "password";
}


void UiSystem::SetInput(const Input::InputSystem &input)
{
	m_pState->keys.SetInput(input);
}


std::string UiSystem::KeyName(
    std::string_view action, std::string_view way, std::string_view component) const
{
	return m_pState->keys.Name(action, way, component);
}


void UiSystem::Update(double presentationSeconds)
{
	m_pState->system.SetTime(presentationSeconds);

	m_pState->frame.render.TakeArrived();
	ReadOutdated(*m_pState, m_pState->frame);
	LayOut(m_pState->frame);

	const std::uint64_t keys = m_pState->keys.Revision();
	for (const std::unique_ptr<Detail::Surface> &pSurface : m_pState->screens)
	{
		Detail::Surface &screen = *pSurface;
		if (screen.pContext == nullptr)
			continue;
		const bool arrived = screen.render.TakeArrived();
		ReadOutdated(*m_pState, screen);
		if (!arrived && !screen.dirty && screen.keys == keys && presentationSeconds < screen.updateBy)
			continue;

		// Before the layout, whose events may change what it shows.
		screen.dirty = false;
		screen.keys = keys;
		const Render::OverlayDrawList before = screen.overlay.DrawList();
		LayOut(screen);
		screen.updateBy = presentationSeconds + screen.pContext->GetNextUpdateDelay();
		if (screen.overlay.DrawList() != before)
			++screen.revision;
	}
}


const Render::Overlay &UiSystem::Overlay() const
{
	return m_pState->frame.overlay;
}


std::string UiSystem::ElementText(DocumentHandle document, std::string_view id) const
{
	Rml::ElementDocument *pDocument = m_pState->Find(document);
	Rml::Element *pElement = pDocument ? pDocument->GetElementById(std::string{id}) : nullptr;
	return pElement ? pElement->GetInnerRML() : std::string{};
}


std::string UiSystem::ElementAttribute(
    DocumentHandle document, std::string_view id, std::string_view name) const
{
	Rml::ElementDocument *pDocument = m_pState->Find(document);
	Rml::Element *pElement = pDocument ? pDocument->GetElementById(std::string{id}) : nullptr;
	return pElement ? pElement->GetAttribute<Rml::String>(std::string{name}, {}) : std::string{};
}


bool UiSystem::Click(DocumentHandle document, std::string_view id)
{
	Rml::ElementDocument *pDocument = m_pState->Find(document);
	Rml::Element *pElement = pDocument ? pDocument->GetElementById(std::string{id}) : nullptr;
	if (!pElement)
		return false;
	m_pState->MarkDirty(*pDocument);
	pElement->Click();
	return true;
}


std::size_t UiSystem::Problems() const
{
	return m_pState->system.Problems() + m_pState->keys.Problems();
}
} // namespace Jettison::Ui
