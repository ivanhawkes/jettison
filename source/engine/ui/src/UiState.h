#pragma once

#include <RmlUi/Core/DataModelHandle.h>
#include <RmlUi/Core/DataVariable.h>
#include <RmlUi/Core/ID.h>
#include <RmlUi/Core/Property.h>

#include <entt/entt.hpp>

#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include <jettison/render/Overlay.h>
#include <jettison/ui/DataModel.h>
#include <jettison/ui/PanelPlace.h>
#include <jettison/ui/Published.h>
#include <jettison/ui/UiSystem.h>
#include <jettison/ui/ValueModel.h>

#include "KeyElement.h"
#include "Reach.h"
#include "RmlInterfaces.h"
#include "Rules.h"
#include "ValueModelState.h"

namespace Rml
{
class Context;
class ElementDocument;
} // namespace Rml

namespace Jettison::Ui::Detail
{
// How a type is shown to a document: a leaf as a value, a registered class by its fields, a sequence
// by its elements.
enum class Kind : std::uint8_t
{
	Bool,
	Signed,
	Unsigned,
	Float,
	Double,
	String,
	Enum,
	Class,
	Sequence,
};

// RmlUi's view of one type, read through the reflection tables at the address RmlUi holds.
class ReflectedDefinition;

// The definitions a model's variable uses, one a type, made as it is bound and kept as long as the
// model, since RmlUi holds them by pointer. A variable has its own, which so know of a wait in it.
class Definitions
{
  public:
	// Of values no document may write, where that is asked.
	explicit Definitions(bool readOnly = false);

	~Definitions();

	Definitions(const Definitions &) = delete;

	Definitions &operator=(const Definitions &) = delete;

	bool ReadOnly() const
	{
		return m_readOnly;
	}

	// Throws std::logic_error naming the path for a type that cannot be shown, or that has a field
	// that cannot be.
	Rml::VariableDefinition *For(const entt::meta_type &type, const std::string &path);

	ReflectedDefinition *Reflected(const entt::meta_type &type, const std::string &path);

	// A document has read a wait (Ui::Wait) that runs, so what it read is another next frame.
	void NoteWaiting()
	{
		m_waiting = true;
	}

	bool TakeWaiting()
	{
		return std::exchange(m_waiting, false);
	}

  private:
	std::map<entt::id_type, std::unique_ptr<ReflectedDefinition>> m_definitions;
	bool m_readOnly;
	bool m_waiting{false};
};

struct Surface;

class DataModelState
{
  public:
	DataModelState(std::string name, Rml::DataModelConstructor constructor, Surface &surface)
	    : name{std::move(name)}, constructor{constructor}, handle{constructor.GetModelHandle()},
	      surface{surface}
	{
	}

	std::string name;
	Rml::DataModelConstructor constructor;
	Rml::DataModelHandle handle;
	Surface &surface;

	// The names taken, an event's with nothing in it.
	std::map<std::string, Definitions, std::less<>> bound;
};

class PublishedState
{
  public:
	struct Bound
	{
		Published::Value value;
		std::unique_ptr<Definitions> pDefinitions;
		Rml::VariableDefinition *pDefinition;
		void *pValue;
	};

	// A context whose documents read them: a mod's.
	struct Attachment
	{
		Surface *pSurface;
		Rml::DataModelConstructor constructor;
	};

	void Attach(Surface &surface, const StringTable &strings);

	void Detach(const Surface &surface);

	void Dirty(const std::string &name);

	static void BindOn(Rml::DataModelConstructor &constructor, const Bound &value);

	static constexpr bool kReadOnly = true;
	std::string model;
	bool grows{false};
	std::vector<Bound> values;
	std::vector<Attachment> attachments;
	bool given{false};
};

// The transforms every document may apply to a value, {{credits | thousands}}, {{price | decimal(2)}},
// {{day | date}} and {{minutes | time}}, in the string table's language. RmlUi keeps them for every
// model of the context at once, so they are registered with the first model made; the table outlives
// them.
void RegisterTransforms(Rml::DataModelConstructor &constructor, const StringTable &strings);

// What documents are laid out on, a context of RmlUi's and what it draws into: the frame's UI, or a
// screen's slot. A slot keeps its interface once its screen is destroyed, for the next: RmlUi keeps
// what it has made for an interface, the fonts' textures among them, until it releases every
// context's at once.
struct Surface
{
	Surface(const Vfs::FileSystem &files, Resource::ResourceManager *pResources)
	    : render{overlay, files, pResources}
	{
	}

	// Over the frame as well, drawn into the frame's overlay: the game's behind the mods', or a mod's.
	Surface(Render::Overlay &over, const Vfs::FileSystem &files, Resource::ResourceManager *pResources)
	    : render{over, files, pResources}
	{
	}

	Surface(
	    Render::Overlay &over, const Vfs::FileSystem &files, Resource::ResourceManager *pResources,
	    Reach &mod)
	    : Surface{over, files, pResources}
	{
		SetReach(&mod);
	}

	void SetReach(Reach *pMod)
	{
		pReach = pMod;
		render.SetReach(pMod);
	}

	// RegisterTransforms, once for the context.
	void NeedTransforms(Rml::DataModelConstructor &constructor, const StringTable &strings)
	{
		if (!std::exchange(transforms, true))
			RegisterTransforms(constructor, strings);
	}

	Render::Overlay overlay;
	RenderInterface render;

	// Null for a slot with no screen.
	Rml::Context *pContext{nullptr};
	std::map<std::string, std::unique_ptr<DataModel>, std::less<>> models;
	bool transforms{false};

	// The mod whose documents it has, over the frame or on a screen given to it; null for the game's.
	Reach *pReach{nullptr};

	// A screen's alone, since the frame's UI is laid out every frame: whether something it shows may
	// have changed since it was last laid out, what the inputs' names were then (KeyNames::Revision),
	// and the time RmlUi asked to be updated by.
	std::uint32_t generation{1};
	bool dirty{true};
	std::uint64_t keys{0};
	double updateBy{0.0};
	std::uint64_t revision{0};
};

// A mod with screens: its context over the frame, and its values, which it keeps as long as the UI.
struct Mod
{
	Mod(const Vfs::FileSystem &files, ModFiles mod, Render::Overlay &over,
	    Resource::ResourceManager *pResources)
	    : reach{files, std::move(mod)}, surface{over, files, pResources, reach},
	      panels{over, files, pResources, reach}
	{
	}

	Reach reach;
	Surface surface;

	// Its panels on the HUD, in a context apart, so that no input reaches them whatever their styles
	// say.
	Surface panels;
	std::map<std::string, std::unique_ptr<ValueModel>, std::less<>> values;
};

// What makes a document a panel (UiSystem::PlacePanel).
struct Panel
{
	PanelPlace place;

	// Whether its owner shows it.
	bool shown{false};

	// Where its document has it, as PanelPlace::at, and the room and the pixels a dp it was measured
	// in: none to measure it again.
	glm::vec2 own{0.0f};
	std::optional<std::pair<FrameBox, float>> measuredIn;

	// Whether its document holds it by both its edges, across and down, which then are what size it.
	bool spansAcross{false};
	bool spansDown{false};

	// What its document set by itself of what its place sets over it: none for a property only its
	// stylesheet has, or nothing.
	std::map<Rml::PropertyId, std::optional<Rml::Property>> overridden;
};

struct DocumentSlot
{
	Rml::ElementDocument *pDocument{nullptr};
	std::uint32_t generation{1};

	// The virtual path it was loaded from, which it is read again from: RmlUi's source URL is set by
	// a document's head, and a document with none has none.
	std::string path;

	// The stylesheets and templates it links that did not load with it.
	std::set<std::string> missing;

	std::optional<Panel> panel;

	// Whether the player gave it the keyboard, of its mod's windows while the mod has it: the others
	// wait.
	bool given{false};
};

// Everything a UiSystem holds, in the order it is made; RmlUi is shut down before any of it goes.
class UiState
{
  public:
	UiState(const Vfs::FileSystem &files, Resource::ResourceManager *pResources)
	    : files{files}, pResources{pResources}, fileInterface{files}, frame{files, pResources},
	      behind{frame.overlay, files, pResources}
	{
	}

	const Vfs::FileSystem &files;
	Resource::ResourceManager *pResources;
	FileInterface fileInterface;
	SystemInterface system;
	AttributeTranslator attributes{system};
	KeyNames keys{std::as_const(system).Strings()};
	KeyInstancer keyInstancer{keys};
	Rules rules{files, system};
	std::function<void(const std::string &)> playSound;
	Surface frame;

	// UiSystem::kBehindMods's.
	Surface behind;

	// By the screens' handles, each at an address its models and RmlUi keep.
	std::vector<std::unique_ptr<Surface>> screens;

	// The mods with screens, by their handles, and as they are drawn, the front one last.
	std::vector<std::unique_ptr<Mod>> mods;
	std::vector<Mod *> order;
	std::vector<DocumentSlot> documents;

	// The surface under each mouse button held as it was pressed, which has its release: null for the
	// scene.
	std::map<int, Surface *> pressed;

	// The one with the keyboard: null for the frame's.
	Surface *pKeyboard{nullptr};
	std::uint64_t keyboardPasses{0};

	// What every mod's documents read: what the game publishes, once it is given, and what the mods do,
	// by name, each value where it is bound.
	Published shared{kSharedModel, true};
	std::map<std::string, entt::meta_any, std::less<>> sharedValues;
	std::vector<PublishedState *> published{&shared.State()};

	// UiSystem::SetPanelRoom's.
	FrameBox roomShares{.left = 0.0f, .top = 0.0f, .width = 1.0f, .height = 1.0f};

	// RmlUi is handling a button or a key of the player's, or a program's press for them.
	bool byPlayer{false};
	std::string theme;
	bool debuggerShown{false};
	bool debuggerMade{false};

	Rml::ElementDocument *Find(DocumentHandle document) const;

	// The frame's for a null handle, and null for a screen that is gone.
	Surface *Find(Scene::ScreenHandle screen);

	// Find, throwing std::logic_error for a screen that is gone.
	Surface &Get(Scene::ScreenHandle screen);

	void MarkDirty(Rml::ElementDocument &document);

	// What the context's documents are laid out on.
	Surface &SurfaceOf(const Rml::Context *pContext);

	Mod &Get(ModHandle mod);

	// The surfaces over the frame that have documents, the front one first: the frame's, the mods',
	// and the game's behind them.
	std::vector<Surface *> OverFrame();

	// OverFrame, and the mods' panels behind their windows, which no input reaches.
	std::vector<Surface *> Drawn();

	FrameBox PanelRoom() const;

	void GiveKeyboard(Surface *pSurface);

	// The player gave the keyboard to this document of the mod that now has it.
	void MarkGiven(const Rml::ElementDocument *pDocument);

	// One over the frame, or the frame's, while another has the keyboard.
	bool IsWithoutKeyboard(const Surface &surface);

	// The surface the mouse is kept to by a button held, the lowest's first, or null.
	Surface *Captor() const;

	// The mod's in front of the others.
	void BringForward(const Surface &surface);

	// The keyboard to a document the player gave it to, where the mod that has it still shows one, and
	// else back to the frame's.
	void CheckKeyboard();

	// A screen the mod no longer has a document on is anyone's again.
	void ReturnScreens();

	void MarkAllDirty();

	// What was read of a wait that runs is read again, as no one says that time has passed.
	void MoveWaits();
};

// The element's border box, as it was last laid out.
FrameBox BoxOf(const Rml::Element &element);

// The surface's panels, laid out, brought to where they stand.
void HoldPanels(UiState &state, Surface &surface);

// While it lives RmlUi is at work for the surface's documents, so what they open and name is held to
// their mod's. Every call into a context that may read or make anything has one.
class Acting
{
  public:
	Acting(UiState &state, const Surface &surface)
	    : m_state{state}, m_pFiles{state.fileInterface.SetReach(surface.pReach)},
	      m_pSystem{state.system.SetReach(surface.pReach)}
	{
	}

	~Acting()
	{
		m_state.fileInterface.SetReach(m_pFiles);
		m_state.system.SetReach(m_pSystem);
	}

	Acting(const Acting &) = delete;

	Acting &operator=(const Acting &) = delete;

  private:
	UiState &m_state;
	const Reach *m_pFiles;
	Reach *m_pSystem;
};

// While it lives, what RmlUi handles is the player's doing.
class ByPlayer
{
  public:
	explicit ByPlayer(UiState &state) : m_state{state}, m_before{std::exchange(state.byPlayer, true)}
	{
	}

	~ByPlayer()
	{
		m_state.byPlayer = m_before;
	}

	ByPlayer(const ByPlayer &) = delete;

	ByPlayer &operator=(const ByPlayer &) = delete;

  private:
	UiState &m_state;
	bool m_before;
};
} // namespace Jettison::Ui::Detail
