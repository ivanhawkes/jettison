#include <jettison/ui/ValueModel.h>

#include <RmlUi/Core/Context.h>
#include <RmlUi/Core/Event.h>
#include <RmlUi/Core/Variant.h>

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <format>
#include <stdexcept>
#include <utility>

#include <jettison/core/Log.h>
#include <jettison/core/Text.h>

#include "UiLog.h"
#include "UiState.h"
#include "ValueModelState.h"

namespace Jettison::Ui
{
namespace
{
constexpr const char *kPressEvent = "press";

// What RmlUi's expressions read as something of their own, and what a list answers its length by.
constexpr std::array<std::string_view, 8> kReserved{"it",    "it_index", "ev",      "true",
                                                    "false", "size",     "literal", kPressEvent};

constexpr std::size_t kMaxNameBytes = 64;


bool IsLetter(char character)
{
	return (character >= 'a' && character <= 'z') || (character >= 'A' && character <= 'Z');
}


// The whole text as a finite number, or 0.
double NumberOf(std::string_view text)
{
	double number = 0.0;
	const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), number);
	return error == std::errc{} && end == text.data() + text.size() && std::isfinite(number) ? number
	                                                                                         : 0.0;
}


std::size_t BytesOf(const Detail::Value &value)
{
	const auto *pText = std::get_if<std::string>(&value.data);
	return pText != nullptr ? pText->size() : 0;
}


// No more than the bytes of it, and no part of a character.
std::string Cut(std::string text, std::size_t bytes)
{
	if (text.size() <= bytes)
		return text;
	text.resize(bytes);
	while (!Core::IsUtf8(text))
		text.pop_back();
	return text;
}


class ValueDefinition final : public Rml::VariableDefinition
{
  public:
	explicit ValueDefinition(Detail::ValueModelState &model)
	    : Rml::VariableDefinition{Rml::DataVariableType::Scalar}, m_model{model}
	{
	}


	bool Get(void *pPointer, Rml::Variant &variant) override
	{
		const auto &data = static_cast<const Detail::Value *>(pPointer)->data;
		if (const auto *pText = std::get_if<std::string>(&data))
			variant = *pText;
		else if (const auto *pNumber = std::get_if<double>(&data))
			variant = *pNumber;
		else if (const auto *pFlag = std::get_if<bool>(&data))
			variant = *pFlag;
		else
			variant = Rml::String{};
		return true;
	}


	bool Set(void *pPointer, const Rml::Variant &variant) override
	{
		m_model.Typed(*static_cast<Detail::Value *>(pPointer), variant);
		return true;
	}

  private:
	Detail::ValueModelState &m_model;
};

// A row's cells by their column: one never set reads as nothing and hears nothing.
class RowDefinition final : public Rml::VariableDefinition
{
  public:
	explicit RowDefinition(Rml::VariableDefinition &cell)
	    : Rml::VariableDefinition{Rml::DataVariableType::Struct}, m_cell{cell}
	{
	}


	Rml::DataVariable Child(void *pPointer, const Rml::DataAddressEntry &address) override
	{
		Detail::Row &row = *static_cast<Detail::Row *>(pPointer);
		const auto found = row.find(address.name);
		return Rml::DataVariable{&m_cell, found != row.end() ? &found->second : &m_none};
	}

  private:
	Rml::VariableDefinition &m_cell;
	Detail::Value m_none;
};

class ListDefinition final : public Rml::VariableDefinition
{
  public:
	ListDefinition(const Detail::ValueModelState &model, Rml::VariableDefinition &row)
	    : Rml::VariableDefinition{Rml::DataVariableType::Array}, m_model{model}, m_row{row}
	{
	}


	int Size(void *pPointer) override
	{
		return m_model.reach.IsOverfull()
		           ? 0
		           : static_cast<int>(static_cast<Detail::List *>(pPointer)->rows.size());
	}


	Rml::DataVariable Child(void *pPointer, const Rml::DataAddressEntry &address) override
	{
		if (address.index < 0 && address.name == "size")
			return Rml::MakeLiteralIntVariable(Size(pPointer));
		std::vector<Detail::Row> &rows = static_cast<Detail::List *>(pPointer)->rows;
		if (address.index < 0 || static_cast<std::size_t>(address.index) >= rows.size())
			return {};
		return Rml::DataVariable{&m_row, &rows[static_cast<std::size_t>(address.index)]};
	}

  private:
	const Detail::ValueModelState &m_model;
	Rml::VariableDefinition &m_row;
};


PressedValue ToPressed(const Rml::Variant &argument)
{
	PressedValue value{Cut(argument.Get<Rml::String>(), kMaxTypedBytes)};
	value.number =
	    argument.GetType() == Rml::Variant::STRING ? NumberOf(value.text) : argument.Get<double>();
	return value;
}


void Press(
    const Detail::ValueModelState &model, const Rml::Event &event, const Rml::VariantList &arguments)
{
	if (!model.pressed)
		return;
	if (arguments.empty() || arguments.size() > kMaxPressedValues + 1)
	{
		Core::Log(
		    Core::Severity::Error, kUi, "press of '{}' has {} values, and takes a name and up to {}",
		    model.name, arguments.size(), kMaxPressedValues);
		return;
	}
	PressedEvent pressed{
	    .document = model.pathOf(event),
	    .name = Cut(arguments.front().Get<Rml::String>(), kMaxNameBytes),
	    .arguments = {},
	    .byPlayer = model.byPlayer()};
	for (auto each = arguments.begin() + 1; each != arguments.end(); ++each)
		pressed.arguments.push_back(ToPressed(*each));
	model.pressed(std::move(pressed));
}
} // namespace


void Detail::CheckWord(std::string_view word, std::string_view name)
{
	const auto refuse = [&](std::string_view why)
	{ throw std::invalid_argument{std::format("'{}' cannot be a name: {}", name, why)}; };
	if (word.empty() || !IsLetter(word.front()) || name.size() > kMaxNameBytes ||
	    !std::ranges::all_of(
	        word,
	        [](char character)
	        {
		        return IsLetter(character) || character == '_' ||
		               (character >= '0' && character <= '9');
	        }))
		refuse(
		    std::format(
		        "each part is a letter and then letters, digits and underscores, {} bytes at most",
		        kMaxNameBytes));
	if (std::ranges::find(kReserved, word) != kReserved.end())
		refuse(std::format("'{}' means something else in a document", word));
}


Detail::ValueModelState::ValueModelState(std::string name, const Reach &reach)
    : name{std::move(name)}, reach{reach}, pValue{std::make_unique<ValueDefinition>(*this)},
      pRow{std::make_unique<RowDefinition>(*pValue)},
      pList{std::make_unique<ListDefinition>(*this, *pRow)}
{
}


void Detail::ValueModelState::Attach(Surface &surface, const StringTable &strings)
{
	constexpr bool kAllowMissing = true;
	Rml::DataModelConstructor constructor =
	    surface.pContext->CreateDataModel(name, nullptr, kAllowMissing);
	if (!constructor)
		throw std::invalid_argument{std::format("RmlUi refused the data model '{}'", name)};
	surface.NeedTransforms(constructor, strings);
	constructor.BindEventCallback(
	    kPressEvent, [this](Rml::DataModelHandle, Rml::Event &event, const Rml::VariantList &arguments)
	    { Press(*this, event, arguments); });
	for (auto &[key, value] : values)
		constructor.BindCustomDataVariable(key, Rml::DataVariable{pValue.get(), &value});
	for (auto &[key, list] : lists)
		constructor.BindCustomDataVariable(key, Rml::DataVariable{pList.get(), &list});
	attachments.push_back({&surface, constructor});
}


void Detail::ValueModelState::Detach(const Surface &surface)
{
	std::erase_if(attachments, [&](const Attachment &each) { return each.pSurface == &surface; });
}


Detail::Value &Detail::ValueModelState::Make(std::string_view key, std::uint32_t row, std::size_t bytes)
{
	const std::size_t dot = key.find('.');
	const std::string_view first = key.substr(0, dot);
	Detail::CheckWord(first, key);
	if (dot != std::string_view::npos)
		Detail::CheckWord(key.substr(dot + 1), key);

	const auto inUse = names.find(key);
	if (inUse == names.end() && names.size() >= limits.names)
		throw std::invalid_argument{
		    std::format("'{}' would be a name past the {} there may be", key, limits.names)};

	// The value there is, whose text is replaced.
	const auto room = [&](const Value *pBefore)
	{
		const std::size_t after = textBytes - (pBefore != nullptr ? BytesOf(*pBefore) : 0) + bytes;
		if (after > limits.textBytes)
			throw std::invalid_argument{std::format(
			    "'{}' would make {} bytes of text, past the {} there may be", key, after,
			    limits.textBytes)};
		textBytes = after;
	};
	if (dot == std::string_view::npos)
	{
		if (lists.contains(first))
			throw std::invalid_argument{std::format("'{}' is a list, and not a value", key)};
		const auto found = values.find(first);
		room(found != values.end() ? &found->second : nullptr);
		const auto [at, made] = values.try_emplace(std::string{first});
		if (made)
			for (Attachment &each : attachments)
				each.constructor.BindCustomDataVariable(
				    at->first, Rml::DataVariable{pValue.get(), &at->second});
		at->second.pName = &*names.emplace(key).first;
		return at->second;
	}

	const auto list = lists.find(first);
	const std::size_t rows = list != lists.end() ? list->second.rows.size() : 0;
	if (row >= rows)
		throw std::invalid_argument{
		    std::format("there is no row {} in '{}', which has {}", row, first, rows)};
	Row &cells = list->second.rows[row];
	const std::string_view column = key.substr(dot + 1);
	const auto found = cells.find(column);
	room(found != cells.end() ? &found->second : nullptr);
	Value &cell = cells.try_emplace(std::string{column}).first->second;
	cell.pName = &*names.emplace(key).first;
	cell.row = row;
	return cell;
}


void Detail::ValueModelState::Dirty(const std::string &variable)
{
	for (Attachment &each : attachments)
	{
		each.constructor.GetModelHandle().DirtyVariable(variable);
		each.pSurface->dirty = true;
	}
}


void Detail::ValueModelState::Typed(Value &value, const Rml::Variant &variant)
{
	// A cell never set, which has no name.
	if (value.pName == nullptr)
		return;
	const std::size_t before = BytesOf(value);
	const std::size_t room = limits.textBytes - (textBytes - before);
	TypedEvent event{
	    .name = *value.pName,
	    .row = value.row,
	    .text = Cut(variant.Get<Rml::String>(), std::min(kMaxTypedBytes, room))};
	event.flag = variant.Get<bool>();
	event.number =
	    variant.GetType() == Rml::Variant::STRING ? NumberOf(event.text) : variant.Get<double>();
	if (std::holds_alternative<bool>(value.data))
		value.data = event.flag;
	else
		value.data = event.text;
	textBytes += BytesOf(value) - before;
	Dirty(value.pName->substr(0, value.pName->find('.')));
	if (typed)
		typed(std::move(event));
}


ValueModel::ValueModel(std::unique_ptr<Detail::ValueModelState> pState) : m_pState{std::move(pState)}
{
}


ValueModel::~ValueModel() = default;


void ValueModel::SetLimits(const ValueLimits &limits)
{
	m_pState->limits = limits;
}


void ValueModel::Hear(std::function<void(PressedEvent)> pressed, std::function<void(TypedEvent)> typed)
{
	m_pState->pressed = std::move(pressed);
	m_pState->typed = std::move(typed);
}


namespace
{
void Store(
    Detail::ValueModelState &model, std::string_view name, std::uint32_t row, std::size_t bytes,
    decltype(Detail::Value::data) data)
{
	Detail::Value &value = model.Make(name, row, bytes);
	if (value.data == data)
		return;
	value.data = std::move(data);
	model.Dirty(std::string{name.substr(0, name.find('.'))});
}
} // namespace


void ValueModel::SetText(std::string_view name, std::uint32_t row, std::string_view text)
{
	Store(*m_pState, name, row, text.size(), std::string{text});
}


void ValueModel::SetNumber(std::string_view name, std::uint32_t row, double number)
{
	Store(*m_pState, name, row, 0, number);
}


void ValueModel::SetFlag(std::string_view name, std::uint32_t row, bool flag)
{
	Store(*m_pState, name, row, 0, flag);
}


void ValueModel::SetRows(std::string_view list, std::uint32_t count)
{
	Detail::CheckWord(list, list);
	if (m_pState->values.contains(list))
		throw std::invalid_argument{std::format("'{}' is a value, and not a list", list)};
	if (count > m_pState->limits.rows)
		throw std::invalid_argument{std::format(
		    "'{}' would have {} rows, past the {} a list may have", list, count,
		    m_pState->limits.rows)};
	auto found = m_pState->lists.find(list);
	if (found == m_pState->lists.end())
	{
		if (m_pState->lists.size() >= m_pState->limits.names)
			throw std::invalid_argument{std::format(
			    "'{}' would be a list past the {} there may be", list, m_pState->limits.names)};
		found = m_pState->lists.try_emplace(std::string{list}).first;
		for (Detail::ValueModelState::Attachment &each : m_pState->attachments)
			each.constructor.BindCustomDataVariable(
			    found->first, Rml::DataVariable{m_pState->pList.get(), &found->second});
	}
	std::vector<Detail::Row> &rows = found->second.rows;
	if (rows.size() == count)
		return;
	for (std::size_t row = count; row < rows.size(); ++row)
		for (const auto &[column, cell] : rows[row])
			m_pState->textBytes -= BytesOf(cell);
	rows.resize(count);
	m_pState->Dirty(found->first);
}


void ValueModel::Clear()
{
	for (auto &[key, value] : m_pState->values)
	{
		value.data = {};
		m_pState->Dirty(key);
	}
	for (auto &[key, list] : m_pState->lists)
	{
		list.rows.clear();
		m_pState->Dirty(key);
	}
	for (auto &[key, value] : m_pState->values)
		value.pName = nullptr;
	m_pState->names.clear();
	m_pState->textBytes = 0;
}
} // namespace Jettison::Ui
