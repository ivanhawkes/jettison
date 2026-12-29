#pragma once

#include <entt/entt.hpp>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <jettison/serialise/Archive.h>

namespace Jettison::Vfs
{
class FileSystem;
}

namespace YAML
{
class Node;
}

namespace Jettison::Serialise
{
template <typename Data> class Migrations;
using YamlMigrations = Migrations<YAML::Node>;
} // namespace Jettison::Serialise

namespace Jettison::Sim
{
// One file a definition was read from: the whole file or a patch over it, in the mount the VFS took
// it from.
struct DefinitionSource
{
	// The virtual path read, the whole file's or the patch's.
	std::string path;

	// An index into Files().Mounts().
	std::size_t mount{0};
	bool patch{false};
};


// A directory a type's definitions were loaded from: one file each, at that version.
struct DefinitionDirectory
{
	std::string path;
	entt::meta_type type;
	std::uint32_t version{};
};


// Typed, reflected definitions loaded from data and overridable by mods: a vehicle class, a good, a
// platform module. The game declares each type with Reflect, its Saved fields what a file sets.
//
// A definition is one YAML file under a directory, in YamlArchive's form, and its name is the
// file's path under the directory without ".yaml": "defs/vehicles/military/corvette.yaml" loaded
// from "defs/vehicles" is "military/corvette". A mod changes definitions in layers, through the VFS's
// mounts, the bottom mount's first:
//   - a whole file at the same path replaces the definition, and everything below it;
//   - a patch beside it, "military/corvette.patch.yaml", changes the fields it names and keeps the
//     rest, merged as YamlArchive::ReadLayered says (a mapping key by key, a null removing a field,
//     a sequence tagged !append or !merge=<field> added to or merged into the one below), so two
//     mods can each change one definition, and a mod need not copy what it does not change;
//   - a file at a new path adds a definition.
// A mount's patch goes over its own whole file, and patches over the topmost whole file in mount
// order. A patch with no whole file under it is refused, so a definition's name cannot end in
// ".patch". Each change a mount makes to another's definition is logged, naming the mounts. Saves
// refer to definitions by name, so a save holds none, and a definition's format can change without
// one.
//
// A type's files, and its patches, are each read through its YAML migrations when it has them, so
// a mod written against an earlier version of a definition would still load after the type gains a
// field or renames one. No migration is written until player testing, when owned files are rewritten
// in place instead (docs/decisions.md, "Persistence").
//
// Definitions are loaded at start-up and read by the simulation, so they are kept in ordered maps:
// Names() and any walk over them is the same on every run.
class DefinitionRegistry
{
  public:
	explicit DefinitionRegistry(const Vfs::FileSystem &fileSystem);

	// What a load does with a definition that does not read: none, for a type the game cannot run
	// without, throws, and the type's previous set stays; one, for a type whose definitions are each
	// optional (a mod's script), is given the error and the definition is left out of the set.
	using Refused = std::function<void(const Serialise::FormatError &error)>;

	// From now on a definition that does not read ends no load, whatever its policy: every fault in it
	// is told, and the set has it with what did read, so that what looks it up goes on. For a check of
	// a game's content, whose world is not then made.
	void TellFaults(Refused told)
	{
		m_told = std::move(told);
	}

	// Loads every definition of the type under the directory, replacing the type's previous set.
	// A file or a patch that does not fit the type, or is of another version, is refused as the
	// policy says, with a FormatError naming the file and its mount. Throws UnsupportedTypeError for a
	// type Reflect does not know as a class.
	void Load(
	    const entt::meta_type &type, std::string_view virtualDirectory,
	    Serialise::FormatVersion version, const Refused &refused = {});

	template <typename T>
	void Load(
	    std::string_view virtualDirectory, Serialise::FormatVersion version,
	    const Refused &refused = {})
	{
		Load(entt::resolve<T>(), virtualDirectory, version, refused);
	}

	// The same, with a file of an earlier version migrated first; one of a version the chain does
	// not reach is refused as above. The chain's format is the type's name, as Reflect has it.
	void Load(
	    const entt::meta_type &type, std::string_view virtualDirectory,
	    const Serialise::YamlMigrations &migrations);

	template <typename T>
	void Load(std::string_view virtualDirectory, const Serialise::YamlMigrations &migrations)
	{
		Load(entt::resolve<T>(), virtualDirectory, migrations);
	}

	// The definition of that name, or null. Valid until the type is loaded again.
	const entt::meta_any *Find(const entt::meta_type &type, std::string_view name) const;

	template <typename T> const T *Find(std::string_view name) const
	{
		const entt::meta_any *definition = Find(entt::resolve<T>(), name);
		return definition ? definition->try_cast<T>() : nullptr;
	}

	// The files the definition was read from, as the VFS selected them when the type was loaded, so a
	// caller names a definition's sources without reading the file system again, which may have
	// changed: the topmost whole file first, then the patches over it, each mount's in mount order.
	// A whole file below that one was replaced and a patch below it is gone, so neither is listed.
	// Empty for a name not loaded; valid until the type is loaded again.
	std::span<const DefinitionSource> Sources(const entt::meta_type &type, std::string_view name) const;

	template <typename T> std::span<const DefinitionSource> Sources(std::string_view name) const
	{
		return Sources(entt::resolve<T>(), name);
	}

	// The type's definition names, sorted.
	std::vector<std::string> Names(const entt::meta_type &type) const;

	template <typename T> std::vector<std::string> Names() const
	{
		return Names(entt::resolve<T>());
	}

	// Every directory loaded from, sorted: what a description of a game's definitions goes by.
	std::span<const DefinitionDirectory> Directories() const
	{
		return m_directories;
	}

	// The files it loads from, which a definition naming a file of its own is read through (a
	// vehicle's collision file).
	const Vfs::FileSystem &Files() const
	{
		return m_fileSystem;
	}

  private:
	struct Record
	{
		entt::meta_any definition;
		std::vector<DefinitionSource> sources;
	};

	using Definitions = std::map<std::string, Record, std::less<>>;

	const Record *FindRecord(const entt::meta_type &type, std::string_view name) const;

	void LoadWith(
	    const entt::meta_type &type, std::string_view virtualDirectory,
	    Serialise::FormatVersion version,
	    const std::function<entt::meta_any(
	        std::span<const Serialise::YamlLayer>, const Serialise::Check *pCheck)> &read,
	    const Refused &refused = {});

	const Vfs::FileSystem &m_fileSystem;
	std::map<entt::id_type, Definitions> m_types;
	std::vector<DefinitionDirectory> m_directories;
	Refused m_told;
};
} // namespace Jettison::Sim
