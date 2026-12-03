#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <jettison/vfs/FileSystem.h>

namespace Jettison::Vfs::Detail
{
// What a mount reads from: a directory or a pack. Paths reaching it are valid virtual paths; the
// calls are const and safe from any thread.
class Source
{
  public:
	virtual ~Source() = default;

	// The file's time and size, with no mount set.
	virtual std::optional<FileInfo> Find(std::string_view virtualPath) const = 0;

	virtual std::optional<std::vector<std::byte>> Read(std::string_view virtualPath) const = 0;

	virtual std::optional<std::vector<std::byte>> ReadRange(
	    std::string_view virtualPath, std::uint64_t offset, std::uint64_t size) const = 0;

	// ReadRange of the file Find gave the info of, with no mount set, from that file alone: nullopt
	// once the path names another file or none.
	virtual std::optional<std::vector<std::byte>> ReadRangeOf(
	    const FileInfo &info, std::string_view virtualPath, std::uint64_t offset,
	    std::uint64_t size) const = 0;

	// Appends every file under the directory (a valid virtual path, or empty for the root).
	virtual void List(std::string_view virtualDirectory, std::vector<std::string> &paths) const = 0;

	// Picks up a change to what the source reads from, where it can; a directory has none to pick up.
	virtual void Refresh() const
	{
	}

	// The key a signed pack's signature was checked against as it was opened; nothing for a
	// directory or a pack not signed.
	virtual std::optional<PackKey> Signer() const
	{
		return std::nullopt;
	}
};

std::shared_ptr<const Source> MakeDirectorySource(std::filesystem::path root);

// Throws std::runtime_error naming the pack and what is wrong with it.
std::shared_ptr<const Source> MakePackSource(const std::filesystem::path &pack);

// Throws std::runtime_error naming the file unless the range lies within its size.
void CheckRange(
    std::string_view what, std::uint64_t offset, std::uint64_t size, std::uint64_t fileSize);

// The size bytes at the offset of an open file, read with pread, which keeps no file position, so
// threads read one descriptor at once. Throws std::runtime_error naming what for a read that fails
// or a file shorter than the range.
std::vector<std::byte> ReadAt(
    int descriptor, std::uint64_t offset, std::uint64_t size, std::string_view what);

// A file on the disk, whole. Throws std::runtime_error naming it if it cannot be opened or read.
std::vector<std::byte> ReadWhole(const std::filesystem::path &path);
} // namespace Jettison::Vfs::Detail
