#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include <jettison/script/Files.h>

namespace Jettison::Script
{
class ScriptHost;
}

namespace Jettison::Vfs
{
class FileSystem;
}

namespace Jettison::App
{
// Where the mods' own files are in the player's folder, each mod's in a directory of its name.
inline constexpr std::string_view kModFilesDirectory = "mod-files";

// The files the mods' scripts keep, in the file system's writable mount and read from no other, so that
// no package's file passes for the player's.
class ModFiles final : public Script::Files
{
  public:
	// Keeps them for the host's scripts until it goes. Both outlive it, and the file system has a
	// writable mount.
	ModFiles(const Vfs::FileSystem &files, Script::ScriptHost &scripts);

	~ModFiles() override;

	ModFiles(const ModFiles &) = delete;

	ModFiles &operator=(const ModFiles &) = delete;

	bool Write(
	    std::string_view mount, std::string_view name, std::span<const std::byte> bytes) override;

	std::optional<std::vector<std::byte>> Read(
	    std::string_view mount, std::string_view name) const override;

	std::vector<std::string> Names(std::string_view mount) const override;

  private:
	// The size of a file there, nothing for none.
	std::optional<std::uint64_t> SizeOf(const std::string &path) const;

	const Vfs::FileSystem &m_files;
	Script::ScriptHost &m_scripts;
	std::size_t m_mount{0};
};
} // namespace Jettison::App
