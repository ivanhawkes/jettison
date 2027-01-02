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

// A name as a value or as a list, whichever it is now: RmlUi reads the type of a definition nowhere but
// in its own, so one of a scalar may have rows.
class NamedDefinition final : public Rml::VariableDefinition
{
  public:
	NamedDefinition(
	    const Detail::ValueModelState &model, Rml::VariableDefinition &value,
	    Rml::VariableDefinition &row)
	    : Rml::VariableDefinition{Rml::DataVariableType::Scalar}, m_model{model}, m_value{value},
	      m_row{row}
	{
	}


	bool Get(void *pPointer, Rml::Variant &variant) override
	{
		Detail::Named &named = *static_cast<Detail::Named *>(pPointer);
		if (std::holds_alternative<Detail::List>(named))
			return Rml::VariableDefinition::Get(pPointer, variant);
		auto *pValue = std::get_if<Detail::Value>(&named);
		return m_value.Get(pValue != nullptr ? pValue : &m_none, variant);
	}


	bool Set(void *pPointer, const Rml::Variant &variant) override
	{
		Detail::Named &named = *static_cast<Detail::Named *>(pPointer);
		if (std::holds_alternative<Detail::List>(named))
			return Rml::VariableDefinition::Set(pPointer, variant);
		auto *pValue = std::get_if<Detail::Value>(&named);
		return m_value.Set(pValue != nullptr ? pValue : &m_none, variant);
	}


	int Size(void *pPointer) override
	{
		Detail::Named &named = *static_cast<Detail::Named *>(pPointer);
		if (std::holds_alternative<Detail::Value>(named))
			return Rml::VariableDefinition::Size(pPointer);
		const auto *pRows = std::get_if<Detail::List>(&named);
		return pRows == nullptr || m_model.reach.IsOverfull() ? 0 : static_cast<int>(pRows->size());
	}


	Rml::DataVariable Child(void *pPointer, const Rml::DataAddressEntry &address) override
	{
		Detail::Named &named = *static_cast<Detail::Named *>(pPointer);
		if (std::holds_alternative<Detail::Value>(named))
			return Rml::VariableDefinition::Child(pPointer, address);
		if (address.index < 0 && address.name == "size")
			return Rml::MakeLiteralIntVariable(Size(pPointer));
		auto *pRows = std::get_if<Detail::List>(&named);
		if (pRows == nullptr || address.index < 0 ||
		    static_cast<std::size_t>(address.index) >= pRows->size())
			return {};
		return Rml::DataVariable{&m_row, &(*pRows)[static_cast<std::size_t>(address.index)]};
	}

  private:
	const Detail::ValueModelState &m_model;
	Rml::VariableDefinition &m_value;
	Rml::VariableDefinition &m_row;
	Detail::Value m_none;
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
      pNamed{std::make_unique<NamedDefinition>(*this, *pValue, *pRow)}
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
	for (auto &[key, each] : named)
		constructor.BindCustomDataVariable(key, Rml::DataVariable{pNamed.get(), &each});
	attachments.push_back({&surface, constructor});
}


void Detail::ValueModelState::Detach(const Surface &surface)
{
	std::erase_if(attachments, [&](const Attachment &each) { return each.pSurface == &surface; });
}


Detail::Named &Detail::ValueModelState::Bind(std::string_view key)
{
	const auto [at, made] = named.try_emplace(std::string{key});
	if (made)
		for (Attachment &each : attachments)
			each.constructor.BindCustomDataVariable(
			    at->first, Rml::DataVariable{pNamed.get(), &at->second});
	return at->second;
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
		if (Find<List>(first) != nullptr)
			throw std::invalid_argument{std::format("'{}' is a list, and not a value", key)};
		Value *pBefore = Find<Value>(first);
		room(pBefore);
		Value &value = pBefore != nullptr ? *pBefore : Bind(first).emplace<Value>();
		value.pName = &*names.emplace(key).first;
		return value;
	}

	List *pList = Find<List>(first);
	const std::size_t rows = pList != nullptr ? pList->size() : 0;
	if (row >= rows)
		throw std::invalid_argument{
		    std::format("there is no row {} in '{}', which has {}", row, first, rows)};
	Row &cells = (*pList)[row];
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
	// A slider and a box say that they changed as they are set too, which is nobody's doing.
	const auto *pFlag = std::get_if<bool>(&value.data);
	const auto *pNumber = std::get_if<double>(&value.data);
	const auto *pText = std::get_if<std::string>(&value.data);
	if ((pFlag != nullptr && *pFlag == event.flag) || (pText != nullptr && *pText == event.text) ||
	    (pNumber != nullptr && variant.GetType() != Rml::Variant::STRING &&
	     static_cast<float>(*pNumber) == static_cast<float>(event.number)))
		return;
	if (pFlag != nullptr)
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
	if (m_pState->Find<Detail::Value>(list) != nullptr)
		throw std::invalid_argument{std::format("'{}' is a value, and not a list", list)};
	if (count > m_pState->limits.rows)
		throw std::invalid_argument{std::format(
		    "'{}' would have {} rows, past the {} a list may have", list, count,
		    m_pState->limits.rows)};
	auto *pRows = m_pState->Find<Detail::List>(list);
	if (pRows == nullptr)
	{
		const auto lists = std::ranges::count_if(
		    m_pState->named,
		    [](const auto &each) { return std::holds_alternative<Detail::List>(each.second); });
		if (std::cmp_greater_equal(lists, m_pState->limits.names))
			throw std::invalid_argument{std::format(
			    "'{}' would be a list past the {} there may be", list, m_pState->limits.names)};
		pRows = &m_pState->Bind(list).emplace<Detail::List>();
	}
	Detail::List &rows = *pRows;
	if (rows.size() == count)
		return;
	for (std::size_t row = count; row < rows.size(); ++row)
		for (const auto &[column, cell] : rows[row])
			m_pState->textBytes -= BytesOf(cell);
	rows.resize(count);
	m_pState->Dirty(std::string{list});
}


void ValueModel::Clear()
{
	for (auto &[key, each] : m_pState->named)
	{
		each = {};
		m_pState->Dirty(key);
	}
	m_pState->names.clear();
	m_pState->textBytes = 0;
}
} // namespace Jettison::Ui
