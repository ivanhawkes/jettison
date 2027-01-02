#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <sys/stat.h>
#include <system_error>
#include <vector>

#include <jettison/core/Descriptor.h>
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

// A regular file open for reading: opened without blocking, so a path that has become a FIFO or a
// device is refused at once rather than waited on, and its status taken from the descriptor, never
// from the path, which may name another file by then.
class File
{
  public:
	// Nothing for a path that names no regular file; throws std::runtime_error naming the path for any
	// other failure, as a directory on the way that may not be searched.
	static std::optional<File> Open(const std::filesystem::path &path);

	int Descriptor() const
	{
		return m_descriptor.Get();
	}

	// The status now, which a write in place since the file was opened changes. Throws
	// std::runtime_error naming the path.
	struct stat Status() const;

  private:
	File(Core::UniqueDescriptor descriptor, std::string name);

	Core::UniqueDescriptor m_descriptor;
	std::string m_name;
};

// A file's time from its status (st_mtim). The file clock holds a narrower span than a file
// system's times, so one past either of its ends is held at that end.
std::filesystem::file_time_type TimeOf(const timespec &time);

// Whether a path that could not be looked up names nothing, as a link to nothing does, where any other
// error leaves unknown what is there.
bool IsAbsent(const std::error_code &error);

// Calls visit with the path of every regular file below the directory, links followed, in no order.
// check, when there is one, has each link before it is followed, and throws to stop. Throws
// std::runtime_error naming a directory that cannot be listed or a file that cannot be looked up.
void VisitFiles(
    const std::filesystem::path &directory,
    const std::function<void(const std::filesystem::path &)> &visit,
    const std::function<void(const std::filesystem::path &)> &check = {});

// confined is Mount::confined.
std::shared_ptr<const Source> MakeDirectorySource(std::filesystem::path root, bool confined);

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
} // namespace Jettison::Vfs::Detail
