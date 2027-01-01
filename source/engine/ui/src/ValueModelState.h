#pragma once

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include <RmlUi/Core/DataModelHandle.h>
#include <RmlUi/Core/DataVariable.h>

#include <jettison/ui/ValueModel.h>

#include "Reach.h"

namespace Jettison::Ui::Detail
{
struct Surface;

// Refuses a word that no document could say for a part of the name, saying why (ValueModel).
void CheckWord(std::string_view word, std::string_view name);

// A value as a script set it or a player typed it: nothing, a text, a number or a flag.
struct Value
{
	std::variant<std::monostate, std::string, double, bool> data;

	// The name it was set under, "bids.offer", held by ValueModelState::names, and its row.
	const std::string *pName{nullptr};
	std::uint32_t row{0};
};

using Row = std::map<std::string, Value, std::less<>>;

using List = std::vector<Row>;

// What a name stands for: nothing until it is set, and again once it is cleared.
using Named = std::variant<std::monostate, Value, List>;

class ValueModelState
{
  public:
	ValueModelState(std::string name, const Reach &reach);

	// A context whose documents read the model: the mod's own, or a screen's it has been given.
	struct Attachment
	{
		Surface *pSurface;
		Rml::DataModelConstructor constructor;
	};

	void Attach(Surface &surface, const StringTable &strings);

	// Before the surface's context goes, or after.
	void Detach(const Surface &surface);

	// The value to set, made if there is none yet, with room for the bytes of text it is to hold.
	Value &Make(std::string_view key, std::uint32_t row, std::size_t bytes);

	// What the name stands for, bound with RmlUi the first time.
	Named &Bind(std::string_view key);

	// As above, and null for one that stands for something else.
	template <typename T> T *Find(std::string_view key)
	{
		const auto found = named.find(key);
		return found != named.end() ? std::get_if<T>(&found->second) : nullptr;
	}

	void Dirty(const std::string &variable);

	void Typed(Value &value, const Rml::Variant &variant);

	std::string name;
	const Reach &reach;
	ValueLimits limits;
	std::function<void(PressedEvent)> pressed;
	std::function<void(TypedEvent)> typed;

	// Of a document of the mod's, for its events, and whether the player's hand is in what RmlUi
	// handles.
	std::function<std::string(const Rml::Event &)> pathOf;
	std::function<bool()> byPlayer;

	// RmlUi has each by address and unbinds nothing, so a name once made stays.
	std::map<std::string, Named, std::less<>> named;

	// The names in use, "title" and "bids.who", and how many bytes of text they hold.
	std::set<std::string, std::less<>> names;
	std::size_t textBytes{0};

	std::unique_ptr<Rml::VariableDefinition> pValue;
	std::unique_ptr<Rml::VariableDefinition> pRow;
	std::unique_ptr<Rml::VariableDefinition> pNamed;
	std::vector<Attachment> attachments;
};
} // namespace Jettison::Ui::Detail
