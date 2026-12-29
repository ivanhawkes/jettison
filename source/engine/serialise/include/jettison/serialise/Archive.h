#pragma once

#include <cstddef>
#include <cstdint>
#include <format>
#include <functional>
#include <memory>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <entt/entt.hpp>

namespace YAML
{
class Node;
}

namespace Jettison::Vfs
{
struct PatchedFile;
}

namespace Jettison::Serialise
{
// Every format carries one. A reader that meets another version runs the format's migrations
// (Migration.h) when it is given them, and throws FormatVersionError naming both versions when the
// chain does not reach the one found, or when it is given none.
struct FormatVersion
{
	std::uint32_t version{1};
};

class FormatVersionError : public std::runtime_error
{
  public:
	// The reason, when there is one to give: "it was written by a later build".
	FormatVersionError(
	    std::string_view format, std::uint32_t found, std::uint32_t expected,
	    std::string_view reason = {});

	std::uint32_t Found() const
	{
		return m_found;
	}

	std::uint32_t Expected() const
	{
		return m_expected;
	}

  private:
	std::uint32_t m_found;
	std::uint32_t m_expected;
};

template <typename Data> class Migrations;
struct BinaryDocument;
using BinaryMigrations = Migrations<BinaryDocument>;

// Data that does not fit the type it is read as: a missing version, a field the type does not
// save, a value of the wrong kind, a truncated or overlong binary. The message names the type,
// the field path ("Cargo.holds[2].mass") and, for YAML, the line.
class FormatError : public std::runtime_error
{
  public:
	explicit FormatError(const std::string &message) : std::runtime_error{message}
	{
	}
};

// A type an archive cannot write or read: one not registered with Reflect, or a field of a type
// no codec handles. A defect in the calling code, not in the data.
class UnsupportedTypeError : public std::logic_error
{
  public:
	explicit UnsupportedTypeError(const std::string &message) : std::logic_error{message}
	{
	}
};

// The reflection-driven archives below, YamlArchive and BinaryArchive. The value is a class
// registered with Reflect; it is written field by field, Saved fields only, in registration order,
// and read back the same way. The loader and the writer are one pair, tested as a round trip: the
// scene's loader once refused a file its own writer had produced. YAML for authored content,
// binary for saves.
//
// A field's type is one of:
//   bool, the integer types, float, double, std::string;
//   glm::vec2/3/4 and glm::dvec2/3/4, written as a sequence of components;
//   glm::quat and glm::dquat, written as x, y, z, w (GLM's storage order);
//   entt::entity, written as its 32-bit identifier;
//   an enumeration registered with Reflect, written as the enumerator's name;
//   a class registered with Reflect, written as its Saved fields; YAML may give one with a field
//   marked Alone as that field's value, and a sequence of one such as the element ([[0, 1, 0]], or
//   [0, 1, 0], for a class whose Alone field is a vector);
//   a std::vector, std::deque or std::list of any of these, or a std::array, read only from as many;
//   a YamlTree, in YAML alone, kept as it was given;
//   a std::map or std::unordered_map of any of these, keyed by a std::string or a registered
//   enumeration, written as a mapping in the order of its keys' text (an enumerator's name), so the
//   same contents write the same text and bytes whatever the container's own order.
//
// Reading starts from a default-constructed value, so a field the data leaves out keeps its
// default member initialiser. A field the data names but the type does not save is an error,
// not ignored: a misspelt key in authored content would otherwise vanish without a word. So is a number
// outside its field's limits (Reflect::Limits), which YAML is not written with either.
//
// The version sits beside the root's fields in YAML (version: 1, then the fields, as the scene
// format already has it), so the root type cannot save a field named "version".

// A field's value kept as the YAML it was given as, for a document that holds a patch of another: its
// tags, its order and the lines it was read from stay, and it is written back as it was. For
// YamlArchive alone.
struct YamlTree
{
	std::shared_ptr<const YAML::Node> pNode;
};

// One layer of a document read in layers (YamlArchive::ReadLayered): its name, which its errors
// carry, and its text, or in its place a tree another document held, which needs no version of its own.
struct YamlLayer
{
	std::string_view name;
	std::string_view text;
	const YAML::Node *pTree{nullptr};
};

// The layers of a file the file system found in layers (Vfs::FileSystem::ReadPatched), in its order,
// each named by its layer's name. They view the file's bytes, which outlive them.
std::vector<YamlLayer> LayersOf(const Vfs::PatchedFile &file);

// A read that says all that is wrong, not the first of it (YamlArchive::ReadLayered): each fault is
// told and the rest is read on. What does not read keeps its default, and a value that reads and is
// refused is kept. What cannot be read on from is thrown as it is without a check: text that is no
// YAML, another version, or more faults than anyone would read.
struct Check
{
	std::function<void(const FormatError &fault)> fault;

	// Whether a file is there, asked of each path in a field marked Attribute::File; none to not ask.
	std::function<bool(const std::string &path)> exists{};

	// Given the path of each field that does not read, "Scene.entities[2].mesh.shape", before its
	// fault: a caller with rules of its own leaves out those that would speak of the default in its
	// place.
	std::function<void(std::string_view path)> unread{};
};

class YamlArchive
{
  public:
	static std::string Write(const entt::meta_any &value, FormatVersion version);

	static entt::meta_any Read(
	    std::string_view text, const entt::meta_type &type, FormatVersion expected);

	// Text of an earlier version is migrated first, as a YAML tree; what a step leaves is read as
	// text of the current version would be. Errors name the lines of the text as it was.
	static entt::meta_any Read(
	    std::string_view text, const entt::meta_type &type, const Migrations<YAML::Node> &migrations);

	// A document in layers, as a mod changes a definition without copying it: the first layer whole,
	// and each after it a patch over what is below it. A patch is a mapping in the document's form,
	// with a version of its own, migrated on its own as a whole document is, and merged into the
	// layers below it:
	//   - a mapping is merged key by key, all the way down, over an empty one where there is none
	//   below,
	//     so a record a patch adds follows these rules as an edit does;
	//   - a null (~) removes the key below it, so the field reads as its default;
	//   - a sequence tagged !append is added to the end of the one below it;
	//   - a sequence of mappings tagged !merge=<field> is merged into the one below it element by
	//     element, matched by that field: an element that matches one below is merged into it as a
	//     mapping is, and one that does not is appended;
	//   - a sequence tagged !remove, of scalars, takes each equal element out of the one below it, and
	//     one tagged !remove=<field> takes out each element whose field equals a listed scalar; a value
	//     the sequence below does not hold is an error, as a patch naming what is not there is a
	//     mistake;
	//   - anything else, a scalar or an untagged sequence, replaces what is below it.
	// A patch changes only the keys it names, even where the layer below shares a node among several
	// under an anchor and its aliases.
	// The merged document is then read as one. An error in a layer, or in merging it, throws
	// FormatError naming the layer; an error in reading the merged document names every layer, and
	// has the line of the one whose value it is.
	static entt::meta_any ReadLayered(
	    std::span<const YamlLayer> layers, const entt::meta_type &type, FormatVersion expected,
	    const Check *pCheck = nullptr);

	static entt::meta_any ReadLayered(
	    std::span<const YamlLayer> layers, const entt::meta_type &type,
	    const Migrations<YAML::Node> &migrations, const Check *pCheck = nullptr);

	template <typename T> static std::string Write(const T &value, FormatVersion version)
	{
		return Write(entt::forward_as_meta(value), version);
	}

	template <typename T> static T Read(std::string_view text, FormatVersion expected)
	{
		entt::meta_any value = Read(text, entt::resolve<T>(), expected);
		return std::move(value.cast<T &>());
	}

	template <typename T> static T Read(std::string_view text, const Migrations<YAML::Node> &migrations)
	{
		entt::meta_any value = Read(text, entt::resolve<T>(), migrations);
		return std::move(value.cast<T &>());
	}

	// Read, a refusal of the text preceded by what names the document ("Clip file 'walk'"): a
	// FormatVersionError or a FormatError becomes a FormatError naming it.
	template <typename T>
	static T ReadNamed(std::string_view text, FormatVersion expected, std::string_view what)
	{
		try
		{
			return Read<T>(text, expected);
		}
		catch (const FormatVersionError &error)
		{
			throw FormatError{std::format("{}: {}", what, error.what())};
		}
		catch (const FormatError &error)
		{
			throw FormatError{std::format("{}: {}", what, error.what())};
		}
	}

	template <typename T>
	static T ReadLayered(
	    std::span<const YamlLayer> layers, FormatVersion expected, const Check *pCheck = nullptr)
	{
		entt::meta_any value = ReadLayered(layers, entt::resolve<T>(), expected, pCheck);
		return std::move(value.cast<T &>());
	}
};

// Little-endian, whatever the host: the magic, the layout's revision, the table of the names the file
// uses, the root type's name as its index in the table, the version, then the value. Every field is
// written with its name's index in the table and its length in bytes, so a reader finds fields by name
// rather than by position, and a field whose type changed size is reported rather than misread.
// Enumerators are written by name too, so reordering an enumeration does not change a save.
class BinaryArchive
{
  public:
	static std::vector<std::byte> Write(const entt::meta_any &value, FormatVersion version);

	static entt::meta_any Read(
	    std::span<const std::byte> bytes, const entt::meta_type &type, FormatVersion expected);

	// Data of an earlier version is migrated first. The chain's format is the root type's name.
	static entt::meta_any Read(
	    std::span<const std::byte> bytes, const entt::meta_type &type,
	    const BinaryMigrations &migrations);

	template <typename T> static std::vector<std::byte> Write(const T &value, FormatVersion version)
	{
		return Write(entt::forward_as_meta(value), version);
	}

	template <typename T> static T Read(std::span<const std::byte> bytes, FormatVersion expected)
	{
		entt::meta_any value = Read(bytes, entt::resolve<T>(), expected);
		return std::move(value.cast<T &>());
	}

	template <typename T>
	static T Read(std::span<const std::byte> bytes, const BinaryMigrations &migrations)
	{
		entt::meta_any value = Read(bytes, entt::resolve<T>(), migrations);
		return std::move(value.cast<T &>());
	}
};
} // namespace Jettison::Serialise
