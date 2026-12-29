#include <jettison/reflect/Reflect.h>

#include <glm/gtc/quaternion.hpp>
#include <glm/vec2.hpp>
#include <glm/vec3.hpp>
#include <glm/vec4.hpp>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <format>
#include <map>
#include <string>
#include <type_traits>
#include <unordered_map>
#include <utility>

namespace Jettison::Reflect
{
namespace
{
entt::id_type IdOf(std::string_view text)
{
	return entt::hashed_string::value(text.data(), text.size());
}


// The RegistrationCloseds alive.
std::atomic<int> &Closed() noexcept
{
	static std::atomic<int> closed{0};
	return closed;
}


template <typename T> const void *ViewOf(const entt::meta_any &value)
{
	return value.try_cast<T>();
}


template <typename T> entt::meta_any MakeOf(const void *components)
{
	if constexpr (std::is_same_v<T, std::string>)
		return entt::meta_any{*static_cast<const std::string *>(components)};
	else
	{
		T value{};
		std::memcpy(static_cast<void *>(&value), components, sizeof(T));
		return entt::meta_any{value};
	}
}


template <typename T> LeafKind ScalarKind()
{
	if constexpr (std::is_same_v<T, bool>)
		return LeafKind::Bool;
	else if constexpr (std::is_floating_point_v<T>)
		return LeafKind::Float;
	else if constexpr (std::is_signed_v<T>)
		return LeafKind::Signed;
	else
		return LeafKind::Unsigned;
}


template <typename T> const char *IntegerName()
{
	if constexpr (std::is_signed_v<T>)
		return sizeof(T) == 1   ? "int8_t"
		       : sizeof(T) == 2 ? "int16_t"
		       : sizeof(T) == 4 ? "int32_t"
		                        : "int64_t";
	else
		return sizeof(T) == 1   ? "uint8_t"
		       : sizeof(T) == 2 ? "uint16_t"
		       : sizeof(T) == 4 ? "uint32_t"
		                        : "uint64_t";
}


template <typename T, typename Component, std::uint8_t Count>
void Add(std::unordered_map<entt::id_type, Leaf> &table, const char *name, LeafKind kind)
{
	// Make copies the components into the value, so a GLM vector must be exactly its components.
	static_assert(sizeof(T) == sizeof(Component) * Count && std::is_trivially_copyable_v<T>);
	table.emplace(
	    entt::type_id<T>().hash(), Leaf{kind, sizeof(Component), Count, name, &ViewOf<T>, &MakeOf<T>});
}


template <typename T> void AddInteger(std::unordered_map<entt::id_type, Leaf> &table)
{
	Add<T, T, 1>(table, IntegerName<T>(), ScalarKind<T>());
}


// Lookups only: no outcome depends on this map's iteration order.
const std::unordered_map<entt::id_type, Leaf> &Leaves()
{
	static const std::unordered_map<entt::id_type, Leaf> leaves = []
	{
		std::unordered_map<entt::id_type, Leaf> table;
		Add<bool, bool, 1>(table, "bool", LeafKind::Bool);

		// Every standard integer type, by name rather than by width: std::int64_t is long here
		// and long long elsewhere, and a field of either must find its leaf.
		AddInteger<signed char>(table);
		AddInteger<short>(table);
		AddInteger<int>(table);
		AddInteger<long>(table);
		AddInteger<long long>(table);
		AddInteger<unsigned char>(table);
		AddInteger<unsigned short>(table);
		AddInteger<unsigned int>(table);
		AddInteger<unsigned long>(table);
		AddInteger<unsigned long long>(table);
		Add<float, float, 1>(table, "float", LeafKind::Float);
		Add<double, double, 1>(table, "double", LeafKind::Float);
		Add<glm::vec2, float, 2>(table, "vec2", LeafKind::Float);
		Add<glm::vec3, float, 3>(table, "vec3", LeafKind::Float);
		Add<glm::vec4, float, 4>(table, "vec4", LeafKind::Float);
		Add<glm::dvec2, double, 2>(table, "dvec2", LeafKind::Float);
		Add<glm::dvec3, double, 3>(table, "dvec3", LeafKind::Float);
		Add<glm::dvec4, double, 4>(table, "dvec4", LeafKind::Float);

		// GLM_FORCE_QUAT_DATA_WXYZ would change the order of a quaternion's components, and with
		// it what a save and a script's memory hold.
		Add<glm::quat, float, 4>(table, "quat", LeafKind::Float);
		Add<glm::dquat, double, 4>(table, "dquat", LeafKind::Float);
		static_assert(std::is_same_v<std::underlying_type_t<entt::entity>, std::uint32_t>);
		Add<entt::entity, std::uint32_t, 1>(table, "entity", LeafKind::Entity);
		table.emplace(
		    entt::type_id<std::string>().hash(),
		    Leaf{LeafKind::String, 0, 1, "string", &ViewOf<std::string>, &MakeOf<std::string>});
		return table;
	}();
	return leaves;
}


// The tables move as they grow, under any thread reading them, so nothing is added to them while one
// is closed: a builder kept past start-up is refused as a new one is.
void CheckOpen(std::string_view what, std::string_view name, std::string_view owner = {})
{
	if (Closed() == 0)
		return;
	throw RegistrationError{std::format(
	    "Reflect: {} '{}'{} is registered after start-up, while another thread may be reading the "
	    "tables; register it before they are closed",
	    what, name, owner.empty() ? std::string{} : std::format(" of '{}'", owner))};
}


// Keyed on the type's hash; written at registration, before any reader, as the meta tables are.
std::map<entt::id_type, const OptionalTraits *> &Optionals()
{
	static std::map<entt::id_type, const OptionalTraits *> optionals;
	return optionals;
}
} // namespace

namespace Detail
{
void CheckTypeName(Name name, const entt::type_info &info)
{
	CheckOpen("type", name.Text());

	// The overload taking a type_info finds registered types only; resolve<T>() would also return
	// the unnamed node EnTT keeps for every type it has seen.
	if (const entt::meta_type existing = entt::resolve(info))
		throw RegistrationError{std::format(
		    "Reflect: type '{}' is already registered as '{}'", info.name(), existing.name())};

	// EnTT's own check for a duplicate alias is an assertion, absent in release; this one is not.
	// The lookup by ID also finds a name whose hash collides with a different name.
	if (const entt::meta_type existing = entt::resolve(name.Id()))
	{
		if (existing.name() == name.Text())
			throw RegistrationError{std::format(
			    "Reflect: name '{}' is already registered for type '{}'", name.Text(),
			    existing.info().name())};
		throw RegistrationError{std::format(
		    "Reflect: name '{}' hashes to the ID of '{}'; rename one of them", name.Text(),
		    existing.name())};
	}
}


void CheckFieldName(const entt::meta_type &type, Name name)
{
	CheckOpen(type.is_enum() ? "enumerator" : "field", name.Text(), type.name());

	// EnTT replaces a field registered twice under one ID without a word, so a second field of
	// the same name, or of a colliding one, would silently take the first one's place.
	if (const entt::meta_data existing = type.data(name.Id(), false))
	{
		if (existing.name() == name.Text())
			throw RegistrationError{
			    std::format("Reflect: '{}' already has a field '{}'", type.name(), name.Text())};
		throw RegistrationError{std::format(
		    "Reflect: field '{}' of '{}' hashes to the ID of '{}'; rename one of them", name.Text(),
		    type.name(), existing.name())};
	}
}


void CheckEnumeratorCount(const entt::meta_type &type, std::size_t declared)
{
	// By value: two names for one value would otherwise stand in for a value with none.
	std::vector<entt::meta_any> values;
	for (const auto &[id, enumerator] : type.data())
	{
		entt::meta_any value = enumerator.get({});
		if (std::ranges::find(values, value) == values.end())
			values.push_back(std::move(value));
	}
	if (values.size() != declared)
		throw RegistrationError{std::format(
		    "Reflect: enumeration '{}' has {} enumerators registered of the {} it declares",
		    type.name(), values.size(), declared)};
}


void AddOptional(const entt::type_info &info, const OptionalTraits &traits)
{
	Optionals().try_emplace(info.hash(), &traits);
}
} // namespace Detail


RegistrationClosed::RegistrationClosed() noexcept
{
	++Closed();
}


RegistrationClosed::~RegistrationClosed()
{
	--Closed();
}


const OptionalTraits *FindOptional(const entt::meta_type &type)
{
	if (!type)
		return nullptr;
	const auto found = Optionals().find(type.info().hash());
	return found == Optionals().end() ? nullptr : found->second;
}


entt::meta_type RegisteredType(const entt::meta_type &type)
{
	// resolve(type_info) finds registered types only, unlike resolve<T>().
	return type ? entt::resolve(type.info()) : entt::meta_type{};
}


std::optional<Leaf> LeafOf(const entt::meta_type &type)
{
	if (!type)
		return std::nullopt;
	const auto found = Leaves().find(type.info().hash());
	return found == Leaves().end() ? std::nullopt : std::optional<Leaf>{found->second};
}


entt::meta_type Resolve(std::string_view name)
{
	const entt::meta_type type = entt::resolve(IdOf(name));
	return (type && type.name() == name) ? type : entt::meta_type{};
}


Attribute AttributesOf(const entt::meta_type &type)
{
	return type.traits<Attribute>();
}


Attribute AttributesOf(const entt::meta_data &field)
{
	return field.traits<Attribute>();
}


void *AddressOf(const entt::meta_data &field, void *object)
{
	if (!field || object == nullptr)
		return nullptr;
	const FieldDetails *pDetails = field.custom();
	return pDetails != nullptr ? pDetails->address(object) : nullptr;
}


const Limits *LimitsOf(const entt::meta_data &field)
{
	const FieldDetails *pDetails = field.custom();
	return pDetails != nullptr && pDetails->limits ? &*pDetails->limits : nullptr;
}


bool Limits::Allow(double value) const
{
	return std::isfinite(value) && (leastIsOut ? value > least : value >= least) &&
	       (mostIsOut ? value < most : value <= most);
}


std::string Limits::Text() const
{
	// A limit that is a float is said as one: 1.4, not 1.399999976158142.
	const auto text = [](double limit)
	{
		const auto narrow = static_cast<float>(limit);
		return double{narrow} == limit ? std::format("{}", narrow) : std::format("{}", limit);
	};
	const bool hasLeast = std::isfinite(least);
	const bool hasMost = std::isfinite(most);
	if (!hasLeast && !hasMost)
		return "finite";
	if (!hasMost)
		return leastIsOut ? "above " + text(least) : text(least) + " or more";
	if (!hasLeast)
		return mostIsOut ? "below " + text(most) : text(most) + " or less";
	return std::format(
	    "{} {} to {}{}", leastIsOut ? "above" : "from", text(least), mostIsOut ? "below " : "",
	    text(most));
}


std::vector<entt::meta_data> Fields(const entt::meta_type &type, Attribute wanted)
{
	std::vector<entt::meta_data> fields;
	for (const auto &[id, field] : type.data())
	{
		if (HasAll(AttributesOf(field), wanted))
			fields.push_back(field);
	}
	return fields;
}


entt::meta_data FindField(const entt::meta_type &type, std::string_view name)
{
	const entt::meta_data field = type.data(IdOf(name), false);
	return (field && field.name() == name) ? field : entt::meta_data{};
}


std::string_view EnumName(const entt::meta_any &value)
{
	const entt::meta_type type = value.type();
	if (!type || !type.is_enum())
		return {};
	for (const auto &[id, enumerator] : type.data())
	{
		if (enumerator.get({}) == value)
			return enumerator.name();
	}
	return {};
}


entt::meta_any EnumValue(const entt::meta_type &type, std::string_view name)
{
	if (!type.is_enum())
		return {};
	const entt::meta_data enumerator = FindField(type, name);
	return enumerator ? enumerator.get({}) : entt::meta_any{};
}
} // namespace Jettison::Reflect
