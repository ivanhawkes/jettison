#include "Bindings.h"

#include <jettison/core/Bytes.h>
#include <jettison/core/Hash.h>
#include <jettison/math/Integer.h>
#include <jettison/reflect/Reflect.h>

#include "Severities.h"

#include <algorithm>
#include <bit>
#include <cstring>
#include <format>
#include <limits>
#include <optional>
#include <set>
#include <string>

namespace Jettison::Script
{
// A script's memory is little-endian, and the host copies leaves into it byte for byte.
static_assert(std::endian::native == std::endian::little);

namespace
{
// A wasm32 pointer and a count, as jettison_string and every array are.
constexpr std::uint32_t kSpanSize = 8;
constexpr std::uint32_t kSpanAlign = 4;


std::uint32_t AlignUp(std::uint64_t value, std::uint32_t align)
{
	const std::uint64_t aligned = Math::AlignUp(value, std::uint64_t{align});
	if (aligned > std::numeric_limits<std::uint32_t>::max())
		throw BindingError{"Script: a value is larger than a script's 4 GiB of memory"};
	return static_cast<std::uint32_t>(aligned);
}


// Of a type's registered name, or of a mod's or a function's.
std::string CName(std::string_view registered)
{
	std::string name{registered};
	std::ranges::replace_if(
	    name, [](char c)
	    { return !((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9')); }, '_');
	return name;
}

ValueKind KindOf(Reflect::LeafKind kind)
{
	switch (kind)
	{
		case Reflect::LeafKind::Bool: return ValueKind::Bool;
		case Reflect::LeafKind::Signed: return ValueKind::Signed;
		case Reflect::LeafKind::Unsigned: return ValueKind::Unsigned;
		case Reflect::LeafKind::Float: return ValueKind::Float;
		case Reflect::LeafKind::Entity: return ValueKind::Entity;
		case Reflect::LeafKind::String: return ValueKind::String;
	}
	return ValueKind::Unsigned;
}


// A pointer and a count read from a script, checked against its memory: count elements of size
// bytes each from the pointer. The arithmetic is 64-bit, so a count that would wrap does not.
std::span<const std::byte> Extent(
    std::span<const std::byte> memory, std::uint32_t pointer, std::uint32_t count, std::uint32_t size,
    std::string_view path)
{
	const std::uint64_t bytes = std::uint64_t{count} * size;
	if (pointer > memory.size() || bytes > memory.size() - pointer)
		throw BindingError{std::format(
		    "Script: {}: {} bytes at {} are past the end of the script's {} bytes of memory", path,
		    bytes, pointer, memory.size())};
	return memory.subspan(pointer, static_cast<std::size_t>(bytes));
}


std::uint32_t LoadU32(std::span<const std::byte> memory, std::uint32_t offset)
{
	std::uint32_t value = 0;
	std::memcpy(&value, memory.data() + offset, sizeof(value));
	return value;
}


void StoreU32(std::span<std::byte> memory, std::uint32_t offset, std::uint32_t value)
{
	std::memcpy(memory.data() + offset, &value, sizeof(value));
}


std::uint32_t Count32(std::size_t count, std::string_view path)
{
	if (count > std::numeric_limits<std::uint32_t>::max())
		throw BindingError{std::format("Script: {}: {} is too many for a 32-bit count", path, count)};
	return static_cast<std::uint32_t>(count);
}


// An enumerator's value as an integer of the enumeration's size, and back; by its bytes, so an
// enumeration of any underlying type reads the same way.
std::uint64_t EnumBits(const void *pValue, std::uint32_t size)
{
	std::uint64_t bits = 0;
	std::memcpy(&bits, pValue, size);
	return bits;
}


bool IsEnumerator(const entt::meta_type &type, std::uint64_t bits)
{
	for (const auto &[id, enumerator] : type.data())
	{
		const entt::meta_any value = enumerator.get({});
		if (EnumBits(ObjectOf(value), static_cast<std::uint32_t>(type.size_of())) == bits)
			return true;
	}
	return false;
}


// Out-of-line bytes: what a value's strings and arrays need after its struct.
std::uint64_t Extra(const ValueLayout &value, const void *pValue);


std::uint64_t ExtraOfStruct(const TypeLayout &layout, const void *pObject)
{
	std::uint64_t extra = 0;
	for (const FieldLayout &field : layout.fields)
		extra += Extra(field.value, Reflect::AddressOf(field.field, pObject));
	return extra;
}


std::uint64_t Extra(const ValueLayout &value, const void *pValue)
{
	switch (value.kind)
	{
		case ValueKind::String: return static_cast<const std::string *>(pValue)->size();
		case ValueKind::Struct: return ExtraOfStruct(*value.pStruct, pValue);
		case ValueKind::Array:
		{
			entt::meta_sequence_container elements =
			    value.type.from_void(pValue).as_sequence_container();

			// The elements' block at its alignment, then what each element points at.
			std::uint64_t extra =
			    value.element->align - 1 + std::uint64_t{elements.size()} * value.element->size;
			const ValueKind kind = value.element->kind;
			if (kind == ValueKind::String || kind == ValueKind::Struct || kind == ValueKind::Array)
				for (const entt::meta_any element : elements)
					extra += Extra(*value.element, ObjectOf(element));
			return extra;
		}
		default: return 0;
	}
}

// Writes values into a block, its struct at the front and the rest bumped along after it.
class Writer
{
  public:
	Writer(std::span<std::byte> memory, std::uint32_t next, std::uint32_t end)
	    : m_memory{memory}, m_next{next}, m_end{end}
	{
	}


	void Struct(const TypeLayout &layout, const void *pObject, std::uint32_t at)
	{
		for (const FieldLayout &field : layout.fields)
			Value(field.value, Reflect::AddressOf(field.field, pObject), at + field.offset, field.name);
	}

  private:
	std::uint32_t Take(std::uint64_t bytes, std::uint32_t align)
	{
		const std::uint32_t at = AlignUp(m_next, align);
		if (bytes > m_end - std::min(at, m_end))
			throw BindingError{"Script: a value outgrew the block sized for it"};
		m_next = at + static_cast<std::uint32_t>(bytes);
		return at;
	}


	void Value(const ValueLayout &value, const void *pValue, std::uint32_t at, std::string_view path)
	{
		std::byte *pAt = m_memory.data() + at;
		switch (value.kind)
		{
			case ValueKind::Bool:
			case ValueKind::Signed:
			case ValueKind::Unsigned:
			case ValueKind::Float:
			case ValueKind::Entity: std::memcpy(pAt, pValue, value.size); return;
			case ValueKind::Enum:
				if (!IsEnumerator(value.type, EnumBits(pValue, value.size)))
					throw BindingError{std::format(
					    "Script: {}: the value is not an enumerator registered for '{}'", path,
					    value.type.name())};
				std::memcpy(pAt, pValue, value.size);
				return;
			case ValueKind::String:
			{
				const auto &text = *static_cast<const std::string *>(pValue);
				const std::uint32_t size = Count32(text.size(), path);
				const std::uint32_t data = Take(size, 1);
				std::memcpy(m_memory.data() + data, text.data(), size);
				StoreU32(m_memory, at, size == 0 ? 0 : data);
				StoreU32(m_memory, at + 4, size);
				return;
			}
			case ValueKind::Struct: Struct(*value.pStruct, pValue, at); return;
			case ValueKind::Array:
			{
				entt::meta_sequence_container elements =
				    value.type.from_void(pValue).as_sequence_container();
				const std::uint32_t count = Count32(elements.size(), path);
				const std::uint32_t data =
				    Take(std::uint64_t{count} * value.element->size, value.element->align);
				std::uint32_t index = 0;
				for (const entt::meta_any element : elements)
				{
					Value(
					    *value.element, ObjectOf(element), data + index * value.element->size,
					    std::format("{}[{}]", path, index));
					++index;
				}
				StoreU32(m_memory, at, count == 0 ? 0 : data);
				StoreU32(m_memory, at + 4, count);
				return;
			}
		}
	}

	std::span<std::byte> m_memory;
	std::uint32_t m_next;
	std::uint32_t m_end;
};

class Reader
{
  public:
	explicit Reader(std::span<const std::byte> memory) : m_memory{memory}, m_left{memory.size()}
	{
	}


	void Struct(const TypeLayout &layout, std::uint32_t at, void *pObject, std::string_view path)
	{
		for (const FieldLayout &field : layout.fields)
			Value(
			    field.value, at + field.offset, Reflect::AddressOf(field.field, pObject),
			    std::format("{}.{}", path, field.name));
	}

  private:
	void Value(const ValueLayout &value, std::uint32_t at, void *pValue, const std::string &path)
	{
		const std::byte *pAt = m_memory.data() + at;
		switch (value.kind)
		{
			case ValueKind::Bool:
				if (std::to_integer<std::uint8_t>(*pAt) > 1)
					throw BindingError{
					    std::format("Script: {}: {} is not a bool", path, std::to_integer<int>(*pAt))};
				std::memcpy(pValue, pAt, value.size);
				return;
			case ValueKind::Signed:
			case ValueKind::Unsigned:
			case ValueKind::Float:
			case ValueKind::Entity: std::memcpy(pValue, pAt, value.size); return;
			case ValueKind::Enum:
			{
				const std::uint64_t bits = EnumBits(pAt, value.size);
				if (!IsEnumerator(value.type, bits))
					throw BindingError{std::format(
					    "Script: {}: {} is not an enumerator of '{}'", path, bits, value.type.name())};
				std::memcpy(pValue, pAt, value.size);
				return;
			}
			case ValueKind::String:
			{
				const std::span<const std::byte> bytes =
				    Extent(m_memory, LoadU32(m_memory, at), LoadU32(m_memory, at + 4), 1, path);
				Spend(bytes.size(), path);
				static_cast<std::string *>(pValue)->assign(Core::AsText(bytes));
				return;
			}
			case ValueKind::Struct: Struct(*value.pStruct, at, pValue, path); return;
			case ValueKind::Array:
			{
				const std::uint32_t data = LoadU32(m_memory, at);
				const std::uint32_t count = LoadU32(m_memory, at + 4);

				// Checked whole before anything is added, so a wild count allocates nothing.
				Extent(m_memory, data, count, value.element->size, path);
				Spend(std::uint64_t{count} * std::max(value.element->size, 1U), path);
				entt::meta_sequence_container elements =
				    value.type.from_void(pValue).as_sequence_container();
				elements.clear();
				const entt::meta_type type = elements.value_type();
				for (std::uint32_t index = 0; index < count; ++index)
				{
					entt::meta_any element = type.construct();
					Value(
					    *value.element, data + index * value.element->size, ObjectOf(element),
					    std::format("{}[{}]", path, index));
					if (!elements.insert(elements.end(), std::move(element)))
						throw BindingError{
						    std::format("Script: {}: the element could not be added", path)};
				}
				return;
			}
		}
	}


	// Strings and arrays may point at the same bytes, so each read is paid for from the memory's
	// size: a value cannot make the host copy more than the script's memory could hold apart.
	void Spend(std::uint64_t bytes, std::string_view path)
	{
		if (bytes > m_left)
			throw BindingError{std::format(
			    "Script: {}: the value reads more than the script's {} bytes of memory", path,
			    m_memory.size())};
		m_left -= bytes;
	}

	std::span<const std::byte> m_memory;
	std::uint64_t m_left;
};
} // namespace


ValueLayout Bindings::ValueOf(const entt::meta_type &type, std::string_view path)
{
	ValueLayout value;
	value.type = type;
	const std::optional<Reflect::Leaf> leaf = Reflect::LeafOf(type);
	if (leaf && leaf->kind == Reflect::LeafKind::String)
	{
		value.kind = ValueKind::String;
		value.size = kSpanSize;
		value.align = kSpanAlign;
		value.cName = "jettison_string";
		return value;
	}
	if (leaf)
	{
		value.kind = KindOf(leaf->kind);
		value.width = leaf->width;
		value.count = leaf->count;
		value.size = std::uint32_t{leaf->width} * leaf->count;
		value.align = leaf->width;

		// A scalar is the C type itself; a vector, a quaternion or an entity is a jettison_ type.
		value.cName = leaf->count == 1 && leaf->kind != Reflect::LeafKind::Entity
		                  ? std::string{leaf->name}
		                  : std::format("jettison_{}", leaf->name);
		return value;
	}
	if (type.is_enum() && Reflect::RegisteredType(type))
	{
		const auto size = static_cast<std::uint32_t>(type.size_of());
		value.kind = ValueKind::Enum;
		value.width = static_cast<std::uint8_t>(size);
		value.size = size;
		value.align = size;
		value.cName = CName(type.name());
		return value;
	}
	if (type.is_sequence_container() && !Reflect::FindOptional(type))
	{
		// The element type is the container's, which only an object of the type says.
		const entt::meta_any made = type.construct();
		const entt::meta_type elementType = made.as_sequence_container().value_type();
		auto pElement = std::make_shared<ValueLayout>(ValueOf(elementType, std::format("{}[]", path)));
		value.kind = ValueKind::Array;
		value.size = kSpanSize;
		value.align = kSpanAlign;
		value.cName = std::format("jettison_array_{}", pElement->cName);
		value.element = std::move(pElement);
		return value;
	}
	if (type.is_class() && Reflect::RegisteredType(type))
	{
		const TypeLayout &nested = Layout(type);
		value.kind = ValueKind::Struct;
		value.size = nested.size;
		value.align = nested.align;
		value.cName = nested.cName;
		value.pStruct = &nested;
		return value;
	}
	throw BindingError{std::format(
	    "Script: {}: type '{}' is not one a script's memory holds", path, type.info().name())};
}


const TypeLayout &Bindings::Layout(const entt::meta_type &type)
{
	if (!type || !type.is_class() || !Reflect::RegisteredType(type))
		throw BindingError{std::format(
		    "Script: '{}' is not a class registered with Reflect", type ? type.info().name() : "")};
	const entt::id_type id = type.info().hash();
	if (const auto found = m_layouts.find(id); found != m_layouts.end())
		return *found->second;
	if (std::ranges::find(m_making, id) != m_making.end())
		throw BindingError{std::format("Script: '{}' holds itself", type.name())};
	m_making.push_back(id);

	auto pLayout = std::make_unique<TypeLayout>();
	pLayout->type = type;
	pLayout->name = std::string{type.name()};
	pLayout->cName = CName(type.name());
	std::uint64_t offset = 0;
	for (const entt::meta_data &field : Reflect::Fields(type))
	{
		const std::string name{field.name()};
		const std::string path = std::format("{}.{}", type.name(), name);

		// A field the layout cannot hold is left out, and said to be.
		ValueLayout value;
		try
		{
			value = ValueOf(field.type(), path);
		}
		catch (const BindingError &)
		{
			if (std::ranges::find(m_making, field.type().info().hash()) != m_making.end())
			{
				m_making.pop_back();
				throw;
			}
			pLayout->omitted.push_back(std::format("{} ({})", name, field.type().info().name()));
			continue;
		}
		const std::uint32_t at = AlignUp(offset, value.align);
		pLayout->align = std::max(pLayout->align, value.align);
		offset = std::uint64_t{at} + value.size;
		pLayout->fields.push_back({field, name, at, std::move(value)});
	}
	// A struct of no fields is a byte in C and in Rust, which the generated headers declare it as.
	pLayout->size = AlignUp(std::max<std::uint64_t>(offset, 1), pLayout->align);
	m_making.pop_back();
	return *m_layouts.emplace(id, std::move(pLayout)).first->second;
}


std::uint32_t Bindings::SizeOf(const TypeLayout &layout, const void *pObject) const
{
	const std::uint64_t total = std::uint64_t{layout.size} + ExtraOfStruct(layout, pObject);
	if (total > std::numeric_limits<std::uint32_t>::max())
		throw BindingError{std::format("Script: a '{}' is larger than a script's memory", layout.name)};
	return static_cast<std::uint32_t>(total);
}


void Bindings::Write(
    const TypeLayout &layout, const void *pObject, std::span<std::byte> memory,
    std::uint32_t offset) const
{
	const std::uint32_t size = SizeOf(layout, pObject);
	if (offset > memory.size() || size > memory.size() - offset)
		throw BindingError{std::format(
		    "Script: {} bytes for a '{}' at {} are past the end of memory", size, layout.name, offset)};
	std::memset(memory.data() + offset, 0, size);
	Writer writer{memory, offset + layout.size, offset + size};
	writer.Struct(layout, pObject, offset);
}


void Bindings::Read(
    const TypeLayout &layout, std::span<const std::byte> memory, std::uint32_t offset,
    void *pObject) const
{
	Extent(memory, offset, 1, layout.size, layout.name);
	Reader reader{memory};
	reader.Struct(layout, offset, pObject, layout.name);
}


std::string SendImport(const entt::meta_type &command)
{
	return std::format("{}{}", kSendPrefix, command.name());
}


std::string ReadImport(const entt::meta_type &component)
{
	return std::format("{}{}", kReadPrefix, component.name());
}


std::string FindImport(const entt::meta_type &component)
{
	return std::format("{}{}", kFindPrefix, component.name());
}

namespace
{
// Declares what a header needs before a type: the structs its fields hold and the arrays of them,
// each once, depth first so each is declared before it is used.
class HeaderWriter
{
  public:
	void Type(const TypeLayout &layout)
	{
		if (!m_declared.insert(layout.cName).second)
			return;
		for (const FieldLayout &field : layout.fields)
			Needs(field.value);

		m_text += std::format("/* {} */\n", layout.name);
		m_text += std::format("typedef struct {}\n{{\n", layout.cName);
		for (const FieldLayout &field : layout.fields)
			m_text += std::format("\t{} {};\n", field.value.cName, field.name);
		if (layout.fields.empty())
			m_text += "\tuint8_t unused_;\n";
		for (const std::string &omitted : layout.omitted)
			m_text += std::format("\t/* {}: not seen by scripts */\n", omitted);
		m_text += std::format("}} {};\n", layout.cName);
		m_text += std::format(
		    "_Static_assert(sizeof({}) == {}, \"{} is laid out as the host lays it out\");\n",
		    layout.cName, layout.size, layout.name);
		for (const FieldLayout &field : layout.fields)
			m_text += std::format(
			    "_Static_assert(offsetof({}, {}) == {}, \"{}.{}\");\n", layout.cName, field.name,
			    field.offset, layout.name, field.name);
		m_text += "\n";
	}


	std::string Take()
	{
		return std::move(m_text);
	}

  private:
	void Needs(const ValueLayout &value)
	{
		if (value.kind == ValueKind::Struct)
			Type(*value.pStruct);
		else if (value.kind == ValueKind::Enum)
			Enum(value);
		else if (value.kind == ValueKind::Array)
		{
			Needs(*value.element);
			if (m_declared.insert(value.cName).second)
				m_text += std::format(
				    "typedef struct {0}\n{{\n\tconst {1} *data;\n\tuint32_t size;\n}} {0};\n\n",
				    value.cName, value.element->cName);
		}
	}


	void Enum(const ValueLayout &value)
	{
		if (!m_declared.insert(value.cName).second)
			return;
		m_text += std::format("/* {} */\n", value.type.name());
		m_text += std::format("typedef uint{}_t {};\n", value.size * 8, value.cName);
		for (const auto &[id, enumerator] : value.type.data())
		{
			const entt::meta_any held = enumerator.get({});
			m_text += std::format(
			    "#define {}_{} (({}){}u)\n", value.cName, enumerator.name(), value.cName,
			    EnumBits(ObjectOf(held), value.size));
		}
		m_text += "\n";
	}

	std::set<std::string, std::less<>> m_declared;
	std::string m_text;
};

constexpr std::string_view kPreamble =
    R"(/* The host API for Jettison's scripts, generated from the reflection tables of the game that wrote
 * it (Script::Header): the imports a script may be granted, and the game's types a script sees,
 * laid out as the host copies them in and out of a script's memory. Do not edit it; write it again
 * from the game, which the shell does with its console's "script_bindings <directory>".
 *
 * A script is a wasm32 module, compiled freestanding: clang --target=wasm32 -ffreestanding
 * -nostdlib, linked with wasm-ld --no-entry. Its handlers and inputs are exported by name
 * (JETTISON_EXPORT), and its definition (defs/scripts/<name>.yaml) names them, with what it is
 * granted. A module that imports what it is not granted is refused as it loads. */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define JETTISON_IMPORT(name) __attribute__((import_module("jettison"), import_name(name)))
#define JETTISON_EXPORT(name) __attribute__((export_name(name)))

typedef uint32_t jettison_entity;
#define JETTISON_NO_ENTITY ((jettison_entity)0xffffffffu)

/* A string's bytes, not terminated, and their count. An event's strings are the host's copy, valid
 * for the handler's call. */
typedef struct jettison_string
{
	const char *data;
	uint32_t size;
} jettison_string;
#define JETTISON_STRING(literal) ((jettison_string){(literal), sizeof(literal) - 1})

typedef struct jettison_vec2 { float x, y; } jettison_vec2;
typedef struct jettison_vec3 { float x, y, z; } jettison_vec3;
typedef struct jettison_vec4 { float x, y, z, w; } jettison_vec4;
typedef struct jettison_dvec2 { double x, y; } jettison_dvec2;
typedef struct jettison_dvec3 { double x, y, z; } jettison_dvec3;
typedef struct jettison_dvec4 { double x, y, z, w; } jettison_dvec4;
typedef struct jettison_quat { float x, y, z, w; } jettison_quat;
typedef struct jettison_dquat { double x, y, z, w; } jettison_dquat;

)";

// The C bindings after the severities (kScriptSeverities).
constexpr std::string_view kPreambleAfterSeverities = R"(
/* Granted by "log": a line in the game's log, under the script's name. */
JETTISON_IMPORT("log") void jettison_log(int32_t severity, const char *text, uint32_t size);

/* For a script that answers inputs, and only while it answers one: the option's input of that name,
 * as the game works it out. A name the game does not know traps. */
JETTISON_IMPORT("input") double jettison_input(const char *name, uint32_t size);

/* Granted by "store": keeps the bytes under the key, for this script alone and in the game's saves,
 * in whatever encoding the script chooses; no bytes take the key away. A store past the script's
 * keys or bytes traps, as does one while it answers an input. */
JETTISON_IMPORT("store")
void jettison_store(const char *key, uint32_t key_size, const void *data, uint32_t size);
/* Granted by "store": copies what is kept under the key into the buffer, as much as fits, and returns
 * how many bytes are kept, or -1 for none. */
JETTISON_IMPORT("load")
int32_t jettison_load(const char *key, uint32_t key_size, void *buffer, uint32_t capacity);

/* Granted by "settings", for a handler: the same as jettison_store and jettison_load, but kept for the
 * player, apart from every save, and shared by this mod's scripts alone. */
JETTISON_IMPORT("setting_store")
void jettison_setting_store(const char *key, uint32_t key_size, const void *data, uint32_t size);
JETTISON_IMPORT("setting_load")
int32_t jettison_setting_load(const char *key, uint32_t key_size, void *buffer, uint32_t capacity);

/* Granted by "time", for a handler: presentation's seconds since the run began, the same all through a
 * frame, and the step the newest snapshot is after. */
JETTISON_IMPORT("time_seconds") double jettison_time_seconds(void);
JETTISON_IMPORT("time_step") uint64_t jettison_time_step(void);
/* Granted by "time", for a handler: starts a timer of that name, or starts it again, heard as Time.Due once
 * that many seconds have gone, 0.1 at the least, and again each time they have if it repeats. One past
 * the timers a script may have traps. */
JETTISON_IMPORT("timer_start")
void jettison_timer_start(const char *name, uint32_t size, double seconds, int32_t repeats);
JETTISON_IMPORT("timer_stop") void jettison_timer_stop(const char *name, uint32_t size);

/* Granted by "ui", for a handler: a screen of this script's own mod, a document in the mod's own files,
 * read for what the script sets by a data model of the script's name. A refusal traps.
 *
 * Opens a document over the game, for an empty place, or in the place the game gives by that name. 1
 * once it is open, and 0 where it is not and the script should go on: there are no screens (a server),
 * the player has just put the mod's away, too many are open, or the place is not given or is taken. */
JETTISON_IMPORT("ui_open")
int32_t jettison_ui_open(const char *document, uint32_t size, const char *place, uint32_t place_size);
JETTISON_IMPORT("ui_close") void jettison_ui_close(const char *document, uint32_t size);
/* Sets what the documents show under a name: "title", or "bids.who" for the row of the list "bids",
 * counted from 0. The row is passed over for a name in no list. */
JETTISON_IMPORT("ui_text")
void jettison_ui_text(
    const char *name, uint32_t size, uint32_t row, const char *text, uint32_t text_size);
JETTISON_IMPORT("ui_number")
void jettison_ui_number(const char *name, uint32_t size, uint32_t row, double number);
JETTISON_IMPORT("ui_flag")
void jettison_ui_flag(const char *name, uint32_t size, uint32_t row, int32_t flag);
/* How many rows a list has: those past it go, and those it gains are empty. */
JETTISON_IMPORT("ui_rows") void jettison_ui_rows(const char *list, uint32_t size, uint32_t count);

/* Granted by "midi", for a handler of a script under ui/scripts alone: the instruments the player has, by
 * the ports the game offers. Where there is no MIDI, or the player keeps it from the mod, there are no
 * ports and nothing opens or is sent, and the script goes on. A refusal traps.
 *
 * The name of a port there is now, by its place from 0, as much as fits: its size, or -1 past the last. */
JETTISON_IMPORT("midi_port")
int32_t jettison_midi_port(uint32_t index, char *buffer, uint32_t capacity);
/* Listens and sends to the port of that name from now on, each time it is plugged in: one the player has
 * chosen, and no other. The number to call it by, or -1. Midi.Port says at once, and each time that
 * changes, whether it is there. */
JETTISON_IMPORT("midi_open") int32_t jettison_midi_open(const char *name, uint32_t size);
/* How fast the port is sent system exclusive messages: so many bytes at a time, 1024 at the most, so many
 * seconds from one such piece to the next, and from one message's end to the next one's beginning. Unasked
 * it is what a cable carries, 28 bytes each 0.00896, and 0 between messages. */
JETTISON_IMPORT("midi_pace")
void jettison_midi_pace(uint32_t port, uint32_t piece, double every, double between);
/* Sends a whole message, a note or a system exclusive one of any length, in its turn and in no time of
 * the script's. Its number, of which Midi.Sent says when it has gone; or 0 where too many wait. */
JETTISON_IMPORT("midi_send")
uint32_t jettison_midi_send(uint32_t port, const uint8_t *message, uint32_t size);
/* Sends one that is answered, once whatever was asked before at the port has been, by whichever mod.
 * What answers it is told by how it begins: each from its F0, one after the other, with FF for any data
 * byte. One of the last ones ends the question; after one of the more ones others come. It is given up
 * once nothing has come for so many seconds, since it was sent or since the last answer; and asked so
 * many times in all while nothing has come at all. Its number, which Midi.Answered has; or 0. */
JETTISON_IMPORT("midi_ask")
uint32_t jettison_midi_ask(
    uint32_t port, const uint8_t *message, uint32_t size, const uint8_t *last, uint32_t last_size,
    const uint8_t *more, uint32_t more_size, double seconds, uint32_t tries);
/* Stops what is sent or asked by that number. An instrument half way through one is told its end. */
JETTISON_IMPORT("midi_stop") void jettison_midi_stop(uint32_t number);
/* While the script hears Midi.Heard or Midi.Answered: copies the message's bytes from a place on, as many
 * as fit, and returns how many that was. */
JETTISON_IMPORT("midi_read")
uint32_t jettison_midi_read(uint32_t from, uint8_t *buffer, uint32_t capacity);
/* How many bytes of what is sent have gone; and have come at a port of a message that has not ended. */
JETTISON_IMPORT("midi_gone") uint32_t jettison_midi_gone(uint32_t number);
JETTISON_IMPORT("midi_coming") uint32_t jettison_midi_coming(uint32_t port);

/* Granted by "files", for a handler of a script under ui/scripts alone: files in a folder of the mod's own
 * among the player's, by a name of letters, digits, spaces and -_.() of 64 at the most; any other traps.
 *
 * Writes one whole, in place of one of that name. 1, or 0 where the mod has all it may have. */
JETTISON_IMPORT("file_write")
int32_t jettison_file_write(const char *name, uint32_t name_size, const void *data, uint32_t size);
/* Copies a file's bytes from a place on, as many as fit: the file's size, or -1 for none of that name. */
JETTISON_IMPORT("file_read")
int32_t jettison_file_read(
    const char *name, uint32_t name_size, uint32_t from, void *buffer, uint32_t capacity);
/* The name of one of the mod's files, by its place from 0, as much as fits: its size, or -1 past the
 * last. */
JETTISON_IMPORT("file_name")
int32_t jettison_file_name(uint32_t index, char *buffer, uint32_t capacity);

/* For a handler of a script whose definition lists what it tells: an event of its own by its name, of the
 * type listed, to each script that hears it, after every other event of the frame. Its value is copied. */
JETTISON_IMPORT("tell") void jettison_tell(const char *name, uint32_t size, const void *value);
/* The same for what its definition publishes: what every mod's documents show from now on by its name. */
JETTISON_IMPORT("publish") void jettison_publish(const char *name, uint32_t size, const void *value);

)";
} // namespace

namespace
{
// The layouts of the types, each once, in name order: what both the header and the module declare.
std::vector<const TypeLayout *> Sorted(Bindings &bindings, std::span<const entt::meta_type> types)
{
	std::vector<const TypeLayout *> layouts;
	for (const entt::meta_type &type : types)
		layouts.push_back(&bindings.Layout(type));
	std::ranges::sort(layouts, {}, &TypeLayout::name);
	const auto [first, last] = std::ranges::unique(layouts);
	layouts.erase(first, last);
	return layouts;
}


// The types, the commands and the components read, together: what the bindings declare.
std::vector<entt::meta_type> All(
    std::span<const entt::meta_type> types, std::span<const entt::meta_type> commands,
    std::span<const entt::meta_type> reads)
{
	std::vector<entt::meta_type> all{types.begin(), types.end()};
	all.insert(all.end(), commands.begin(), commands.end());
	all.insert(all.end(), reads.begin(), reads.end());
	return all;
}


bool Borrows(const ValueLayout &value);


// Whether a type holds a string or an array, directly or in a struct it holds.
bool Borrows(const TypeLayout &layout)
{
	return std::ranges::any_of(
	    layout.fields, [](const FieldLayout &field) { return Borrows(field.value); });
}


// Whether a value points into memory it does not own, a string or an array, or holds one that does:
// its Rust type has that memory's lifetime, 'a, so safe code keeps it no longer than the memory.
bool Borrows(const ValueLayout &value)
{
	return value.kind == ValueKind::String || value.kind == ValueKind::Array ||
	       (value.kind == ValueKind::Struct && Borrows(*value.pStruct));
}


// The lifetime a type's Rust name is written with: none for one that borrows nothing.
std::string_view Lifetime(bool borrows, std::string_view lifetime)
{
	return borrows ? lifetime : std::string_view{};
}


// The Rust module's name for a value: the C header's for every type it declares itself, and Rust's
// own for a scalar, so a script in either language names the game's types the same way.
std::string RustName(const ValueLayout &value)
{
	if (value.count == 1)
		switch (value.kind)
		{
			case ValueKind::Bool: return "bool";
			case ValueKind::Signed: return std::format("i{}", value.width * 8);
			case ValueKind::Unsigned: return std::format("u{}", value.width * 8);
			case ValueKind::Float: return value.width == 4 ? "f32" : "f64";
			default: break;
		}
	return value.cName + std::string{Lifetime(Borrows(value), "<'a>")};
}


// A field named for a Rust keyword is written as a raw identifier.
std::string RustField(std::string_view name)
{
	static constexpr std::array<std::string_view, 39> kKeywords{
	    "as",   "async",  "await",  "break",  "const",  "continue", "crate", "dyn",
	    "else", "enum",   "extern", "false",  "fn",     "for",      "gen",   "if",
	    "impl", "in",     "let",    "loop",   "match",  "mod",      "move",  "mut",
	    "pub",  "ref",    "return", "static", "struct", "super",    "trait", "true",
	    "type", "unsafe", "use",    "where",  "while",  "yield",    "box"};
	return std::ranges::find(kKeywords, name) != kKeywords.end() ? std::format("r#{}", name)
	                                                             : std::string{name};
}

class RustWriter
{
  public:
	void Type(const TypeLayout &layout)
	{
		if (!m_declared.insert(layout.cName).second)
			return;
		for (const FieldLayout &field : layout.fields)
			Needs(field.value);

		m_text += std::format(
		    "/// {}\n#[repr(C)]\n#[derive(Clone, Copy)]\npub struct {}{} {{\n", layout.name,
		    layout.cName, Lifetime(Borrows(layout), "<'a>"));
		for (const FieldLayout &field : layout.fields)
			m_text += std::format("    pub {}: {},\n", RustField(field.name), RustName(field.value));
		if (layout.fields.empty())
			m_text += "    pub unused_: u8,\n";
		for (const std::string &omitted : layout.omitted)
			m_text += std::format("    // {}: not seen by scripts\n", omitted);
		m_text += "}\n";
		m_text +=
		    std::format("const _: () = assert!(size_of::<{}>() == {});\n", layout.cName, layout.size);
		for (const FieldLayout &field : layout.fields)
			m_text += std::format(
			    "const _: () = assert!(offset_of!({}, {}) == {});\n", layout.cName,
			    RustField(field.name), field.offset);
		m_text += "\n";
	}


	std::string Take()
	{
		return std::move(m_text);
	}

  private:
	void Needs(const ValueLayout &value)
	{
		if (value.kind == ValueKind::Struct)
			Type(*value.pStruct);
		else if (value.kind == ValueKind::Enum)
			Enum(value);
		else if (value.kind == ValueKind::Array)
		{
			Needs(*value.element);
			if (m_declared.insert(value.cName).second)
				m_text += std::format(
				    "/// The items, and their count: the memory's they are in, for its lifetime.\n"
				    "#[repr(C)]\n#[derive(Clone, Copy)]\npub struct {0}<'a> {{\n    data: *const {1},\n"
				    "    size: u32,\n    items: PhantomData<&'a [{1}]>,\n}}\n"
				    "impl<'a> {0}<'a> {{\n    pub const fn new(items: &'a [{1}]) -> Self {{\n"
				    "        Self {{ data: items.as_ptr(), size: items.len() as u32, items: "
				    "PhantomData "
				    "}}\n    }}\n"
				    "    pub fn as_slice(&self) -> &'a [{1}] {{\n"
				    "        if self.size == 0 {{ &[] }} else {{ unsafe {{ "
				    "slice::from_raw_parts(self.data, self.size as usize) }} }}\n"
				    "    }}\n}}\n\n",
				    value.cName, RustName(*value.element));
		}
	}


	void Enum(const ValueLayout &value)
	{
		if (!m_declared.insert(value.cName).second)
			return;
		m_text +=
		    std::format("/// {}\npub type {} = u{};\n", value.type.name(), value.cName, value.size * 8);
		for (const auto &[id, enumerator] : value.type.data())
		{
			const entt::meta_any held = enumerator.get({});
			m_text += std::format(
			    "pub const {0}_{1}: {0} = {2};\n", value.cName, enumerator.name(),
			    EnumBits(ObjectOf(held), value.size));
		}
		m_text += "\n";
	}

	std::set<std::string, std::less<>> m_declared;
	std::string m_text;
};

constexpr std::string_view kRustPreamble =
    R"(//! The host API for Jettison's scripts, generated from the reflection tables of the game that wrote
//! it (Script::RustModule): the imports a script may be granted, and the game's types a script
//! sees, laid out as the host copies them in and out of a script's memory, under the names the C
//! header gives them. Do not edit it; write it again from the game, which the shell does with
//! its console's "script_bindings <directory>".
//!
//! A script is a no_std crate of one file, built as a cdylib for wasm32-unknown-unknown with
//! panic=abort and linked by wasm-ld, which takes this module in with
//!     #[path = "jettison_script.rs"] mod jettison;
//! Its handlers and inputs are exported by name, #[unsafe(export_name = "...")] pub extern "C" fn,
//! and its definition (defs/scripts/<name>.yaml) names them, with what it is granted. A module that
//! imports what it is not granted is refused as it loads; a function here is imported only by a
//! script that calls it. The module brings the crate's panic handler, a trap.
#![allow(non_camel_case_types, non_upper_case_globals, non_snake_case, dead_code)]

use core::marker::PhantomData;
use core::mem::{offset_of, size_of};
use core::slice;

pub type jettison_entity = u32;
pub const JETTISON_NO_ENTITY: jettison_entity = 0xffff_ffff;

/// A string's bytes, not terminated, and their count: the memory's they are in, for its lifetime.
/// An event's strings are the host's copy, valid for the handler's call; a read's, for f's.
#[repr(C)]
#[derive(Clone, Copy)]
pub struct jettison_string<'a> {
    data: *const u8,
    size: u32,
    text: PhantomData<&'a [u8]>,
}
impl<'a> jettison_string<'a> {
    pub const fn new(text: &'a str) -> Self {
        Self { data: text.as_ptr(), size: text.len() as u32, text: PhantomData }
    }
    /// # Safety
    /// The host checks what a script sends, but a string read here must be size bytes at data.
    pub const unsafe fn from_raw(data: *const u8, size: u32) -> Self {
        Self { data, size, text: PhantomData }
    }
    pub fn as_bytes(&self) -> &'a [u8] {
        if self.size == 0 { &[] } else { unsafe { slice::from_raw_parts(self.data, self.size as usize) } }
    }
    /// The text, or nothing where it is not UTF-8.
    pub fn as_str(&self) -> &'a str {
        core::str::from_utf8(self.as_bytes()).unwrap_or("")
    }
}

#[repr(C)] #[derive(Clone, Copy)] pub struct jettison_vec2 { pub x: f32, pub y: f32 }
#[repr(C)] #[derive(Clone, Copy)] pub struct jettison_vec3 { pub x: f32, pub y: f32, pub z: f32 }
#[repr(C)] #[derive(Clone, Copy)] pub struct jettison_vec4 { pub x: f32, pub y: f32, pub z: f32, pub w: f32 }
#[repr(C)] #[derive(Clone, Copy)] pub struct jettison_dvec2 { pub x: f64, pub y: f64 }
#[repr(C)] #[derive(Clone, Copy)] pub struct jettison_dvec3 { pub x: f64, pub y: f64, pub z: f64 }
#[repr(C)] #[derive(Clone, Copy)] pub struct jettison_dvec4 { pub x: f64, pub y: f64, pub z: f64, pub w: f64 }
#[repr(C)] #[derive(Clone, Copy)] pub struct jettison_quat { pub x: f32, pub y: f32, pub z: f32, pub w: f32 }
#[repr(C)] #[derive(Clone, Copy)] pub struct jettison_dquat { pub x: f64, pub y: f64, pub z: f64, pub w: f64 }

)";

// The Rust bindings after the severities (kScriptSeverities).
constexpr std::string_view kRustPreambleAfterSeverities = R"(
#[panic_handler]
fn panic(_: &core::panic::PanicInfo) -> ! {
    core::arch::wasm32::unreachable()
}

)";

// The Rust bindings' screen imports, in the extern block, and the safe function over each.
constexpr std::string_view kRustScreenImports =
    R"(    /// Granted by "ui", for a handler: see ui_open and the rest below.
    #[link_name = "ui_open"]
    pub fn jettison_ui_open(document: *const u8, size: u32, place: *const u8, place_size: u32) -> i32;
    #[link_name = "ui_close"]
    pub fn jettison_ui_close(document: *const u8, size: u32);
    #[link_name = "ui_text"]
    pub fn jettison_ui_text(name: *const u8, size: u32, row: u32, text: *const u8, text_size: u32);
    #[link_name = "ui_number"]
    pub fn jettison_ui_number(name: *const u8, size: u32, row: u32, number: f64);
    #[link_name = "ui_flag"]
    pub fn jettison_ui_flag(name: *const u8, size: u32, row: u32, flag: i32);
    #[link_name = "ui_rows"]
    pub fn jettison_ui_rows(list: *const u8, size: u32, count: u32);
    /// For a handler of a script whose definition lists what it tells or publishes: see below.
    #[link_name = "tell"]
    pub fn jettison_tell(name: *const u8, size: u32, value: *const u8);
    #[link_name = "publish"]
    pub fn jettison_publish(name: *const u8, size: u32, value: *const u8);
)";

// The Rust bindings' settings and time, likewise.
constexpr std::string_view kRustEverydayImports =
    R"(    /// Granted by "settings", for a handler: see setting_store and setting_load below.
    #[link_name = "setting_store"]
    pub fn jettison_setting_store(key: *const u8, key_size: u32, data: *const u8, size: u32);
    #[link_name = "setting_load"]
    pub fn jettison_setting_load(key: *const u8, key_size: u32, buffer: *mut u8, capacity: u32) -> i32;
    /// Granted by "time", for a handler: see time_seconds and the rest below.
    #[link_name = "time_seconds"]
    pub fn jettison_time_seconds() -> f64;
    #[link_name = "time_step"]
    pub fn jettison_time_step() -> u64;
    #[link_name = "timer_start"]
    pub fn jettison_timer_start(name: *const u8, size: u32, seconds: f64, repeats: i32);
    #[link_name = "timer_stop"]
    pub fn jettison_timer_stop(name: *const u8, size: u32);
)";

constexpr std::string_view kRustEverydayFunctions = R"(
/// Granted by "settings", for a handler: the same as store and load, but kept for the player, apart from
/// every save, and shared by this mod's scripts alone.
pub fn setting_store(key: &str, data: &[u8]) {
    let (key_size, size) = (key.len() as u32, data.len() as u32);
    unsafe { jettison_setting_store(key.as_ptr(), key_size, data.as_ptr(), size) }
}

pub fn setting_load(key: &str, buffer: &mut [u8]) -> Option<usize> {
    let (key_size, capacity) = (key.len() as u32, buffer.len() as u32);
    let kept = unsafe { jettison_setting_load(key.as_ptr(), key_size, buffer.as_mut_ptr(), capacity) };
    if kept < 0 { None } else { Some(kept as usize) }
}

/// Granted by "time", for a handler: presentation's seconds since the run began, the same all through a
/// frame.
pub fn time_seconds() -> f64 {
    unsafe { jettison_time_seconds() }
}

/// The step the newest snapshot is after.
pub fn time_step() -> u64 {
    unsafe { jettison_time_step() }
}

/// Starts a timer of that name, or starts it again, heard as Time.Due once that many seconds have gone,
/// 0.1 at the least, and again each time they have if it repeats. One past the timers a script may have
/// traps.
pub fn timer_start(name: &str, seconds: f64, repeats: bool) {
    unsafe { jettison_timer_start(name.as_ptr(), name.len() as u32, seconds, repeats as i32) }
}

pub fn timer_stop(name: &str) {
    unsafe { jettison_timer_stop(name.as_ptr(), name.len() as u32) }
}
)";

constexpr std::string_view kRustScreenFunctions = R"(
/// Granted by "ui", for a handler: opens a document of this script's own mod, in the mod's own files,
/// over the game, for an empty place, or in the place the game gives by that name. True once it is
/// open, and false where it is not and the script should go on: there are no screens (a server), the
/// player has just put the mod's away, too many are open, or the place is not given or is taken. A
/// document that is not the mod's traps.
pub fn ui_open(document: &str, place: &str) -> bool {
    let (size, place_size) = (document.len() as u32, place.len() as u32);
    unsafe { jettison_ui_open(document.as_ptr(), size, place.as_ptr(), place_size) != 0 }
}

pub fn ui_close(document: &str) {
    unsafe { jettison_ui_close(document.as_ptr(), document.len() as u32) }
}

/// Sets what the documents show under a name: "title", or "bids.who" for the row of the list "bids",
/// counted from 0. The row is passed over for a name in no list.
pub fn ui_text(name: &str, row: u32, text: &str) {
    let (size, text_size) = (name.len() as u32, text.len() as u32);
    unsafe { jettison_ui_text(name.as_ptr(), size, row, text.as_ptr(), text_size) }
}

pub fn ui_number(name: &str, row: u32, number: f64) {
    unsafe { jettison_ui_number(name.as_ptr(), name.len() as u32, row, number) }
}

pub fn ui_flag(name: &str, row: u32, flag: bool) {
    unsafe { jettison_ui_flag(name.as_ptr(), name.len() as u32, row, flag as i32) }
}

/// How many rows a list has: those past it go, and those it gains are empty.
pub fn ui_rows(list: &str, count: u32) {
    unsafe { jettison_ui_rows(list.as_ptr(), list.len() as u32, count) }
}

/// Tells an event of this mod's own by its name, of the type the definition lists, to each script that hears
/// it, after every other event of the frame. Its value is copied.
pub fn tell<T>(name: &str, value: &T) {
    unsafe { jettison_tell(name.as_ptr(), name.len() as u32, (value as *const T).cast()) }
}

/// What every mod's documents show from now on by that name, of the type the definition lists it with.
pub fn publish<T>(name: &str, value: &T) {
    unsafe { jettison_publish(name.as_ptr(), name.len() as u32, (value as *const T).cast()) }
}
)";

// The Rust bindings' MIDI and files, likewise.
constexpr std::string_view kRustMidiImports =
    R"(    /// Granted by "midi", for a handler: see midi_port and the rest below.
    #[link_name = "midi_port"]
    pub fn jettison_midi_port(index: u32, buffer: *mut u8, capacity: u32) -> i32;
    #[link_name = "midi_open"]
    pub fn jettison_midi_open(name: *const u8, size: u32) -> i32;
    #[link_name = "midi_pace"]
    pub fn jettison_midi_pace(port: u32, piece: u32, every: f64, between: f64);
    #[link_name = "midi_send"]
    pub fn jettison_midi_send(port: u32, message: *const u8, size: u32) -> u32;
    #[link_name = "midi_ask"]
    pub fn jettison_midi_ask(
        port: u32, message: *const u8, size: u32, last: *const u8, last_size: u32, more: *const u8,
        more_size: u32, seconds: f64, tries: u32,
    ) -> u32;
    #[link_name = "midi_stop"]
    pub fn jettison_midi_stop(number: u32);
    #[link_name = "midi_read"]
    pub fn jettison_midi_read(from: u32, buffer: *mut u8, capacity: u32) -> u32;
    #[link_name = "midi_gone"]
    pub fn jettison_midi_gone(number: u32) -> u32;
    #[link_name = "midi_coming"]
    pub fn jettison_midi_coming(port: u32) -> u32;
    /// Granted by "files", for a handler: see file_write and the rest below.
    #[link_name = "file_write"]
    pub fn jettison_file_write(name: *const u8, name_size: u32, data: *const u8, size: u32) -> i32;
    #[link_name = "file_read"]
    pub fn jettison_file_read(
        name: *const u8, name_size: u32, from: u32, buffer: *mut u8, capacity: u32,
    ) -> i32;
    #[link_name = "file_name"]
    pub fn jettison_file_name(index: u32, buffer: *mut u8, capacity: u32) -> i32;
)";

constexpr std::string_view kRustMidiFunctions = R"(
/// Granted by "midi", for a handler of a script under ui/scripts alone: the name of a port there is now,
/// by its place from 0, as much of it as fits in the buffer. None past the last, and where there is no MIDI
/// or the player keeps it from the mod: then nothing opens or is sent either, and the script goes on.
pub fn midi_port(index: u32, buffer: &mut [u8]) -> Option<&str> {
    let size = unsafe { jettison_midi_port(index, buffer.as_mut_ptr(), buffer.len() as u32) };
    if size < 0 { None } else { core::str::from_utf8(&buffer[..buffer.len().min(size as usize)]).ok() }
}

/// Listens and sends to the port of that name from now on, each time it is plugged in: one the player has
/// chosen, and no other. Gives the number to call it by. Midi.Port says at once, and each time that
/// changes, whether it is there.
pub fn midi_open(name: &str) -> Option<u32> {
    let port = unsafe { jettison_midi_open(name.as_ptr(), name.len() as u32) };
    if port < 0 { None } else { Some(port as u32) }
}

/// How fast the port is sent system exclusive messages: so many bytes at a time, 1024 at the most, so many
/// seconds from one such piece to the next, and from one message's end to the next one's beginning. Unasked
/// it is what a cable carries, 28 bytes each 0.00896, and 0 between messages.
pub fn midi_pace(port: u32, piece: u32, every: f64, between: f64) {
    unsafe { jettison_midi_pace(port, piece, every, between) }
}

/// Sends a whole message, a note or a system exclusive one of any length, in its turn and in no time of the
/// script's. Gives its number, of which Midi.Sent says when it has gone; none where too many wait.
pub fn midi_send(port: u32, message: &[u8]) -> Option<u32> {
    let number = unsafe { jettison_midi_send(port, message.as_ptr(), message.len() as u32) };
    if number == 0 { None } else { Some(number) }
}

/// Sends one that is answered, once whatever was asked before at the port has been, by whichever mod. What
/// answers it is told by how it begins: each from its F0, one after the other, with FF for any data byte.
/// One of the last ones ends the question; after one of the more ones others come. It is given up once
/// nothing has come for so many seconds, since it was sent or since the last answer; and asked so many times
/// in all while nothing has come at all. Gives its number, which Midi.Answered has.
pub fn midi_ask(
    port: u32, message: &[u8], last: &[u8], more: &[u8], seconds: f64, tries: u32,
) -> Option<u32> {
    let (size, last_size, more_size) = (message.len() as u32, last.len() as u32, more.len() as u32);
    let (message, last, more) = (message.as_ptr(), last.as_ptr(), more.as_ptr());
    let number = unsafe {
        jettison_midi_ask(port, message, size, last, last_size, more, more_size, seconds, tries)
    };
    if number == 0 { None } else { Some(number) }
}

/// Stops what is sent or asked by that number. An instrument half way through one is told its end.
pub fn midi_stop(number: u32) {
    unsafe { jettison_midi_stop(number) }
}

/// While the script hears Midi.Heard or Midi.Answered: the message's bytes from a place on, as many as fit.
pub fn midi_read(from: u32, buffer: &mut [u8]) -> &[u8] {
    let count = unsafe { jettison_midi_read(from, buffer.as_mut_ptr(), buffer.len() as u32) };
    &buffer[..count as usize]
}

/// How many bytes of what is sent have gone.
pub fn midi_gone(number: u32) -> u32 {
    unsafe { jettison_midi_gone(number) }
}

/// How many bytes have come at a port of a message that has not ended.
pub fn midi_coming(port: u32) -> u32 {
    unsafe { jettison_midi_coming(port) }
}

/// Granted by "files", for a handler of a script under ui/scripts alone: writes a file whole, in place of one
/// of that name, in a folder of the mod's own among the player's. A name is of letters, digits, spaces and
/// -_.() and of 64 at the most; any other traps. False where the mod has all it may have.
pub fn file_write(name: &str, data: &[u8]) -> bool {
    let (name_size, size) = (name.len() as u32, data.len() as u32);
    unsafe { jettison_file_write(name.as_ptr(), name_size, data.as_ptr(), size) != 0 }
}

/// A file's size, and as many of its bytes from a place on as fit copied into the buffer.
pub fn file_read(name: &str, from: u32, buffer: &mut [u8]) -> Option<usize> {
    let (name_size, capacity) = (name.len() as u32, buffer.len() as u32);
    let size =
        unsafe { jettison_file_read(name.as_ptr(), name_size, from, buffer.as_mut_ptr(), capacity) };
    if size < 0 { None } else { Some(size as usize) }
}

/// The name of one of the mod's files, by its place from 0.
pub fn file_name(index: u32, buffer: &mut [u8]) -> Option<&str> {
    let size = unsafe { jettison_file_name(index, buffer.as_mut_ptr(), buffer.len() as u32) };
    if size < 0 { None } else { core::str::from_utf8(&buffer[..buffer.len().min(size as usize)]).ok() }
}
)";

// The layouts' section in C, which only assembly makes for wasm32.
std::string SectionInC(std::span<const std::string> lines)
{
	std::string text = std::format(
	    R"(__asm__(".section .custom_section.{},\"\",@\n")"
	    "\n",
	    kLayoutsSection);
	for (const std::string &line : lines)
		text += std::format(
		    R"(        "\t.ascii \"{}\\n\"\n")"
		    "\n",
		    line);
	return text + R"(        "\t.text\n");)"
	              "\n";
}


std::string SectionInRust(std::span<const std::string> lines)
{
	std::size_t bytes = 0;
	for (const std::string &line : lines)
		bytes += line.size() + 1;
	std::string text = std::format(
	    "#[used]\n#[unsafe(link_section = \"{}\")]\nstatic JETTISON_LAYOUTS: [u8; {}] = *b\"\\\n",
	    kLayoutsSection, bytes);
	for (const std::string &line : lines)
		text += std::format("    {}\\n\\\n", line);
	return text + "\";\n";
}


std::vector<std::string> LayoutLines(std::span<const TypeLayout *const> layouts)
{
	std::vector<std::string> lines;
	for (const TypeLayout *pLayout : layouts)
		lines.push_back(LayoutLine(*pLayout));
	return lines;
}


std::vector<std::string> OfferLines(std::string_view mod, std::span<const OfferLayout> offers)
{
	std::vector<std::string> lines;
	for (const OfferLayout &offer : offers)
		lines.push_back(OfferLine(OfferImport(mod, offer), offer));
	return lines;
}
} // namespace


std::uint64_t LayoutIdentifier(const TypeLayout &layout)
{
	HeaderWriter writer;
	writer.Type(layout);
	return Core::Fnv1a64(writer.Take());
}


std::string LayoutLine(const TypeLayout &layout)
{
	return std::format("{} {:016x}", layout.name, LayoutIdentifier(layout));
}


std::string Header(
    Bindings &bindings, std::span<const entt::meta_type> types,
    std::span<const entt::meta_type> commands, std::span<const entt::meta_type> reads)
{
	HeaderWriter writer;
	const std::vector<const TypeLayout *> declared = Sorted(bindings, All(types, commands, reads));
	for (const TypeLayout *pLayout : declared)
		writer.Type(*pLayout);

	std::string text{kPreamble};
	text += "enum\n{\n";
	for (std::size_t value = 0; value < kScriptSeverities.size(); ++value)
		text += std::format(
		    "\t{} = {}{}\n", kScriptSeverities[value].name, value,
		    value + 1 < kScriptSeverities.size() ? "," : "");
	text += "};\n";
	text += kPreambleAfterSeverities;
	text += writer.Take();
	for (const TypeLayout *pLayout : Sorted(bindings, commands))
		text += std::format(
		    "/* Granted by \"{0}\": the command, into the game's queue, applied at the start of the "
		    "next\n"
		    " * step and recorded with the player's. */\n"
		    "JETTISON_IMPORT(\"{0}\") void jettison_send_{1}(const {1} *command);\n\n",
		    SendImport(pLayout->type), pLayout->cName);
	for (const TypeLayout *pLayout : Sorted(bindings, reads))
		text += std::format(
		    "/* Granted by \"{0}\", for a handler: the entity's {1} in the newest snapshot, or null\n"
		    " * for one that has none there. It is the handler's until it returns. */\n"
		    "JETTISON_IMPORT(\"{0}\") const {1} *jettison_read_{1}(jettison_entity entity);\n\n"
		    "/* Granted by \"{2}\", for a handler: the entities that have one in the newest snapshot, "
		    "in\n"
		    " * the order of their identifiers, from the first after the one given, or from the first "
		    "of all\n"
		    " * for JETTISON_NO_ENTITY. Puts in the array as many as it holds, 256 at the most, and "
		    "returns\n"
		    " * how many: ask again after the last of them until there are none. */\n"
		    "JETTISON_IMPORT(\"{2}\")\n"
		    "uint32_t jettison_find_{1}(jettison_entity after, jettison_entity *found, uint32_t "
		    "capacity);\n\n",
		    ReadImport(pLayout->type), pLayout->cName, FindImport(pLayout->type));
	if (declared.empty())
		return text;
	text +=
	    "/* The layout of each type above, which the host checks a module's against as it loads: one\n"
	    " * built against other bindings is refused for a type it uses whose layout has changed. A "
	    "custom\n"
	    " * section, which only assembly makes for wasm32. */\n";
	return text + SectionInC(LayoutLines(declared));
}


std::string RustModule(
    Bindings &bindings, std::span<const entt::meta_type> types,
    std::span<const entt::meta_type> commands, std::span<const entt::meta_type> reads)
{
	RustWriter writer;
	const std::vector<const TypeLayout *> declared = Sorted(bindings, All(types, commands, reads));
	for (const TypeLayout *pLayout : declared)
		writer.Type(*pLayout);
	const std::vector<const TypeLayout *> sent = Sorted(bindings, commands);
	const std::vector<const TypeLayout *> read = Sorted(bindings, reads);

	std::string text{kRustPreamble};
	for (std::size_t value = 0; value < kScriptSeverities.size(); ++value)
		text += std::format("pub const {}: i32 = {};\n", kScriptSeverities[value].name, value);
	text += kRustPreambleAfterSeverities;
	text += writer.Take();
	text += "#[link(wasm_import_module = \"jettison\")]\nunsafe extern \"C\" {\n";
	text += "    /// Granted by \"log\": a line in the game's log, under the script's name.\n";
	text += "    #[link_name = \"log\"]\n    pub fn jettison_log(severity: i32, text: *const u8, size: "
	        "u32);\n";
	text += "    /// For a script that answers inputs, and only while it answers one: the option's "
	        "input of\n"
	        "    /// that name, as the game works it out. A name the game does not know traps.\n";
	text +=
	    "    #[link_name = \"input\"]\n    pub fn jettison_input(name: *const u8, size: u32) -> f64;\n";
	text += "    /// Granted by \"store\": keeps the bytes under the key, for this script alone and in "
	        "the\n"
	        "    /// game's saves; no bytes take the key away. A store past the script's keys or "
	        "bytes\n"
	        "    /// traps, as does one while it answers an input.\n"
	        "    #[link_name = \"store\"]\n"
	        "    pub fn jettison_store(key: *const u8, key_size: u32, data: *const u8, size: u32);\n"
	        "    /// Granted by \"store\": copies what is kept under the key into the buffer, as much "
	        "as\n"
	        "    /// fits, and returns how many bytes are kept, or -1 for none.\n"
	        "    #[link_name = \"load\"]\n"
	        "    pub fn jettison_load(key: *const u8, key_size: u32, buffer: *mut u8, capacity: u32) "
	        "-> i32;\n";
	text += kRustEverydayImports;
	text += kRustScreenImports;
	text += kRustMidiImports;
	for (const TypeLayout *pLayout : sent)
		text += std::format(
		    "    /// Granted by \"{0}\": the command, into the game's queue, applied at the start of "
		    "the\n"
		    "    /// next step and recorded with the player's.\n"
		    "    #[link_name = \"{0}\"]\n    pub fn jettison_send_{1}(command: *const {1}{2});\n",
		    SendImport(pLayout->type), pLayout->cName, Lifetime(Borrows(*pLayout), "<'_>"));
	for (const TypeLayout *pLayout : read)
		text += std::format(
		    "    /// Granted by \"{0}\", for a handler: the entity's {1} in the newest snapshot, or\n"
		    "    /// null for one that has none there. It is the handler's until it returns.\n"
		    "    #[link_name = \"{0}\"]\n    pub fn jettison_read_{1}(entity: jettison_entity) -> "
		    "*const {1}{2};\n"
		    "    /// Granted by \"{3}\", for a handler: see find_{1} below.\n"
		    "    #[link_name = \"{3}\"]\n    pub fn jettison_find_{1}(after: jettison_entity, found: "
		    "*mut "
		    "jettison_entity, capacity: u32) -> u32;\n",
		    ReadImport(pLayout->type), pLayout->cName, Lifetime(Borrows(*pLayout), "<'static>"),
		    FindImport(pLayout->type));
	text += "}\n\n";
	text += "pub fn log(severity: i32, text: &str) {\n"
	        "    unsafe { jettison_log(severity, text.as_ptr(), text.len() as u32) }\n}\n\n";
	text += "pub fn input(name: &str) -> f64 {\n"
	        "    unsafe { jettison_input(name.as_ptr(), name.len() as u32) }\n}\n\n";
	text += "pub fn store(key: &str, data: &[u8]) {\n"
	        "    unsafe { jettison_store(key.as_ptr(), key.len() as u32, data.as_ptr(), data.len() as "
	        "u32) }\n}\n\n";
	text +=
	    "/// How many bytes are kept under the key, as much of them as fits copied into the buffer.\n"
	    "pub fn load(key: &str, buffer: &mut [u8]) -> Option<usize> {\n"
	    "    let kept = unsafe {\n"
	    "        jettison_load(key.as_ptr(), key.len() as u32, buffer.as_mut_ptr(), buffer.len() as "
	    "u32)\n"
	    "    };\n"
	    "    if kept < 0 { None } else { Some(kept as usize) }\n}\n";
	text += kRustEverydayFunctions;
	text += kRustScreenFunctions;
	text += kRustMidiFunctions;
	for (const TypeLayout *pLayout : sent)
		text += std::format(
		    "\npub fn send_{0}(command: &{0}) {{\n    unsafe {{ jettison_send_{0}(command) }}\n}}\n",
		    pLayout->cName);

	// A read that borrows is given to f for any lifetime at all, so f's answer cannot hold it.
	for (const TypeLayout *pLayout : read)
		text += std::format(
		    "\n/// The entity's {0} in the newest snapshot, given to f, whose answer is returned: the\n"
		    "/// copy is the host's only until the call returns, so f may not keep it.\n"
		    "pub fn read_{0}<R>(entity: jettison_entity, f: impl {1}FnOnce(&{2}{0}{3}) -> R) -> "
		    "Option<R> {{\n"
		    "    unsafe {{ jettison_read_{0}(entity).as_ref() }}.map(f)\n}}\n"
		    "\n/// The entities that have one in the newest snapshot, in the order of their "
		    "identifiers, from\n"
		    "/// the first after the one given, or from the first of all for JETTISON_NO_ENTITY: as "
		    "many as\n"
		    "/// the buffer holds, 256 at the most. Ask again after the last of them until there are "
		    "none.\n"
		    "pub fn find_{0}(after: jettison_entity, buffer: &mut [jettison_entity]) -> "
		    "&[jettison_entity] "
		    "{{\n"
		    "    let count = unsafe {{ jettison_find_{0}(after, buffer.as_mut_ptr(), buffer.len() as "
		    "u32) "
		    "}};\n"
		    "    &buffer[..count as usize]\n}}\n",
		    pLayout->cName, Lifetime(Borrows(*pLayout), "for<'a> "), Lifetime(Borrows(*pLayout), "'a "),
		    Lifetime(Borrows(*pLayout), "<'a>"));
	if (declared.empty())
		return text;
	text +=
	    "\n/// The layout of each type above, which the host checks a module's against as it loads: "
	    "one\n"
	    "/// built against other bindings is refused for a type it uses whose layout has changed.\n";
	return text + SectionInRust(LayoutLines(declared));
}


std::string OfferImport(std::string_view mod, const OfferLayout &offer)
{
	return std::format(
	    "{}{}/{}", offer.kind == OfferKind::Event ? kHearPrefix : kCallPrefix, mod, offer.name);
}


std::string OfferLine(std::string_view import, const OfferLayout &offer)
{
	std::string shapes;
	for (const TypeLayout *pShape : {offer.pTakes, offer.pAnswers})
		shapes += (pShape != nullptr ? LayoutLine(*pShape) : std::string{}) + '\n';
	return std::format("{} {:016x}", import, Core::Fnv1a64(shapes));
}


std::string LibraryHeader(std::string_view mod, std::span<const OfferLayout> offers)
{
	std::string text = std::format(
	    "/* What the mod {0} offers other mods' scripts, generated from its definitions\n"
	    " * (Script::LibraryHeader) beside jettison_script.h, by the same game. Each function is "
	    "granted by\n"
	    " * the capability over it, and is for a handler. What it gives back is the handler's until "
	    "it\n"
	    " * returns. A mod that is off, that was stopped, that traps or that is at work already gives\n"
	    " * none. */\n"
	    "#pragma once\n\n#include \"jettison_script.h\"\n\n",
	    mod);
	for (const OfferLayout &offer : offers)
	{
		if (offer.kind == OfferKind::Event)
		{
			text += std::format(
			    "/* \"{}/{}\", an event of the mod's own: void handler(const {} *event) */\n\n", mod,
			    offer.name, offer.pTakes->cName);
			continue;
		}
		const std::string import = OfferImport(mod, offer);
		const std::string answers = offer.pAnswers != nullptr
		                                ? std::format("const {} *", offer.pAnswers->cName)
		                                : std::string{"int32_t "};
		const std::string takes = offer.pTakes != nullptr
		                              ? std::format("const {} *value", offer.pTakes->cName)
		                              : std::string{"const void *none"};
		text += std::format(
		    "/* \"{}\"{}{} */\nJETTISON_IMPORT(\"{}\")\n{}jettison_call_{}_{}({});\n\n", import,
		    offer.pTakes != nullptr ? "" : ": it takes nothing, so give it null.",
		    offer.pAnswers != nullptr ? "" : ": 1 once it is done, and 0 where it could not be.",
		    import, answers, CName(mod), CName(offer.name), takes);
	}
	text +=
	    "/* The shapes of each, which the host checks as it loads what was built against them. */\n";
	return text + SectionInC(OfferLines(mod, offers));
}


std::string LibraryRustModule(std::string_view mod, std::span<const OfferLayout> offers)
{
	std::string imports;
	std::string functions;
	for (const OfferLayout &offer : offers)
	{
		const auto typed = [](const TypeLayout &layout, std::string_view lifetime)
		{ return std::format("{}{}", layout.cName, Lifetime(Borrows(layout), lifetime)); };
		if (offer.kind == OfferKind::Event)
		{
			functions += std::format(
			    "\n// \"{}/{}\", an event of the mod's own: extern \"C\" fn handler(event: &{})\n", mod,
			    offer.name, typed(*offer.pTakes, ""));
			continue;
		}
		const std::string import = OfferImport(mod, offer);
		const std::string name = std::format("call_{}_{}", CName(mod), CName(offer.name));
		imports += std::format(
		    "    #[link_name = \"{}\"]\n    fn jettison_{}({}) -> {};\n", import, name,
		    offer.pTakes != nullptr ? std::format("value: *const {}", typed(*offer.pTakes, "<'_>"))
		                            : std::string{"none: *const u8"},
		    offer.pAnswers != nullptr ? std::format("*const {}", typed(*offer.pAnswers, "<'static>"))
		                              : std::string{"i32"});
		const std::string value = offer.pTakes != nullptr
		                              ? std::format("value: &{}", typed(*offer.pTakes, "<'_>"))
		                              : std::string{};
		const std::string_view given = offer.pTakes != nullptr ? "value" : "core::ptr::null()";
		if (offer.pAnswers == nullptr)
			functions += std::format(
			    "\n/// Granted by \"{0}\", for a handler: true once it is done, and false where it "
			    "could "
			    "not be.\n"
			    "pub fn {1}({2}) -> bool {{\n    unsafe {{ jettison_{1}({3}) != 0 }}\n}}\n",
			    import, name, value, given);
		else
		{
			const bool borrows = Borrows(*offer.pAnswers);
			functions += std::format(
			    "\n/// Granted by \"{0}\", for a handler: what it answers, given to f, whose answer is "
			    "returned.\n"
			    "/// None where it gives none.\n"
			    "pub fn {1}<R>({2}{3}f: impl {4}FnOnce(&{5}{6}) -> R) -> Option<R> {{\n"
			    "    unsafe {{ jettison_{1}({7}).as_ref() }}.map(f)\n}}\n",
			    import, name, value, value.empty() ? "" : ", ", Lifetime(borrows, "for<'a> "),
			    Lifetime(borrows, "'a "), typed(*offer.pAnswers, "<'a>"), given);
		}
	}
	std::string text = std::format(
	    "//! What the mod {} offers other mods' scripts, generated from its definitions\n"
	    "//! (Script::LibraryRustModule) beside jettison_script.rs, by the same game, which the crate "
	    "takes "
	    "in\n"
	    "//! at its root as `mod jettison`. A mod that is off, that was stopped, that traps or that is "
	    "at "
	    "work\n"
	    "//! already gives none.\n"
	    "#![allow(non_snake_case, dead_code)]\n\nuse crate::jettison::*;\n\n",
	    mod);
	text += "#[link(wasm_import_module = \"jettison\")]\nunsafe extern \"C\" {\n" + imports + "}\n";
	text += functions;
	text +=
	    "\n/// The shapes of each, which the host checks as it loads what was built against them.\n";
	return text + SectionInRust(OfferLines(mod, offers));
}
} // namespace Jettison::Script
