#include <jettison/ui/DataModel.h>

#include <RmlUi/Core/Log.h>
#include <RmlUi/Core/Variant.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <format>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include <jettison/core/Text.h>
#include <jettison/reflect/Reflect.h>
#include <jettison/ui/Amount.h>

#include "UiState.h"

namespace Jettison::Ui
{
namespace Detail
{
namespace
{
template <typename T> T Load(const void *pValue)
{
	T value{};
	std::memcpy(&value, pValue, sizeof(T));
	return value;
}


template <typename T> void Store(void *pValue, T value)
{
	std::memcpy(pValue, &value, sizeof(T));
}


std::int64_t LoadSigned(const void *pValue, std::size_t width)
{
	switch (width)
	{
		case 1: return Load<std::int8_t>(pValue);
		case 2: return Load<std::int16_t>(pValue);
		case 4: return Load<std::int32_t>(pValue);
		default: return Load<std::int64_t>(pValue);
	}
}


std::uint64_t LoadUnsigned(const void *pValue, std::size_t width)
{
	switch (width)
	{
		case 1: return Load<std::uint8_t>(pValue);
		case 2: return Load<std::uint16_t>(pValue);
		case 4: return Load<std::uint32_t>(pValue);
		default: return Load<std::uint64_t>(pValue);
	}
}


void StoreInteger(void *pValue, std::size_t width, std::int64_t value)
{
	switch (width)
	{
		case 1: Store(pValue, static_cast<std::int8_t>(value)); break;
		case 2: Store(pValue, static_cast<std::int16_t>(value)); break;
		case 4: Store(pValue, static_cast<std::int32_t>(value)); break;
		default: Store(pValue, value); break;
	}
}


Kind KindOf(const entt::meta_type &type, const std::string &path)
{
	if (type == entt::resolve<bool>())
		return Kind::Bool;
	if (type == entt::resolve<std::string>())
		return Kind::String;
	if (type == entt::resolve<float>())
		return Kind::Float;
	if (type == entt::resolve<double>())
		return Kind::Double;
	if (type.is_enum() && Reflect::RegisteredType(type))
		return Kind::Enum;
	if (type.is_integral())
		return type.is_signed() ? Kind::Signed : Kind::Unsigned;
	if (type == entt::resolve<std::vector<bool>>())
		throw std::logic_error(
		    std::format("DataModel: '{}' is a vector of bool, whose elements have no address", path));
	if (type.is_sequence_container())
		return Kind::Sequence;
	if (type.is_class() && Reflect::RegisteredType(type))
		return Kind::Class;
	throw std::logic_error(
	    std::format(
	        "DataModel: '{}' is of a type the UI cannot show (one Reflect has not registered)", path));
}

// The clock that waits end by. RmlUi has one system interface, which is the UI's.
double GameSeconds()
{
	return static_cast<const SystemInterface *>(Rml::GetSystemInterface())->GameSeconds();
}


// What a document reads of a type that is worked out (Ui::WorkedOut).
class WorkedOutDefinition final : public Rml::VariableDefinition
{
  public:
	WorkedOutDefinition(const WorkedOut &what, bool ofWait, Definitions &definitions)
	    : Rml::VariableDefinition{Rml::DataVariableType::Scalar}, m_what{what}, m_ofWait{ofWait},
	      m_definitions{definitions}
	{
	}


	bool Get(void *pValue, Rml::Variant &variant) override
	{
		const double seconds = GameSeconds();
		variant = m_what.of(pValue, seconds);
		if (m_ofWait && seconds < static_cast<const Wait *>(pValue)->ends)
			m_definitions.NoteWaiting();
		return true;
	}

  private:
	const WorkedOut &m_what;
	bool m_ofWait;
	Definitions &m_definitions;
};


// A list's row that is not there: nothing, 0 and false, and so is all in it that its type has.
class AbsentDefinition final : public Rml::VariableDefinition
{
  public:
	explicit AbsentDefinition(ReflectedDefinition &of)
	    : Rml::VariableDefinition{Rml::DataVariableType::Scalar}, m_of{of}
	{
	}


	bool Get(void * /*pValue*/, Rml::Variant &variant) override
	{
		variant.Clear();
		return true;
	}


	int Size(void * /*pValue*/) override
	{
		return 0;
	}


	Rml::DataVariable Child(void * /*pValue*/, const Rml::DataAddressEntry &address) override;

  private:
	ReflectedDefinition &m_of;
};
} // namespace

class ReflectedDefinition final : public Rml::VariableDefinition
{
  public:
	ReflectedDefinition(Kind kind, const entt::meta_type &type, Definitions &definitions)
	    : Rml::VariableDefinition{
	          kind == Kind::Class      ? Rml::DataVariableType::Struct
	          : kind == Kind::Sequence ? Rml::DataVariableType::Array
	                                   : Rml::DataVariableType::Scalar},
	      m_kind{kind}, m_type{type}, m_definitions{definitions}
	{
	}


	// Called once the definition is in the table, so a type that holds itself (a tree of nodes)
	// finds its own definition rather than recursing.
	void Resolve(const std::string &path)
	{
		if (m_kind == Kind::Class)
		{
			for (const entt::meta_data &field : Reflect::Fields(m_type))
				m_fields.emplace_back(
				    field,
				    m_definitions.Reflected(field.type(), path + "." + std::string{field.name()}));
			for (const WorkedOut &what : WorkedOutOf(m_type))
				m_workedOut.emplace_back(
				    what.name, std::make_unique<WorkedOutDefinition>(
				                   what, m_type == entt::resolve<Wait>(), m_definitions));
		}
		else if (m_kind == Kind::Sequence)
		{
			const entt::meta_type element = m_type.template_arg(0);
			if (!element)
				throw std::logic_error(
				    std::format("DataModel: '{}' is a sequence of an unknown type", path));
			m_element = m_definitions.Reflected(element, path + "[]");
			if (const entt::meta_data id = element.is_class() && Reflect::RegisteredType(element)
			                                   ? Reflect::FindField(element, kRowName)
			                                   : entt::meta_data{};
			    id && id.type() == entt::resolve<std::string>())
				m_rowName = id;
		}
	}


	bool Get(void *pValue, Rml::Variant &variant) override
	{
		switch (m_kind)
		{
			case Kind::Bool: variant = *static_cast<const bool *>(pValue); return true;
			case Kind::Signed: variant = LoadSigned(pValue, m_type.size_of()); return true;
			case Kind::Unsigned: variant = LoadUnsigned(pValue, m_type.size_of()); return true;
			case Kind::Float: variant = *static_cast<const float *>(pValue); return true;
			case Kind::Double: variant = *static_cast<const double *>(pValue); return true;
			case Kind::String: variant = *static_cast<const std::string *>(pValue); return true;
			case Kind::Enum:
				variant = Rml::String{Reflect::EnumName(m_type.from_void(pValue))};
				return true;
			case Kind::Class: variant = true; return true;
			default: return false;
		}
	}


	bool Set(void *pValue, const Rml::Variant &variant) override
	{
		if (m_definitions.ReadOnly())
			return false;
		switch (m_kind)
		{
			case Kind::Bool: *static_cast<bool *>(pValue) = variant.Get<bool>(); return true;
			case Kind::Signed:
			case Kind::Unsigned:
				StoreInteger(pValue, m_type.size_of(), variant.Get<std::int64_t>());
				return true;
			case Kind::Float: *static_cast<float *>(pValue) = variant.Get<float>(); return true;
			case Kind::Double: *static_cast<double *>(pValue) = variant.Get<double>(); return true;
			case Kind::String:
				*static_cast<std::string *>(pValue) = variant.Get<std::string>();
				return true;
			case Kind::Enum:
			{
				entt::meta_any target = m_type.from_void(pValue);
				const entt::meta_any value = Reflect::EnumValue(m_type, variant.Get<std::string>());
				return value && target.assign(value);
			}
			default: return false;
		}
	}


	int Size(void *pValue) override
	{
		if (m_kind != Kind::Sequence)
			return 0;
		return static_cast<int>(m_type.from_void(pValue).as_sequence_container().size());
	}


	Rml::DataVariable Child(void *pValue, const Rml::DataAddressEntry &address) override
	{
		if (m_kind == Kind::Class)
		{
			for (const auto &[field, pDefinition] : m_fields)
				if (address.name == field.name())
					return Rml::DataVariable{pDefinition, Reflect::AddressOf(field, pValue)};
			for (const auto &[name, pDefinition] : m_workedOut)
				if (address.name == name)
					return Rml::DataVariable{pDefinition.get(), pValue};
			WarnNoField(address.name);
			return {};
		}
		if (m_kind != Kind::Sequence)
			return {};
		entt::meta_sequence_container container = m_type.from_void(pValue).as_sequence_container();

		// A document asks an array its length by name, as RmlUi's own arrays answer it.
		if (address.index < 0 && address.name == "size")
			return Rml::MakeLiteralIntVariable(static_cast<int>(container.size()));
		const std::optional<std::size_t> row = RowOf(container, address);
		if (!row)
			return m_rowName || address.index >= 0 ? m_element->Absent() : Rml::DataVariable{};
		const entt::meta_any element = container[*row];

		// The element is a reference into the bound value, which the model may write through.
		return Rml::DataVariable{m_element, const_cast<void *>(element.base().data())};
	}


	// This type's, where there is none of it.
	Rml::DataVariable Absent()
	{
		return Rml::DataVariable{&m_absent, nullptr};
	}


	Rml::DataVariable AbsentChild(const Rml::DataAddressEntry &address)
	{
		if (m_kind == Kind::Class)
		{
			for (const auto &[field, pDefinition] : m_fields)
				if (address.name == field.name())
					return pDefinition->Absent();
			if (std::ranges::find(
			        m_workedOut, address.name, [](const auto &each) { return each.first; }) !=
			    m_workedOut.end())
				return Absent();
			WarnNoField(address.name);
			return {};
		}
		return m_kind == Kind::Sequence ? m_element->Absent() : Rml::DataVariable{};
	}


	Rml::StringList ReflectMemberNames() override
	{
		Rml::StringList names;
		for (const auto &[field, pDefinition] : m_fields)
			names.emplace_back(field.name());
		for (const auto &[name, pDefinition] : m_workedOut)
			names.emplace_back(name);
		return names;
	}

  private:
	void WarnNoField(const std::string &name)
	{
		Rml::Log::Message(
		    Rml::Log::LT_WARNING, "'%s' has no field '%s': it has %s",
		    std::string{m_type.name()}.c_str(), name.c_str(),
		    Core::Join(ReflectMemberNames(), ", ").c_str());
	}


	// The row at the place, or of the name. None, and nothing said, for one that is not there: a list
	// has now more and now fewer.
	std::optional<std::size_t> RowOf(
	    entt::meta_sequence_container &container, const Rml::DataAddressEntry &address) const
	{
		if (address.index >= 0)
			return static_cast<std::size_t>(address.index) < container.size()
			           ? std::optional{static_cast<std::size_t>(address.index)}
			           : std::nullopt;
		if (!m_rowName)
		{
			Rml::Log::Message(
			    Rml::Log::LT_WARNING, "the rows of a list of '%s' have no '%s' to be found by, as '%s'",
			    std::string{m_type.template_arg(0).name()}.c_str(), std::string{kRowName}.c_str(),
			    address.name.c_str());
			return std::nullopt;
		}
		for (std::size_t row = 0; row < container.size(); ++row)
		{
			const entt::meta_any element = container[row];
			if (*static_cast<const std::string *>(
			        Reflect::AddressOf(m_rowName, element.base().data())) == address.name)
				return row;
		}
		return std::nullopt;
	}


	Kind m_kind;
	entt::meta_type m_type;
	Definitions &m_definitions;
	std::vector<std::pair<entt::meta_data, ReflectedDefinition *>> m_fields;
	std::vector<std::pair<std::string_view, std::unique_ptr<WorkedOutDefinition>>> m_workedOut;

	// A sequence's elements, and the field that names one.
	ReflectedDefinition *m_element{nullptr};
	entt::meta_data m_rowName;
	AbsentDefinition m_absent{*this};
};


Rml::DataVariable AbsentDefinition::Child(void * /*pValue*/, const Rml::DataAddressEntry &address)
{
	return address.name == "size" ? Rml::MakeLiteralIntVariable(0) : m_of.AbsentChild(address);
}


Definitions::Definitions(bool readOnly) : m_readOnly{readOnly}
{
}


Definitions::~Definitions() = default;


Rml::VariableDefinition *Definitions::For(const entt::meta_type &type, const std::string &path)
{
	return Reflected(type, path);
}


ReflectedDefinition *Definitions::Reflected(const entt::meta_type &type, const std::string &path)
{
	if (const auto found = m_definitions.find(type.info().hash()); found != m_definitions.end())
		return found->second.get();
	auto pDefinition = std::make_unique<ReflectedDefinition>(KindOf(type, path), type, *this);
	ReflectedDefinition *pResolving = pDefinition.get();
	m_definitions.emplace(type.info().hash(), std::move(pDefinition));
	try
	{
		pResolving->Resolve(path);
	}
	catch (...)
	{
		m_definitions.erase(type.info().hash());
		throw;
	}
	return pResolving;
}
} // namespace Detail


DataModel::DataModel(std::unique_ptr<Detail::DataModelState> pState) : m_pState{std::move(pState)}
{
}


void Detail::RegisterTransforms(Rml::DataModelConstructor &constructor, const StringTable &strings)
{
	// {{trader.credits | thousands}}: 1,250,000, or as the language groups a number's thousands.
	constructor.RegisterTransformFunc(
	    "thousands",
	    [&strings](const Rml::VariantList &arguments)
	    {
		    return arguments.empty() ? Rml::Variant{}
		                             : Rml::Variant{strings.Number(arguments[0].Get<std::int64_t>())};
	    });

	// {{good.price | decimal(2)}}: 1,250.50, with as many digits after the point as it asks, none
	// when it asks none.
	constructor.RegisterTransformFunc(
	    "decimal",
	    [&strings](const Rml::VariantList &arguments)
	    {
		    if (arguments.empty())
			    return Rml::Variant{};
		    const int digits = arguments.size() > 1 ? std::max(arguments[1].Get<int>(), 0) : 0;
		    return Rml::Variant{
		        strings.Decimal(arguments[0].Get<double>(), static_cast<unsigned>(digits))};
	    });

	// {{ability.wait.left | ceil}}: the whole number no less than it, as a wait's seconds are counted,
	// so that 0 is shown only when none is left.
	constructor.RegisterTransformFunc(
	    "ceil",
	    [&strings](const Rml::VariantList &arguments)
	    {
		    return arguments.empty()
		               ? Rml::Variant{}
		               : Rml::Variant{strings.Decimal(std::ceil(arguments[0].Get<double>()), 0)};
	    });

	// {{save.day | date}}: days since 1970-01-01, as the language writes the date.
	constructor.RegisterTransformFunc(
	    "date",
	    [&strings](const Rml::VariantList &arguments)
	    {
		    return arguments.empty() ? Rml::Variant{}
		                             : Rml::Variant{strings.Date(
		                                   std::chrono::sys_days{
		                                       std::chrono::days{arguments[0].Get<std::int64_t>()}})};
	    });

	// {{clock.minutes | time}}: minutes since midnight, as the language writes the time of day.
	constructor.RegisterTransformFunc(
	    "time",
	    [&strings](const Rml::VariantList &arguments)
	    {
		    return arguments.empty() ? Rml::Variant{}
		                             : Rml::Variant{strings.Time(
		                                   std::chrono::minutes{arguments[0].Get<std::int64_t>()})};
	    });
}


DataModel::~DataModel() = default;


const std::string &DataModel::Name() const
{
	return m_pState->name;
}


void DataModel::BindValue(std::string_view name, const entt::meta_type &type, void *pValue)
{
	const std::string key{name};
	if (m_pState->bound.contains(key))
		throw std::logic_error(
		    std::format("DataModel '{}': '{}' is bound already", m_pState->name, name));
	try
	{
		Rml::VariableDefinition *pDefinition = m_pState->bound[key].For(type, key);
		if (!m_pState->constructor.BindCustomDataVariable(key, Rml::DataVariable{pDefinition, pValue}))
			throw std::logic_error(
			    std::format("DataModel '{}': RmlUi refused the variable '{}'", m_pState->name, name));
	}
	catch (...)
	{
		m_pState->bound.erase(key);
		throw;
	}
}


void DataModel::BindEvent(std::string_view name, std::function<void(const Rml::VariantList &)> handler)
{
	const std::string key{name};
	if (m_pState->bound.contains(key))
		throw std::logic_error(
		    std::format("DataModel '{}': '{}' is bound already", m_pState->name, name));
	m_pState->constructor.BindEventCallback(
	    key, [handler = std::move(handler)](
	             Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &arguments)
	    { handler(arguments); });
	m_pState->bound[key];
}


void DataModel::Changed(std::string_view name)
{
	m_pState->handle.DirtyVariable(std::string{name});
	m_pState->surface.dirty = true;
}


void DataModel::MoveWaits()
{
	for (auto &[name, definitions] : m_pState->bound)
		if (definitions.TakeWaiting())
			Changed(name);
}
} // namespace Jettison::Ui
