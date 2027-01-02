#include <jettison/ui/UiSystem.h>

#include <RmlUi/Core.h>
#include <RmlUi/Debugger.h>

#include <freetype/freetype.h>
#include <ft2build.h>

#include <algorithm>
#include <array>
#include <format>
#include <optional>
#include <ranges>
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
#include <jettison/ui/Amount.h>
#include <jettison/vfs/FileSystem.h>

#include "DocumentElements.h"
#include "Shapes.h"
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
	const Detail::Acting acting{state, state.SurfaceOf(&context)};
	state.fileInterface.TakeMissing();
	state.rules.Forget(path);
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


// The slot's document replaced by the one staged, shown if it was, with the focus if it had it, and as
// far in front as it stood.
void Replace(Detail::UiState &state, Detail::DocumentSlot &slot, Loaded staged)
{
	Rml::Context &context = *slot.pDocument->GetContext();
	const Detail::Surface &surface = state.SurfaceOf(&context);
	const Detail::Acting acting{state, surface};
	const bool shown = slot.pDocument->IsVisible();
	const Rml::Element *pFocus = context.GetFocusElement();
	const bool focused = pFocus != nullptr && pFocus->GetOwnerDocument() == slot.pDocument;
	std::vector<Rml::ElementDocument *> order;
	for (int index = 0; index < context.GetNumDocuments(); ++index)
		if (Rml::ElementDocument *pEach = context.GetDocument(index); pEach != staged.pDocument)
			order.push_back(pEach == slot.pDocument ? staged.pDocument : pEach);

	slot.pDocument->Close();
	slot.pDocument = staged.pDocument;
	slot.missing = std::move(staged.missing);
	if (shown)
		slot.pDocument->Show(
		    Rml::ModalFlag::None, !focused                           ? Rml::FocusFlag::None
		                          : state.IsWithoutKeyboard(surface) ? Rml::FocusFlag::Document
		                                                             : Rml::FocusFlag::Auto);

	// RmlUi brings forward whatever has the focus.
	for (Rml::ElementDocument *pEach : order)
		pEach->PullToFront();
	if (slot.panel)
	{
		slot.panel->measuredIn.reset();
		slot.panel->overridden.clear();
	}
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
	Replace(state, slot, std::move(staged));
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
	slot.panel.reset();
	slot.given = false;
	slot.generation = Core::NextGeneration(slot.generation);
}


// A screen's. The frame's overlay has the mods' documents too (UiSystem::Update).
void LayOut(Detail::UiState &state, Detail::Surface &surface)
{
	const Detail::Acting acting{state, surface};
	surface.pContext->Update();
	surface.overlay.Clear();
	surface.pContext->Render();
}


// The documents of a mod that made more elements than a mod's may are closed, whichever surface they
// are on, before another frame lays them out.
void CloseOverfull(Detail::UiState &state, Detail::Mod &mod)
{
	if (!mod.reach.TakeOverfull())
		return;
	Core::Log(
	    Core::Severity::Error, kUi, "The mod '{}' made more than {} elements at once, and is closed",
	    mod.reach.Name(), Detail::kMaxModElements);
	for (Detail::DocumentSlot &slot : state.documents)
		if (slot.pDocument != nullptr &&
		    state.SurfaceOf(slot.pDocument->GetContext()).pReach == &mod.reach)
		{
			state.MarkDirty(*slot.pDocument);
			slot.pDocument->Close();
			Free(slot);
		}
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
	if (screen == UiSystem::kBehindMods)
		return &behind;
	if (screen.index >= screens.size())
		return nullptr;
	Surface &surface = *screens[screen.index];
	return surface.pContext != nullptr && surface.generation == screen.generation ? &surface : nullptr;
}


Detail::Surface &Detail::UiState::SurfaceOf(const Rml::Context *pContext)
{
	for (const std::unique_ptr<Mod> &pMod : mods)
	{
		if (pMod->surface.pContext == pContext)
			return pMod->surface;
		if (pMod->panels.pContext == pContext)
			return pMod->panels;
	}
	for (const std::unique_ptr<Surface> &pSurface : screens)
		if (pSurface->pContext == pContext)
			return *pSurface;
	return behind.pContext == pContext ? behind : frame;
}


Detail::Mod &Detail::UiState::Get(ModHandle mod)
{
	if (mod.IsNull() || mod.index >= mods.size())
		throw std::logic_error("UiSystem: there is no such mod");
	return *mods[mod.index];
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


void Detail::UiState::MoveWaits()
{
	for (PublishedState *pPublished : published)
		for (const PublishedState::Bound &each : pPublished->values)
			if (each.pDefinitions->TakeWaiting())
				pPublished->Dirty(each.value.name);
	const auto move = [](Surface &surface)
	{
		for (const auto &[name, pModel] : surface.models)
			pModel->MoveWaits();
	};
	move(frame);
	move(behind);
	for (const std::unique_ptr<Surface> &pScreen : screens)
		move(*pScreen);
}


UiSystem::UiSystem(
    const Vfs::FileSystem &files, int width, int height, Resource::ResourceManager *pResources)
{
	if (g_live)
		throw std::logic_error("UiSystem: there is one UI at a time, and one is already made");
	if (pResources)
		Detail::RegisterImageLoader(*pResources);
	m_pState = std::make_unique<Detail::UiState>(files, pResources);
	RegisterAmountTypes();
	Rml::SetSystemInterface(&m_pState->system);
	Rml::SetFileInterface(&m_pState->fileInterface);
	Rml::SetRenderInterface(&m_pState->frame.render);
	if (!Rml::Initialise())
		throw std::runtime_error("UiSystem: RmlUi did not initialise");
	g_live = true;

	// Rml::Shutdown unregisters it, before the state that holds it goes.
	Rml::RegisterPlugin(&m_pState->attributes);
	Rml::Factory::RegisterElementInstancer("key", &m_pState->keyInstancer);
	Rml::Factory::RegisterDataViewInstancer(&m_pState->rules, "rule");
	m_pState->frame.pContext = Rml::CreateContext("main", {width, height});
	m_pState->behind.pContext = Rml::CreateContext("behind", {width, height}, &m_pState->behind.render);
	if (!m_pState->frame.pContext || !m_pState->behind.pContext)
	{
		Rml::Shutdown();
		g_live = false;
		throw std::runtime_error("UiSystem: RmlUi did not make its contexts");
	}
	Detail::AddShapes(*m_pState->frame.pContext);
	Detail::AddShapes(*m_pState->behind.pContext);
}


UiSystem::~UiSystem()
{
	// The documents and the data models go with the context, before the interfaces and the
	// definitions the models read through.
	Rml::Shutdown();
	for (Detail::PublishedState *pPublished : m_pState->published)
		pPublished->attachments.clear();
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
		for (const Detail::Surface *pSurface : {&m_pState->frame, &m_pState->behind})
			pSurface->pContext->ActivateTheme(m_pState->theme, active);
		for (const std::unique_ptr<Detail::Mod> &pMod : m_pState->mods)
			for (const Detail::Surface *pSurface : {&pMod->surface, &pMod->panels})
				pSurface->pContext->ActivateTheme(m_pState->theme, active);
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
	Detail::AddShapes(*surface.pContext);
	if (!m_pState->theme.empty())
		surface.pContext->ActivateTheme(m_pState->theme, true);
	surface.dirty = true;
	return {index, surface.generation};
}


void UiSystem::DestroyScreen(Scene::ScreenHandle screen)
{
	Detail::Surface *pSurface =
	    screen.IsNull() || screen == kBehindMods ? nullptr : m_pState->Find(screen);
	if (pSurface == nullptr)
		return;
	for (Detail::DocumentSlot &slot : m_pState->documents)
		if (slot.pDocument != nullptr && slot.pDocument->GetContext() == pSurface->pContext)
			Free(slot);

	// The models go after the context, whose documents read through them.
	Rml::RemoveContext(std::string{pSurface->pContext->GetName()});
	for (const std::unique_ptr<Detail::Mod> &pMod : m_pState->mods)
		for (const auto &[name, pValues] : pMod->values)
			pValues->State().Detach(*pSurface);
	for (Detail::PublishedState *pPublished : m_pState->published)
		pPublished->Detach(*pSurface);
	pSurface->SetReach(nullptr);
	pSurface->pContext = nullptr;
	pSurface->transforms = false;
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
	if (surface.pReach != nullptr)
		throw std::logic_error(
		    std::format("UiSystem: the screen for the data model '{}' is a mod's", name));
	if (surface.models.contains(key))
		throw std::logic_error(std::format("UiSystem: the data model '{}' is made already", name));
	Rml::DataModelConstructor constructor = surface.pContext->CreateDataModel(key);
	if (!constructor)
		throw std::logic_error(std::format("UiSystem: RmlUi refused the data model '{}'", name));
	surface.NeedTransforms(constructor, m_pState->system.Strings());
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

		// A mod's that no longer loads keeps the one it has: the player's language is not a mod's to
		// say.
		const bool ofMod = m_pState->SurfaceOf(slot.pDocument->GetContext()).pReach != nullptr;
		if (!document.pDocument && !ofMod)
		{
			for (const Loaded &each : staged)
				if (each.pDocument)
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
		{
			Loaded document = std::move(*next++);
			if (document.pDocument)
				Replace(*m_pState, slot, std::move(document));
		}
}


const StringTable &UiSystem::Strings() const
{
	return m_pState->system.Strings();
}


namespace
{
DocumentHandle LoadOnto(Detail::UiState &state, const Detail::Surface &surface, std::string path)
{
	const std::size_t problems = state.system.Problems();
	Loaded loaded = LoadHidden(state, *surface.pContext, path);
	if (!loaded.pDocument)
		throw std::runtime_error(std::format("UiSystem: the document '{}' did not load", path));
	if (state.system.Problems() != problems)
		Core::Log(
		    Core::Severity::Warning, kUi, "'{}' loaded with {} problems, which the log has", path,
		    state.system.Problems() - problems);
	auto slot = std::ranges::find(state.documents, nullptr, &Detail::DocumentSlot::pDocument);
	if (slot == state.documents.end())
		slot = state.documents.insert(slot, Detail::DocumentSlot{});
	slot->pDocument = loaded.pDocument;
	slot->path = std::move(path);
	slot->missing = std::move(loaded.missing);
	return {static_cast<std::uint32_t>(slot - state.documents.begin()), slot->generation};
}


// The screen for the mod's documents, with its values on it.
void TakeScreen(Detail::UiState &state, Detail::Surface &screen, Detail::Mod &mod)
{
	if (screen.pReach == &mod.reach)
		return;
	const bool used = std::ranges::any_of(
	    state.documents, [&](const Detail::DocumentSlot &slot)
	    { return slot.pDocument != nullptr && slot.pDocument->GetContext() == screen.pContext; });
	if (&screen == &state.behind || screen.pReach != nullptr || !screen.models.empty() || used)
		throw std::invalid_argument{std::format(
		    "the screen is not free for the mod '{}': it is the game's or another mod's",
		    mod.reach.Name())};
	screen.SetReach(&mod.reach);
	for (const auto &[name, pValues] : mod.values)
		pValues->State().Attach(screen, state.system.Strings());
	for (Detail::PublishedState *pPublished : state.published)
		pPublished->Attach(screen, state.system.Strings());
}
} // namespace


void Detail::UiState::ReturnScreens()
{
	for (const std::unique_ptr<Surface> &pScreen : screens)
	{
		const bool used = std::ranges::any_of(
		    documents, [&](const DocumentSlot &slot)
		    { return slot.pDocument != nullptr && slot.pDocument->GetContext() == pScreen->pContext; });
		if (pScreen->pReach == nullptr || used)
			continue;

		// The documents closed are RmlUi's until its next update, and read through the models.
		const Acting acting{*this, *pScreen};
		pScreen->pContext->Update();
		for (const std::unique_ptr<Mod> &pMod : mods)
			if (&pMod->reach == pScreen->pReach)
				for (const auto &[name, pValues] : pMod->values)
				{
					pValues->State().Detach(*pScreen);
					pScreen->pContext->RemoveDataModel(name);
				}
		for (PublishedState *pPublished : published)
		{
			pPublished->Detach(*pScreen);
			pScreen->pContext->RemoveDataModel(pPublished->model);
		}
		pScreen->SetReach(nullptr);
		pScreen->dirty = true;
	}
}


DocumentHandle UiSystem::LoadDocument(std::string_view virtualPath, Scene::ScreenHandle screen)
{
	const Detail::Surface &surface = m_pState->Get(screen);
	if (surface.pReach != nullptr)
		throw std::runtime_error(std::format("UiSystem: the screen for '{}' is a mod's", virtualPath));
	return LoadOnto(*m_pState, surface, std::string{virtualPath});
}


ModHandle UiSystem::AddMod(ModFiles mod)
{
	const std::string name = mod.name;
	const auto isIt = [&](const std::unique_ptr<Detail::Mod> &pMod)
	{ return pMod->reach.Name() == name; };
	if (std::ranges::any_of(m_pState->mods, isIt))
		throw std::invalid_argument{std::format("there is a mod '{}' with screens already", name)};
	auto pMod = std::make_unique<Detail::Mod>(
	    m_pState->files, std::move(mod), m_pState->frame.overlay, m_pState->pResources);
	Rml::Context &frame = *m_pState->frame.pContext;
	for (const auto &[pSurface, context] :
	     {std::pair{&pMod->surface, "mod "}, std::pair{&pMod->panels, "panels "}})
	{
		pSurface->pContext =
		    Rml::CreateContext(context + name, frame.GetDimensions(), &pSurface->render);
		if (pSurface->pContext == nullptr)
			throw std::runtime_error("UiSystem: RmlUi did not make a mod's context");
		Detail::AddShapes(*pSurface->pContext);
		pSurface->pContext->SetDensityIndependentPixelRatio(frame.GetDensityIndependentPixelRatio());
		if (!m_pState->theme.empty())
			pSurface->pContext->ActivateTheme(m_pState->theme, true);
	}
	for (Detail::PublishedState *pPublished : m_pState->published)
		for (Detail::Surface *pSurface : {&pMod->surface, &pMod->panels})
			pPublished->Attach(*pSurface, m_pState->system.Strings());
	m_pState->order.push_back(pMod.get());
	m_pState->mods.push_back(std::move(pMod));
	return {static_cast<std::uint32_t>(m_pState->mods.size() - 1), 1};
}


void UiSystem::Publish(Published &values)
{
	if (m_pState->published.size() > 1 || !m_pState->mods.empty())
		throw std::logic_error(
		    "UiSystem: what the game publishes is given once, before any mod is added");
	m_pState->published.push_back(&values.State());
	values.State().given = true;
}


void UiSystem::Share(std::string_view name, const entt::meta_any &value)
{
	auto &values = m_pState->sharedValues;
	const auto before = values.find(name);
	if (before == values.end())
	{
		const auto made = values.emplace(name, value).first;
		try
		{
			m_pState->shared.BindValue(
			    {made->first, "A mod's", value.type()}, made->second.base().data());
		}
		catch (...)
		{
			values.erase(made);
			throw;
		}
	}
	else if (!value || before->second.type() != value.type())
		throw std::invalid_argument{std::format(
		    "'{}' is shown as a '{}' until the next start, and not as another type", name,
		    before->second.type().name())};
	else
		before->second.assign(value);
	m_pState->shared.Changed(name);
}


void UiSystem::Unshare(std::string_view name)
{
	if (const auto found = m_pState->sharedValues.find(name); found != m_pState->sharedValues.end())
		Share(name, found->second.type().construct());
}


ValueModel &UiSystem::Values(ModHandle mod, std::string_view name)
{
	if (name == kPublishedModel || name == kSharedModel)
		throw std::invalid_argument{std::format(
		    "'{}' is the name of what {}", name,
		    name == kPublishedModel ? "the game publishes" : "the mods publish")};
	Detail::Mod &of = m_pState->Get(mod);
	if (const auto found = of.values.find(name); found != of.values.end())
		return *found->second;
	auto pValues = std::make_unique<Detail::ValueModelState>(std::string{name}, of.reach);
	Detail::UiState *pState = m_pState.get();
	pValues->pathOf = [pState, &of](const Rml::Event &event)
	{
		const Rml::ElementDocument *pDocument = event.GetTargetElement()->GetOwnerDocument();
		const auto slot =
		    std::ranges::find(pState->documents, pDocument, &Detail::DocumentSlot::pDocument);
		return slot != pState->documents.end()
		           ? std::string{of.reach.PathOf(slot->path).value_or(std::string_view{})}
		           : std::string{};
	};
	pValues->byPlayer = [pState] { return pState->byPlayer; };
	pValues->Attach(of.surface, m_pState->system.Strings());
	pValues->Attach(of.panels, m_pState->system.Strings());
	for (const std::unique_ptr<Detail::Surface> &pScreen : m_pState->screens)
		if (pScreen->pReach == &of.reach)
			pValues->Attach(*pScreen, m_pState->system.Strings());
	return *of.values.emplace(std::string{name}, std::make_unique<ValueModel>(std::move(pValues)))
	            .first->second;
}


DocumentHandle UiSystem::OpenDocument(
    ModHandle mod, std::string_view virtualPath, bool takesKeyboard, Scene::ScreenHandle screen)
{
	Detail::Mod &of = m_pState->Get(mod);
	Detail::Surface &surface = screen.IsNull() ? of.surface : m_pState->Get(screen);
	if (!screen.IsNull())
		TakeScreen(*m_pState, surface, of);
	const bool keyboard = takesKeyboard && screen.IsNull();
	const DocumentHandle document = OpenOn(mod, surface, virtualPath, keyboard);
	if (!screen.IsNull())
		return document;
	if (keyboard)
	{
		m_pState->GiveKeyboard(&surface);
		m_pState->MarkGiven(m_pState->Find(document));
	}
	if (keyboard || m_pState->pKeyboard == nullptr)
		m_pState->BringForward(surface);
	return document;
}


DocumentHandle UiSystem::OpenOn(
    ModHandle mod, Detail::Surface &surface, std::string_view virtualPath, bool keyboard)
{
	Detail::Mod &of = m_pState->Get(mod);
	of.reach.StartCounting();
	DocumentHandle document;
	try
	{
		document = LoadOnto(*m_pState, surface, of.reach.Key(virtualPath));
	}
	catch (...)
	{
		m_pState->ReturnScreens();
		throw;
	}
	if (of.reach.IsOverfull())
	{
		CloseOverfull(*m_pState, of);
		m_pState->ReturnScreens();
		throw std::runtime_error(
		    std::format("UiSystem: '{}' is of more elements than a mod's may be", virtualPath));
	}

	Rml::ElementDocument &opened = *m_pState->Find(document);
	{
		const Detail::Acting acting{*m_pState, surface};
		opened.Show(Rml::ModalFlag::None, keyboard ? Rml::FocusFlag::Auto : Rml::FocusFlag::None);
	}
	m_pState->MarkDirty(opened);
	return document;
}


bool UiSystem::IsOpen(DocumentHandle document) const
{
	return m_pState->Find(document) != nullptr;
}


void UiSystem::Show(DocumentHandle document)
{
	if (Rml::ElementDocument *pDocument = m_pState->Find(document))
	{
		if (std::optional<Detail::Panel> &panel = m_pState->documents[document.index].panel)
		{
			panel->shown = true;
			if (panel->place.hidden)
				return;
		}
		const bool appears = !pDocument->IsVisible();
		const Detail::Surface &surface = m_pState->SurfaceOf(pDocument->GetContext());
		const Detail::Acting acting{*m_pState, surface};
		pDocument->Show();
		m_pState->MarkDirty(*pDocument);
		if (appears && &surface == &m_pState->frame)
			m_pState->GiveKeyboard(nullptr);
	}
}


void UiSystem::Hide(DocumentHandle document)
{
	if (Rml::ElementDocument *pDocument = m_pState->Find(document))
	{
		if (std::optional<Detail::Panel> &panel = m_pState->documents[document.index].panel)
			panel->shown = false;
		pDocument->Hide();
		m_pState->MarkDirty(*pDocument);
		m_pState->CheckKeyboard();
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
	m_pState->CheckKeyboard();
	m_pState->ReturnScreens();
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
	Detail::Surface &surface = m_pState->SurfaceOf(shown.GetContext());
	const std::vector<Detail::Surface *> reached = m_pState->OverFrame();
	if (std::ranges::find(reached, &surface) == reached.end())
	{
		const std::vector<Detail::Surface *> drawn = m_pState->Drawn();
		const bool panel = std::ranges::find(drawn, &surface) != drawn.end();
		throw std::invalid_argument{std::format(
		    "'{}' is {}, which no mouse reaches", document,
		    panel ? "a mod's panel" : "on a screen in the world")};
	}
	const Detail::Acting acting{*m_pState, surface};
	const Detail::ByPlayer byPlayer{*m_pState};
	return Detail::PressElement(shown, element);
}


void UiSystem::SetSize(int width, int height, float pixelsPerDp)
{
	for (const Detail::Surface *pSurface : m_pState->Drawn())
	{
		const Detail::Acting acting{*m_pState, *pSurface};
		pSurface->pContext->SetDimensions({width, height});
		pSurface->pContext->SetDensityIndependentPixelRatio(pixelsPerDp);
	}
}


Rml::Context &UiSystem::Context(Scene::ScreenHandle screen)
{
	return *m_pState->Get(screen).pContext;
}


void UiSystem::SetClipboard(Clipboard clipboard)
{
	m_pState->system.SetClipboard(std::move(clipboard));
}


std::string UiSystem::ClipboardText() const
{
	std::string text;
	m_pState->system.GetClipboardText(text);
	return text;
}


void UiSystem::SetClipboardText(const std::string &text)
{
	m_pState->system.SetClipboardText(text);
}


bool UiSystem::WantsKeyboard() const
{
	const Detail::Surface &surface =
	    m_pState->pKeyboard != nullptr ? *m_pState->pKeyboard : m_pState->frame;
	const Rml::Element *pFocus = surface.pContext->GetFocusElement();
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


void UiSystem::SetGameTime(double seconds)
{
	m_pState->system.SetGameTime(seconds);
}


void UiSystem::Update(double presentationSeconds)
{
	m_pState->system.SetTime(presentationSeconds);
	m_pState->MoveWaits();
	m_pState->rules.Revisit([this](Rml::ElementDocument &document) { m_pState->MarkDirty(document); });

	// From the back to the front, into the one overlay.
	m_pState->frame.overlay.Clear();
	for (const std::unique_ptr<Detail::Mod> &pMod : m_pState->mods)
		pMod->reach.StartCounting();
	for (Detail::Surface *pSurface : std::ranges::reverse_view(m_pState->Drawn()))
	{
		pSurface->render.TakeArrived();
		ReadOutdated(*m_pState, *pSurface);
		const Detail::Acting acting{*m_pState, *pSurface};
		pSurface->pContext->Update();
		Detail::HoldPanels(*m_pState, *pSurface);
		pSurface->pContext->Render();
	}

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
		LayOut(*m_pState, screen);
		screen.updateBy = presentationSeconds + screen.pContext->GetNextUpdateDelay();
		if (screen.overlay.DrawList() != before)
			++screen.revision;
	}

	for (const std::unique_ptr<Detail::Mod> &pMod : m_pState->mods)
		CloseOverfull(*m_pState, *pMod);
	m_pState->CheckKeyboard();
	m_pState->ReturnScreens();
	for (const std::string &sound : m_pState->rules.Finish())
		if (m_pState->playSound)
			m_pState->playSound(sound);
}


std::vector<RefusedRule> UiSystem::RefusedRules(ModHandle mod) const
{
	return m_pState->rules.Refused(&m_pState->Get(mod).reach);
}


void UiSystem::SetSounds(std::function<void(const std::string &virtualPath)> play)
{
	m_pState->playSound = std::move(play);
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
	if (pElement && name == "class")
		return pElement->GetClassNames();
	return pElement ? pElement->GetAttribute<Rml::String>(std::string{name}, {}) : std::string{};
}


bool UiSystem::Click(DocumentHandle document, std::string_view id)
{
	Rml::ElementDocument *pDocument = m_pState->Find(document);
	Rml::Element *pElement = pDocument ? pDocument->GetElementById(std::string{id}) : nullptr;
	if (!pElement)
		return false;
	m_pState->MarkDirty(*pDocument);
	const Detail::Acting acting{*m_pState, m_pState->SurfaceOf(pDocument->GetContext())};
	const Detail::ByPlayer byPlayer{*m_pState};
	pElement->Click();
	return true;
}


bool UiSystem::Focus(DocumentHandle document, std::string_view id)
{
	Rml::ElementDocument *pDocument = m_pState->Find(document);
	Rml::Element *pElement = pDocument ? pDocument->GetElementById(std::string{id}) : nullptr;
	if (!pElement || !pElement->IsVisible(true))
		return false;
	if (pElement == pDocument->GetFocusLeafNode())
		return true;
	m_pState->MarkDirty(*pDocument);
	const Detail::Acting acting{*m_pState, m_pState->SurfaceOf(pDocument->GetContext())};
	if (!pElement->Focus(true))
		return false;
	pElement->ScrollIntoView(Rml::ScrollAlignment::Nearest);
	return true;
}


bool UiSystem::HasFocus(DocumentHandle document) const
{
	Rml::ElementDocument *pDocument = m_pState->Find(document);
	const Rml::Element *pLeaf = pDocument ? pDocument->GetFocusLeafNode() : nullptr;
	return pLeaf != nullptr && pLeaf->GetComputedValues().tab_index() == Rml::Style::TabIndex::Auto;
}


std::size_t UiSystem::Problems() const
{
	return m_pState->system.Problems() + m_pState->keys.Problems();
}
} // namespace Jettison::Ui
