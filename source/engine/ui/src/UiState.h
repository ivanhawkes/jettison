#pragma once

#include <RmlUi/Core/DataModelHandle.h>
#include <RmlUi/Core/DataVariable.h>

#include <entt/entt.hpp>

#include <map>
#include <memory>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include <jettison/render/Overlay.h>
#include <jettison/ui/DataModel.h>
#include <jettison/ui/UiSystem.h>

#include "KeyElement.h"
#include "RmlInterfaces.h"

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

// The definitions a model's variables use, one a type, made the first time a variable reaches it and
// kept as long as the model, since RmlUi holds them by pointer.
class Definitions
{
  public:
	// Throws std::logic_error naming the path for a type that cannot be shown, or that has a field
	// that cannot be.
	Rml::VariableDefinition *For(const entt::meta_type &type, const std::string &path);

  private:
	std::map<entt::id_type, std::unique_ptr<Rml::VariableDefinition>> m_definitions;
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
	Definitions definitions;
	std::set<std::string, std::less<>> bound;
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

	Render::Overlay overlay;
	RenderInterface render;

	// Null for a slot with no screen.
	Rml::Context *pContext{nullptr};
	std::map<std::string, std::unique_ptr<DataModel>, std::less<>> models;

	// A screen's alone, since the frame's UI is laid out every frame: whether something it shows may
	// have changed since it was last laid out, what the inputs' names were then (KeyNames::Revision),
	// and the time RmlUi asked to be updated by.
	std::uint32_t generation{1};
	bool dirty{true};
	std::uint64_t keys{0};
	double updateBy{0.0};
	std::uint64_t revision{0};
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
};

// Everything a UiSystem holds, in the order it is made; RmlUi is shut down before any of it goes.
class UiState
{
  public:
	UiState(const Vfs::FileSystem &files, Resource::ResourceManager *pResources)
	    : files{files}, pResources{pResources}, fileInterface{files}, frame{files, pResources}
	{
	}

	const Vfs::FileSystem &files;
	Resource::ResourceManager *pResources;
	FileInterface fileInterface;
	SystemInterface system;
	AttributeTranslator attributes{system};
	KeyNames keys{std::as_const(system).Strings()};
	KeyInstancer keyInstancer{keys};
	Surface frame;

	// By the screens' handles, each at an address its models and RmlUi keep.
	std::vector<std::unique_ptr<Surface>> screens;
	std::vector<DocumentSlot> documents;
	std::string theme;
	bool debuggerShown{false};
	bool debuggerMade{false};

	Rml::ElementDocument *Find(DocumentHandle document) const;

	// The frame's for a null handle, and null for a screen that is gone.
	Surface *Find(Scene::ScreenHandle screen);

	// Find, throwing std::logic_error for a screen that is gone.
	Surface &Get(Scene::ScreenHandle screen);

	void MarkDirty(Rml::ElementDocument &document);

	void MarkAllDirty();
};
} // namespace Jettison::Ui::Detail
