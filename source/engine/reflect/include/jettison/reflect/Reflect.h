#pragma once

#include <entt/entt.hpp>

#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <type_traits>
#include <vector>

namespace Jettison::Reflect
{
// Attributes a registered type or field can carry, read by serialisation (Saved), the console
// (Console) and the script host (Script: a type scripts see, every field of it, as an event a handler
// is given or a command a script may be granted to send; docs/scripts.md), and one that marks a Saved
// field as what its class says when YAML gives a value that is not a mapping (Alone: a key track's
// value, whose time and easing most files leave out; serialise/Archive.h), and one for text that is a
// file's virtual path, which a check looks for (File). They are EnTT meta traits under the hood, which
// leaves the user 15 bits of a 32-bit word: the underlying type is 16 bits so a sixteenth attribute is
// a compile error, not a wrapped value.
enum class Attribute : std::uint16_t
{
	None = 0,
	Saved = 1u << 0,
	File = 1u << 1,
	Console = 1u << 3,
	Script = 1u << 4,
	Alone = 1u << 5,
};

constexpr Attribute operator|(Attribute left, Attribute right)
{
	return static_cast<Attribute>(static_cast<std::uint16_t>(left) | static_cast<std::uint16_t>(right));
}

constexpr Attribute operator&(Attribute left, Attribute right)
{
	return static_cast<Attribute>(static_cast<std::uint16_t>(left) & static_cast<std::uint16_t>(right));
}

// Whether every attribute in wanted is in set. HasAll(set, Attribute::None) is true.
constexpr bool HasAll(Attribute set, Attribute wanted)
{
	return (set & wanted) == wanted;
}

// A name in the reflection tables. EnTT keeps the pointer it is given, not a copy, so the text
// must outlive every lookup. The constructor is consteval, which makes that a compile error
// rather than a dangling name: only a constant expression constructs one, and a pointer that is
// a constant expression points at static storage, a string literal or a constexpr array.
// The ID is EnTT's 32-bit FNV-1a of the text, which lives only as long as the program runs: a
// file names a type or a field by its text, never by this ID.
class Name
{
  public:
	consteval Name(const char *text)
	    : m_text{text}, m_id{entt::hashed_string::value(text, std::char_traits<char>::length(text))}
	{
	}

	constexpr const char *Text() const
	{
		return m_text;
	}

	constexpr entt::id_type Id() const
	{
		return m_id;
	}

  private:
	const char *m_text;
	entt::id_type m_id;
};

// What registration throws: a type registered twice, a name another type already has, a field
// name used twice in one type. Each is a defect in start-up code, named in the message.
class RegistrationError : public std::logic_error
{
  public:
	explicit RegistrationError(const std::string &message) : std::logic_error{message}
	{
	}
};

// While one lives, registering a type, or a field or an enumerator through a builder kept from before,
// throws RegistrationError naming it. The tables move as they grow,
// under any thread reading them, so a program that reads them on a second thread registers everything
// at start-up and then holds one.
class RegistrationClosed
{
  public:
	RegistrationClosed() noexcept;

	~RegistrationClosed();

	RegistrationClosed(const RegistrationClosed &) = delete;

	RegistrationClosed &operator=(const RegistrationClosed &) = delete;
};

// What an archive needs to handle a std::optional<T> field: whether it holds a value, a copy of the
// value, and an optional made from one. A field that is optional is one a file may leave out and the
// value still means something, as opposed to a field whose default is what leaving it out means: a
// scene entity's light, which most entities have none of. The value type is any type an archive
// writes, registered with Reflect if it is a class.
struct OptionalTraits
{
	entt::meta_type (*valueType)();
	bool (*hasValue)(const entt::meta_any &optional);
	entt::meta_any (*value)(const entt::meta_any &optional);
	entt::meta_any (*make)(entt::meta_any &value);
};

// The traits for a std::optional type some registered field has, or null for any other type.
const OptionalTraits *FindOptional(const entt::meta_type &type);

// What a field's numbers are held to, each component of a vector and each element of a list alike:
// finite, and from the least to the most, either of which may itself be out. YAML is refused outside
// them, read or written (serialise/Archive.h), and a description says them (serialise/Describe.h).
struct Limits
{
	double least{-std::numeric_limits<double>::infinity()};
	double most{std::numeric_limits<double>::infinity()};
	bool leastIsOut{false};
	bool mostIsOut{false};

	bool Allow(double value) const;

	// "from 0 to 1", "above 0", "0 or more", "from 0 to below 1", "finite".
	std::string Text() const;
};

inline constexpr Limits kFinite{};
inline constexpr Limits kNotNegative{.least = 0.0};
inline constexpr Limits kPositive{.least = 0.0, .leastIsOut = true};
inline constexpr Limits kShare{.least = 0.0, .most = 1.0};

// What is kept with a field: where it is in an object of its type, which is what a reader needs to walk
// an object in place rather than copy each field out and back, as the binary archive does (the UI's
// data models read the presentation's copy of a snapshot through it, every frame; ui/DataModel.h); and
// its limits, if it has any.
struct FieldDetails
{
	void *(*address)(void *object);
	std::optional<Limits> limits;
};

// The field's address in the object, which is of the field's type's owner; null for an object that
// is null, or a field not registered through TypeBuilder::Field.
void *AddressOf(const entt::meta_data &field, void *object);

// The field's limits, or null for one with none.
const Limits *LimitsOf(const entt::meta_data &field);

inline const void *AddressOf(const entt::meta_data &field, const void *object)
{
	return AddressOf(field, const_cast<void *>(object));
}

namespace Detail
{
template <typename T, auto Member> void *MemberAddress(void *object)
{
	return &(static_cast<T *>(object)->*Member);
}

// Throws RegistrationError unless name is free for a type and the type is not registered yet.
void CheckTypeName(Name name, const entt::type_info &info);

// Throws RegistrationError while the tables are closed, or if type already has a field or an
// enumerator by that name.
void CheckFieldName(const entt::meta_type &type, Name name);

// Throws RegistrationError unless the enumeration has declared enumerators registered.
void CheckEnumeratorCount(const entt::meta_type &type, std::size_t declared);

// Records an optional type's traits the first time a field of that type is registered.
void AddOptional(const entt::type_info &info, const OptionalTraits &traits);

template <typename T> struct IsOptional : std::false_type
{
};
template <typename T> struct IsOptional<std::optional<T>> : std::true_type
{
};

template <typename T> struct OptionalOf
{
	using Value = typename T::value_type;

	static entt::meta_type ValueType()
	{
		return entt::resolve<Value>();
	}

	static bool HasValue(const entt::meta_any &optional)
	{
		const T *pOptional = optional.try_cast<T>();
		return pOptional != nullptr && pOptional->has_value();
	}

	static entt::meta_any GetValue(const entt::meta_any &optional)
	{
		return entt::meta_any{**optional.try_cast<T>()};
	}

	static entt::meta_any Make(entt::meta_any &value)
	{
		return entt::meta_any{T{value.cast<Value>()}};
	}

	static constexpr OptionalTraits kTraits{&ValueType, &HasValue, &GetValue, &Make};
};
} // namespace Detail

// Registers T by name, with the fields its builder adds and the attributes given here. A type is
// registered once: a second registration of T, or another type under the same name, throws.
// Registration happens at start-up, before any other thread walks the tables, and is not thread-safe;
// whoever starts such a thread holds a RegistrationClosed.
//
// Fields are member object pointers of T. They are listed in registration order, which is the
// order an archive writes them in. Bases are not reflected: components and definitions are plain
// structs (docs/coding-standards.md, "Components and state").
template <typename T> class TypeBuilder
{
	static_assert(std::is_class_v<T>, "TypeBuilder registers a class; enums go through EnumBuilder");

  public:
	explicit TypeBuilder(Name name, Attribute attributes = Attribute::None) : m_factory{Start(name)}
	{
		m_factory.traits(attributes);
	}

	template <auto Member>
	TypeBuilder &Field(
	    Name name, Attribute attributes = Attribute::None, std::optional<Limits> limits = std::nullopt)
	{
		static_assert(std::is_member_object_pointer_v<decltype(Member)>, "A field is a data member");
		static_assert(std::is_invocable_v<decltype(Member), T &>, "The field is not a member of T");
		Detail::CheckFieldName(entt::resolve<T>(), name);
		using FieldType = std::remove_cvref_t<std::invoke_result_t<decltype(Member), T &>>;
		if constexpr (Detail::IsOptional<FieldType>::value)
			Detail::AddOptional(entt::type_id<FieldType>(), Detail::OptionalOf<FieldType>::kTraits);
		m_factory.template data<Member>(name.Id(), name.Text())
		    .traits(attributes)
		    .template custom<FieldDetails>(FieldDetails{&Detail::MemberAddress<T, Member>, limits});
		return *this;
	}

  private:
	// Constructing a meta_factory adds T to the tables, so the checks run before it exists.
	static entt::meta_factory<T> Start(Name name)
	{
		Detail::CheckTypeName(name, entt::type_id<T>());
		return entt::meta_factory<T>{}.type(name.Id(), name.Text());
	}

	entt::meta_factory<T> m_factory;
};

// Registers an enumeration by name, with each enumerator registered by name, so a file stores
// "Docked" rather than 3 and reordering the enumeration does not change what a file means.
template <typename E> class EnumBuilder
{
	static_assert(std::is_enum_v<E>, "EnumBuilder registers an enumeration");

  public:
	explicit EnumBuilder(Name name) : m_factory{Start(name)}
	{
	}

	template <E Enumerator> EnumBuilder &Value(Name name)
	{
		Detail::CheckFieldName(entt::resolve<E>(), name);
		m_factory.template data<Enumerator>(name.Id(), name.Text());
		return *this;
	}

	// Ends the list: throws RegistrationError naming the enumeration unless exactly declared
	// enumerators are registered. The count is the one declared beside the enumeration, so an
	// enumerator added there and not here is refused at start-up, not by the first save that holds it.
	EnumBuilder &ExpectCount(std::size_t declared)
	{
		Detail::CheckEnumeratorCount(entt::resolve<E>(), declared);
		return *this;
	}

  private:
	static entt::meta_factory<E> Start(Name name)
	{
		Detail::CheckTypeName(name, entt::type_id<E>());
		return entt::meta_factory<E>{}.type(name.Id(), name.Text());
	}

	entt::meta_factory<E> m_factory;
};

template <typename T> TypeBuilder<T> RegisterType(Name name, Attribute attributes = Attribute::None)
{
	return TypeBuilder<T>{name, attributes};
}

template <typename E> EnumBuilder<E> RegisterEnum(Name name)
{
	return EnumBuilder<E>{name};
}

// The registered type a handle names (RegisterType, RegisterEnum), or an empty meta_type for one that
// is not registered: EnTT keeps an unnamed node for every type it has seen, which this does not count.
// A handle taken before its type was registered still points at that node, with no name; the one
// this returns has the registered name.
entt::meta_type RegisteredType(const entt::meta_type &type);

// How a leaf's components are held.
enum class LeafKind : std::uint8_t
{
	Bool,
	Signed,
	Unsigned,
	Float,
	// An entt::entity: its 32-bit identifier, index and version together.
	Entity,
	String,
};

// A type the archives, a script's memory and the console hold whole rather than by registered
// fields: bool, every standard integer type, float, double, GLM's float and double vectors and
// quaternions, entt::entity and std::string. Its value is count components of width bytes, stored
// contiguously in the type's own order (a quaternion's x, y, z then w, as GLM stores it); a string
// has width 0 and is viewed and made as a std::string. The name is the C type a script sees: the
// scalar's own (int32_t, double), or for the rest the suffix of a jettison_ type (vec3, dquat,
// entity, string).
struct Leaf
{
	LeafKind kind;
	std::uint8_t width;
	std::uint8_t count;
	const char *name;

	// The value's components, or null for a meta_any of another type.
	const void *(*view)(const entt::meta_any &value);

	// A value of the type from its components.
	entt::meta_any (*make)(const void *components);
};

// The leaf a type is, or nothing for any other type, an empty one included.
std::optional<Leaf> LeafOf(const entt::meta_type &type);

// The registered type for a name, or an empty meta_type. The name is compared as text as well as
// by hash, so two names whose 32-bit hashes collide do not resolve to each other.
entt::meta_type Resolve(std::string_view name);

// The attributes a registered type or field was given.
Attribute AttributesOf(const entt::meta_type &type);

Attribute AttributesOf(const entt::meta_data &field);

// The fields of a registered type that carry every attribute in wanted, in registration order.
// Fields(type) is all of them. It makes a vector, so what runs once a record, as an archive does, walks
// type.data() instead.
std::vector<entt::meta_data> Fields(const entt::meta_type &type, Attribute wanted = Attribute::None);

// The field of that name, or an empty meta_data. Compared as text, as Resolve is.
entt::meta_data FindField(const entt::meta_type &type, std::string_view name);

// The enumerator's registered name, or an empty view for a value that was not registered (or a
// meta_any that does not hold a registered enumeration).
std::string_view EnumName(const entt::meta_any &value);

template <typename E>
    requires std::is_enum_v<E>
std::string_view EnumName(E value)
{
	return EnumName(entt::meta_any{value});
}

// The enumerator registered under that name in an enumeration's type, or an empty meta_any.
entt::meta_any EnumValue(const entt::meta_type &type, std::string_view name);
} // namespace Jettison::Reflect
