#include <jettison/ui/UiSystem.h>

#include <RmlUi/Core.h>
#include <RmlUi/Debugger.h>

#include <freetype/freetype.h>
#include <ft2build.h>

#include <algorithm>
#include <array>
#include <format>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include <jettison/core/Log.h>
#include <jettison/render/FontFile.h>
#include <jettison/render/Overlay.h>
#include <jettison/vfs/FileSystem.h>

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


// The document at the path, hidden, or null for one that does not load. RmlUi hides a document as it
// reads its head, so one with no head would otherwise be shown.
Rml::ElementDocument *LoadHidden(Rml::Context &context, const std::string &path)
{
	Rml::ElementDocument *pDocument = context.LoadDocument(path);
	if (pDocument)
		pDocument->Hide();
	return pDocument;
}


// The slot's document replaced by the one read again, shown if it was.
void Replace(Detail::DocumentSlot &slot, Rml::ElementDocument &document)
{
	const bool shown = slot.pDocument->IsVisible();
	slot.pDocument->Close();
	slot.pDocument = &document;
	if (shown)
		document.Show();
}


// Each image element's source set again as it is, so RmlUi asks for its texture again and lays the
// document out: an image that arrived from the I/O worker takes its size, and its texture
// coordinates (a rect's) are made again from it.
void AskForImagesAgain(Rml::ElementDocument &document)
{
	Rml::ElementList images;
	document.GetElementsByTagName(images, "img");
	for (Rml::Element *pImage : images)
		if (pImage->HasAttribute("src"))
			pImage->SetAttribute("src", pImage->GetAttribute<Rml::String>("src", ""));
}
} // namespace


Rml::ElementDocument *Detail::UiState::Find(DocumentHandle document) const
{
	if (document.index >= documents.size())
		return nullptr;
	const DocumentSlot &slot = documents[document.index];
	return slot.generation == document.generation ? slot.pDocument : nullptr;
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
	Rml::SetRenderInterface(&m_pState->render);
	if (!Rml::Initialise())
		throw std::runtime_error("UiSystem: RmlUi did not initialise");
	g_live = true;

	// Rml::Shutdown unregisters it, before the state that holds it goes.
	Rml::RegisterPlugin(&m_pState->attributes);
	m_pState->pContext = Rml::CreateContext("main", {width, height});
	if (!m_pState->pContext)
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
		const bool font = std::ranges::any_of(
		    kFontExtensions, [&path](std::string_view extension) { return path.ends_with(extension); });
		if (!font || !found || found->mount < firstMount)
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
	if (!m_pState->theme.empty())
		m_pState->pContext->ActivateTheme(m_pState->theme, false);
	m_pState->theme = theme;
	if (!m_pState->theme.empty())
		m_pState->pContext->ActivateTheme(m_pState->theme, true);
}


DataModel &UiSystem::CreateDataModel(std::string_view name)
{
	const std::string key{name};
	if (m_pState->models.contains(key))
		throw std::logic_error(std::format("UiSystem: the data model '{}' is made already", name));
	Rml::DataModelConstructor constructor = m_pState->pContext->CreateDataModel(key);
	if (!constructor)
		throw std::logic_error(std::format("UiSystem: RmlUi refused the data model '{}'", name));
	if (m_pState->models.empty())
		Detail::RegisterTransforms(constructor, m_pState->system.Strings());
	auto pModel =
	    std::make_unique<DataModel>(std::make_unique<Detail::DataModelState>(key, constructor));
	DataModel &model = *pModel;
	m_pState->models.emplace(key, std::move(pModel));
	return model;
}


void UiSystem::SetLanguage(std::string_view language)
{
	StringTable strings;
	strings.Load(m_pState->files, language);

	// Every document is read in the new language before any is replaced, so one that fails leaves
	// them all, and the table, in the old. The table is swapped in place, since the transforms hold it.
	std::swap(m_pState->system.Strings(), strings);
	std::vector<Rml::ElementDocument *> staged;
	for (const Detail::DocumentSlot &slot : m_pState->documents)
	{
		if (slot.pDocument == nullptr)
			continue;
		Rml::ElementDocument *pDocument = LoadHidden(*m_pState->pContext, slot.path);
		if (!pDocument)
		{
			for (Rml::ElementDocument *pStaged : staged)
				pStaged->Close();
			std::swap(m_pState->system.Strings(), strings);
			throw std::runtime_error(
			    std::format("UiSystem: the document '{}' did not load again", slot.path));
		}
		staged.push_back(pDocument);
	}
	auto next = staged.begin();
	for (Detail::DocumentSlot &slot : m_pState->documents)
		if (slot.pDocument != nullptr)
			Replace(slot, **next++);
}


const StringTable &UiSystem::Strings() const
{
	return m_pState->system.Strings();
}


DocumentHandle UiSystem::LoadDocument(std::string_view virtualPath)
{
	const std::size_t problems = m_pState->system.Problems();
	Rml::ElementDocument *pDocument = LoadHidden(*m_pState->pContext, std::string{virtualPath});
	if (!pDocument)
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
			slot.path = virtualPath;
			slot.pDocument = pDocument;
			return {index, slot.generation};
		}
	}
	const Detail::DocumentSlot &slot = m_pState->documents.emplace_back(
	    Detail::DocumentSlot{.pDocument = pDocument, .path = std::string{virtualPath}});
	return {static_cast<std::uint32_t>(m_pState->documents.size() - 1), slot.generation};
}


void UiSystem::Show(DocumentHandle document)
{
	if (Rml::ElementDocument *pDocument = m_pState->Find(document))
		pDocument->Show();
}


void UiSystem::Hide(DocumentHandle document)
{
	if (Rml::ElementDocument *pDocument = m_pState->Find(document))
		pDocument->Hide();
}


void UiSystem::Close(DocumentHandle document)
{
	Rml::ElementDocument *pDocument = m_pState->Find(document);
	if (!pDocument)
		return;
	pDocument->Close();
	Detail::DocumentSlot &slot = m_pState->documents[document.index];
	slot.path.clear();
	slot.pDocument = nullptr;
	slot.generation = Core::NextGeneration(slot.generation);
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
	std::size_t reloaded = 0;
	for (Detail::DocumentSlot &slot : m_pState->documents)
	{
		if (slot.pDocument == nullptr)
			continue;
		if (ReadAgain(*m_pState->pContext, slot))
			++reloaded;
		else
			Core::Log(
			    Core::Severity::Warning, kUi, "'{}' did not load again; the document read before stays",
			    slot.path);
	}
	Core::Log(
	    Core::Severity::Info, kUi, "'{}' changed, and {} documents were read again", changed.front(),
	    reloaded);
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
		Rml::Debugger::Initialise(m_pState->pContext);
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


void UiSystem::SetSize(int width, int height, float pixelsPerDp)
{
	m_pState->pContext->SetDimensions({width, height});
	m_pState->pContext->SetDensityIndependentPixelRatio(pixelsPerDp);
}


Rml::Context &UiSystem::Context()
{
	return *m_pState->pContext;
}


bool UiSystem::WantsMouse() const
{
	const Rml::Element *pHover = m_pState->pContext->GetHoverElement();

	// The context's root is hovered when no document is under the mouse.
	return pHover != nullptr && pHover != m_pState->pContext->GetRootElement();
}


void UiSystem::SetClipboard(Clipboard clipboard)
{
	m_pState->system.SetClipboard(std::move(clipboard));
}


bool UiSystem::WantsKeyboard() const
{
	const Rml::Element *pFocus = m_pState->pContext->GetFocusElement();
	if (pFocus == nullptr)
		return false;
	const Rml::String &tag = pFocus->GetTagName();
	return tag == "input" || tag == "textarea" || tag == "select";
}


void UiSystem::Update(double presentationSeconds)
{
	m_pState->system.SetTime(presentationSeconds);

	// RmlUi keeps the texture and size it was given for a path until it is released.
	const std::vector<std::string> arrived = m_pState->render.TakeArrived();
	for (const std::string &source : arrived)
		Rml::ReleaseTexture(source, &m_pState->render);
	if (!arrived.empty())
		for (const Detail::DocumentSlot &slot : m_pState->documents)
			if (slot.pDocument != nullptr)
				AskForImagesAgain(*slot.pDocument);
	m_pState->pContext->Update();
	m_pState->render.DropUnclaimed();
	m_pState->overlay.Clear();
	m_pState->render.SetDrawing(true);
	m_pState->pContext->Render();
	m_pState->render.SetDrawing(false);
}


const Render::Overlay &UiSystem::Overlay() const
{
	return m_pState->overlay;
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
	pElement->Click();
	return true;
}


std::size_t UiSystem::Problems() const
{
	return m_pState->system.Problems();
}
} // namespace Jettison::Ui
