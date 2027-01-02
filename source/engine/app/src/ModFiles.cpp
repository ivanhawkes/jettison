#include "ModFiles.h"

#include <format>

#include <jettison/core/Log.h>
#include <jettison/host/Package.h>
#include <jettison/script/ScriptHost.h>
#include <jettison/vfs/FileSystem.h>

namespace Jettison::App
{
namespace
{
constexpr Core::Category kModFiles{"mods"};

// Where the files of a script are that is no mod's but the game's own, apart from any mod's name.
constexpr std::string_view kGameFilesDirectory = "game-files";


std::string DirectoryOf(std::string_view mount)
{
	return mount.starts_with(Host::kModMountPrefix)
	           ? std::format("{}/{}", kModFilesDirectory, mount.substr(Host::kModMountPrefix.size()))
	           : std::format("{}/{}", kGameFilesDirectory, mount);
}
} // namespace


ModFiles::ModFiles(const Vfs::FileSystem &files, Script::ScriptHost &scripts)
    : m_files{files}, m_scripts{scripts}
{
	while (!m_files.Mounts().at(m_mount).writable)
		++m_mount;
	m_scripts.KeepFilesBy(this);
}


ModFiles::~ModFiles()
{
	m_scripts.KeepFilesBy(nullptr);
}


std::optional<std::uint64_t> ModFiles::SizeOf(const std::string &path) const
{
	const std::optional<Vfs::FileInfo> info = m_files.FindInMount(m_mount, path);
	return info ? std::optional<std::uint64_t>{info->size} : std::nullopt;
}


bool ModFiles::Write(std::string_view mount, std::string_view name, std::span<const std::byte> bytes)
{
	const Script::HostLimits &limits = m_scripts.Limits();
	const std::string directory = DirectoryOf(mount);
	const std::string path = std::format("{}/{}", directory, name);
	std::size_t count = 1;
	std::uint64_t all = bytes.size();
	for (const std::string &kept : m_files.EnumerateInMount(m_mount, directory))
		if (kept != path)
		{
			++count;
			all += SizeOf(kept).value_or(0);
		}
	if (bytes.size() > limits.fileBytes || count > limits.files || all > limits.filesBytes)
	{
		Core::Log(
		    Core::Severity::Warning, kModFiles,
		    "'{}' is not kept in {}: {} bytes of it, {} files and {} bytes in all, and a mod may have "
		    "{}, {} and {}",
		    name, directory, bytes.size(), count, all, limits.fileBytes, limits.files,
		    limits.filesBytes);
		return false;
	}
	m_files.Write(path, bytes);
	return true;
}


std::optional<std::vector<std::byte>> ModFiles::Read(
    std::string_view mount, std::string_view name) const
{
	const std::string path = std::format("{}/{}", DirectoryOf(mount), name);
	const std::optional<std::uint64_t> size = SizeOf(path);
	if (!size)
		return std::nullopt;

	// One that the player put there, which the mod would not have been let write.
	if (*size > m_scripts.Limits().fileBytes)
	{
		Core::Log(
		    Core::Severity::Warning, kModFiles, "{} is not read: {} bytes, and a mod's may have {}",
		    path, *size, m_scripts.Limits().fileBytes);
		return std::nullopt;
	}
	return m_files.ReadInMount(m_mount, path);
}


std::vector<std::string> ModFiles::Names(std::string_view mount) const
{
	const std::string directory = DirectoryOf(mount) + "/";
	std::vector<std::string> names;
	for (const std::string &path : m_files.EnumerateInMount(m_mount, DirectoryOf(mount)))
		if (std::string name = path.substr(directory.size()); Script::IsFileName(name))
			names.push_back(std::move(name));
	return names;
}
} // namespace Jettison::App
