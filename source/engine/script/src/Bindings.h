#pragma once

#include <entt/entt.hpp>

#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#include <jettison/script/ScriptDefinition.h>

namespace Jettison::Script
{
// What a script sees of the game's types is generated from the reflection tables
// (docs/scripts.md). A type registered with Reflect, with Attribute::Script, is laid
// out in a script's linear memory as a C compiler for wasm32 lays out the struct the header
// (Header) declares for it: its fields in registration order, each at its own alignment, the
// struct padded to its widest. The host copies an event into that layout for a handler, and a
// command out of it for the queue, so a script reads and writes plain C structs and nothing crosses
// the boundary but bytes.
//
// A field is laid out as:
//   - a bool, an integer, a float or a double: itself;
//   - a GLM vector or quaternion: its components, as jettison_vec3 and the rest;
//   - an entity: its 32-bit identifier, jettison_entity;
//   - an enumeration registered with Reflect: an unsigned integer of its size, with the
//     enumerators' values as constants;
//   - a std::string: jettison_string, a pointer and a size, the bytes elsewhere in memory;
//   - a class registered with Reflect: its own struct, nested; one of no fields a byte, as C and
//     Rust give an empty struct;
//   - a std::vector of any of these: a pointer to its elements and their count.
// Anything else (a std::optional, a map) is left out of the layout, and the header says so: a
// script does not see it, and a command read from a script leaves it at its default.

// What a layout cannot be made for, or what a script's memory holds that does not read as its
// type: a pointer past the end, a bool that is neither 0 nor 1.
class BindingError : public std::runtime_error
{
  public:
	explicit BindingError(const std::string &message) : std::runtime_error{message}
	{
	}
};

enum class ValueKind : std::uint8_t
{
	Bool,
	Signed,
	Unsigned,
	Float,
	Entity,
	Enum,
	String,
	Struct,
	Array,
};

struct TypeLayout;

// How one value is held: its kind, its size and alignment in a script's memory, and for a leaf its
// components (one for a scalar, three for a glm::dvec3), each of a width in bytes.
struct ValueLayout
{
	ValueKind kind{ValueKind::Struct};
	std::uint32_t size{0};
	std::uint32_t align{1};
	std::uint8_t width{0};
	std::uint8_t count{1};

	// The value's own type, as the engine holds it.
	entt::meta_type type;

	// The C name the header gives it: "int64_t", "jettison_dvec3", "Dock_Box".
	std::string cName;

	// For a Struct, its type's layout; for an Array, its element's.
	const TypeLayout *pStruct{nullptr};
	std::shared_ptr<const ValueLayout> element;
};

struct FieldLayout
{
	entt::meta_data field;
	std::string name;
	std::uint32_t offset{0};
	ValueLayout value;
};

struct TypeLayout
{
	entt::meta_type type;

	// The registered name, "Dock.Landed", and the header's, "Dock_Landed".
	std::string name;
	std::string cName;
	std::uint32_t size{0};
	std::uint32_t align{1};
	std::vector<FieldLayout> fields;

	// The fields a script does not see, by name, with the reason.
	std::vector<std::string> omitted;
};

// The layouts of the types scripts see, made from the reflection tables the first time each is
// asked for and kept for the run; registration is over by the time any script loads. Not
// thread-safe, as the tables' readers are not.
class Bindings
{
  public:
	// Throws BindingError for a type that is not a class registered with Reflect, or one that holds
	// itself.
	const TypeLayout &Layout(const entt::meta_type &type);

	// The bytes a value needs in a script's memory: its struct, then what its strings and arrays
	// point at, each at its alignment. What Write fills.
	std::uint32_t SizeOf(const TypeLayout &layout, const void *pObject) const;

	// Writes the object into memory at offset, its struct first and the bytes its fields point at
	// after it, within SizeOf(layout, pObject) bytes. Pointers are offsets in memory, as a script
	// sees them. Throws BindingError for a value that does not fit: an enumerator not registered, or
	// a size past 32 bits.
	void Write(
	    const TypeLayout &layout, const void *pObject, std::span<std::byte> memory,
	    std::uint32_t offset) const;

	// Reads the struct at offset in memory into the object, which is of the layout's type. Fields
	// the layout leaves out keep their values. Throws BindingError naming the field for a pointer or
	// a struct out of memory's bounds, a bool that is not 0 or 1, an enumerator not registered, or
	// strings and arrays that read more bytes in all than memory holds, as pointers sharing bytes
	// would; the object may then be part written.
	void Read(
	    const TypeLayout &layout, std::span<const std::byte> memory, std::uint32_t offset,
	    void *pObject) const;

  private:
	ValueLayout ValueOf(const entt::meta_type &type, std::string_view path);

	// Keyed by EnTT's type hash; looked up and never iterated for an outcome.
	std::map<entt::id_type, std::unique_ptr<TypeLayout>> m_layouts;

	// The types being laid out, to refuse one that holds itself.
	std::vector<entt::id_type> m_making;
};

// The custom section a module built against the bindings carries the layout identifier of each type
// they declare in, a line of the type's registered name, a space and the identifier in sixteen hex
// digits, so the host can refuse a module built against another layout of a type it uses.
inline constexpr std::string_view kLayoutsSection = "jettison_layouts";

// A type's layout identifier: a hash of what the header declares for it and every type it holds, so
// a change to a field's name, order, type or offset, to an enumerator, or to a nested layout changes
// it.
std::uint64_t LayoutIdentifier(const TypeLayout &layout);

// A type's line in the layouts' section, before its newline: "Test.Ping 0123456789abcdef".
std::string LayoutLine(const TypeLayout &layout);

// The C header a script author compiles against: the host's imports, every type given (and every
// type their fields hold), in name order, each with its size and offsets asserted, an import to send
// each command given, and one to read each component given from the newest snapshot. Commands and
// components are among the types; each is declared once. Generated, so the same tables give the
// same text. It ends with the layouts' section (kLayoutsSection).
std::string Header(
    Bindings &bindings, std::span<const entt::meta_type> types,
    std::span<const entt::meta_type> commands, std::span<const entt::meta_type> reads = {});

// The same, as a Rust module (jettison_script.rs) for a script written in Rust: the same names, the
// same layouts asserted, the imports in an extern block, a safe function over each, and the same
// layouts' section.
std::string RustModule(
    Bindings &bindings, std::span<const entt::meta_type> types,
    std::span<const entt::meta_type> commands, std::span<const entt::meta_type> reads = {});

// A function a mod offers others: its shapes, null for nothing.
struct OfferLayout
{
	std::string name;
	const TypeLayout *pTakes{nullptr};
	const TypeLayout *pAnswers{nullptr};

	// An event's or a value's shape is what it takes.
	OfferKind kind{OfferKind::Function};
};

// What another mod's script has it by: the import that calls a function, which is the capability that
// grants it, "call:tally/add", and "hear:tally/changed" for an event. Values are in no script's reach.
std::string OfferImport(std::string_view mod, const OfferLayout &offer);

// Its line in the layouts' section of what is built against its mod's bindings, before its
// newline: its import, and an identifier that changes with either shape.
std::string OfferLine(std::string_view import, const OfferLayout &offer);

// What a script of another mod's is built against beside Header's or RustModule's text: an import for
// each function the mod offers, a safe function over each in Rust, and the lines of the layouts'
// section for those and for the events it tells.
std::string LibraryHeader(std::string_view mod, std::span<const OfferLayout> offers);

std::string LibraryRustModule(std::string_view mod, std::span<const OfferLayout> offers);

// The object a meta_any holds: what the layouts read and write through. The mutable one is for an
// any that owns its object or refers to it mutably, as a value the host constructs does.
inline const void *ObjectOf(const entt::meta_any &value)
{
	return value.base().data();
}

inline void *ObjectOf(entt::meta_any &value)
{
	return const_cast<void *>(value.base().data());
}

// The prefixes of the imports, and the capabilities granting them, that send a command and read a
// component, before the type's registered name.
inline constexpr std::string_view kSendPrefix = "send:";
inline constexpr std::string_view kReadPrefix = "read:";
inline constexpr std::string_view kFindPrefix = "find:";

// The import a script sends a command of the type with, which is also the capability that grants
// it: "send:Dock.RequestBerth".
std::string SendImport(const entt::meta_type &command);

// The import a script reads an entity's copy of a component with, and the capability that grants
// it: "read:Dock.Platform".
std::string ReadImport(const entt::meta_type &component);

// "find:<component's registered name>", likewise.
std::string FindImport(const entt::meta_type &component);
} // namespace Jettison::Script
