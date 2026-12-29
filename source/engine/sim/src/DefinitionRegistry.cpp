#include <jettison/sim/DefinitionRegistry.h>

#include <jettison/core/Log.h>
#include <jettison/core/Text.h>
#include <jettison/reflect/Reflect.h>
#include <jettison/serialise/Migration.h>
#include <jettison/vfs/FileSystem.h>

#include <algorithm>
#include <format>
#include <optional>
#include <set>
#include <span>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace Jettison::Sim
{
namespace
{
constexpr Core::Category kDefinitions{"definitions"};
constexpr std::string_view kExtension = ".yaml";
constexpr std::string_view kPatchExtension = ".patch.yaml";


// "patched by 'mod:a', 'mod:b'": the mounts named, in order.
std::string MountNames(const Vfs::FileSystem &fileSystem, std::span<const Vfs::PatchedLayer> sources)
{
	return Core::Join(
	    sources, ", ", [&](const Vfs::PatchedLayer &source)
	    { return std::format("'{}'", fileSystem.Mounts()[source.mount].name); });
}
} // namespace


DefinitionRegistry::DefinitionRegistry(const Vfs::FileSystem &fileSystem) : m_fileSystem{fileSystem}
{
}


void DefinitionRegistry::Load(
    const entt::meta_type &type, std::string_view virtualDirectory, Serialise::FormatVersion version,
    const Refused &refused)
{
	LoadWith(
	    type, virtualDirectory, version,
	    [&type, version](std::span<const Serialise::YamlLayer> layers, const Serialise::Check *pCheck)
	    { return Serialise::YamlArchive::ReadLayered(layers, type, version, pCheck); }, refused);
}


void DefinitionRegistry::Load(
    const entt::meta_type &type, std::string_view virtualDirectory,
    const Serialise::YamlMigrations &migrations)
{
	LoadWith(
	    type, virtualDirectory, migrations.Current(),
	    [&type,
	     &migrations](std::span<const Serialise::YamlLayer> layers, const Serialise::Check *pCheck)
	    { return Serialise::YamlArchive::ReadLayered(layers, type, migrations, pCheck); });
}


void DefinitionRegistry::LoadWith(
    const entt::meta_type &type, std::string_view virtualDirectory, Serialise::FormatVersion version,
    const std::function<
        entt::meta_any(std::span<const Serialise::YamlLayer>, const Serialise::Check *pCheck)> &read,
    const Refused &refused)
{
	if (!Reflect::RegisteredType(type) || !type.is_class())
		throw Serialise::UnsupportedTypeError{std::format(
		    "Definitions: '{}' is not a class registered with Reflect",
		    type ? type.info().name() : "(none)")};

	const auto place =
	    std::ranges::lower_bound(m_directories, virtualDirectory, {}, &DefinitionDirectory::path);
	if (place == m_directories.end() || place->path != virtualDirectory)
		m_directories.insert(place, {std::string{virtualDirectory}, type, version.version});

	// Every definition the directory names, whole or patched, each once and in order.
	const std::string prefix =
	    virtualDirectory.empty() ? std::string{} : std::string{virtualDirectory} + '/';
	std::set<std::string> names;
	for (const std::string &path : m_fileSystem.Enumerate(virtualDirectory))
	{
		if (!path.ends_with(kExtension))
			continue;
		const std::size_t suffix =
		    path.ends_with(kPatchExtension) ? kPatchExtension.size() : kExtension.size();
		names.insert(path.substr(prefix.size(), path.size() - prefix.size() - suffix));
	}

	const auto refusalOf = [](const std::runtime_error &error)
	{ return Serialise::FormatError{std::format("Definitions: {}", error.what())}; };
	const Serialise::Check check{
	    [&](const Serialise::FormatError &fault) { m_told(refusalOf(fault)); },
	    [this](const std::string &path)
	    { return Vfs::FileSystem::IsValidPath(path) && m_fileSystem.Exists(path); }};

	// Built aside and swapped in, so a bad file leaves the type's previous set in place.
	Definitions definitions;
	for (const std::string &name : names)
	{
		// The shared rules of a layered file (Vfs::FileSystem::ReadPatched), and a definition of a
		// version the type's migrations do not reach, are refused like any file that does not fit. The
		// archive's errors name the layers, each a file and its mount.
		const std::string path = prefix + name + std::string{kExtension};
		std::optional<Vfs::PatchedFile> file;
		entt::meta_any definition;
		try
		{
			file = m_fileSystem.ReadPatched(path);
			if (file)
				definition = read(Serialise::LayersOf(*file), m_told ? &check : nullptr);
		}
		catch (const std::runtime_error &error)
		{
			const Serialise::FormatError refusal = refusalOf(error);
			if (m_told)
			{
				m_told(refusal);
				definitions.emplace(name, Record{type.construct(), {}});
				continue;
			}
			if (!refused)
				throw refusal;
			refused(refusal);
			continue;
		}
		if (!file)
			continue;
		const std::span<const Vfs::PatchedLayer> layered{file->layers};
		Record record{std::move(definition), {}};
		for (const Vfs::PatchedLayer &layer : layered)
			record.sources.push_back(
			    {layer.patch ? Vfs::FileSystem::PatchPath(path) : path, layer.mount, layer.patch});
		definitions.emplace(name, std::move(record));

		// What a mod changes is said, so a player whose game differs can see which mod did it.
		if (file->replaced || layered.size() > 1)
		{
			const std::span<const Vfs::PatchedLayer> patches = layered.subspan(1);
			Core::Log(
			    Core::Severity::Info, kDefinitions, "{}{}: {}{}{}", prefix, name,
			    file->replaced
			        ? std::format("replaced by '{}'", m_fileSystem.Mounts()[layered.front().mount].name)
			        : std::string{},
			    file->replaced && !patches.empty() ? " and " : "",
			    patches.empty() ? std::string{} : "patched by " + MountNames(m_fileSystem, patches));
		}
	}
	m_types[type.info().hash()] = std::move(definitions);
}


const DefinitionRegistry::Record *DefinitionRegistry::FindRecord(
    const entt::meta_type &type, std::string_view name) const
{
	const auto definitions = m_types.find(type.info().hash());
	if (definitions == m_types.end())
		return nullptr;
	const auto found = definitions->second.find(name);
	return found == definitions->second.end() ? nullptr : &found->second;
}


const entt::meta_any *DefinitionRegistry::Find(const entt::meta_type &type, std::string_view name) const
{
	const Record *record = FindRecord(type, name);
	return record ? &record->definition : nullptr;
}


std::span<const DefinitionSource> DefinitionRegistry::Sources(
    const entt::meta_type &type, std::string_view name) const
{
	const Record *record = FindRecord(type, name);
	return record ? std::span<const DefinitionSource>{record->sources}
	              : std::span<const DefinitionSource>{};
}


std::vector<std::string> DefinitionRegistry::Names(const entt::meta_type &type) const
{
	std::vector<std::string> names;
	if (const auto definitions = m_types.find(type.info().hash()); definitions != m_types.end())
	{
		for (const auto &[name, definition] : definitions->second)
			names.push_back(name);
	}
	return names;
}
} // namespace Jettison::Sim
