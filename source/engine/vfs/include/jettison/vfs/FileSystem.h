#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include <jettison/vfs/Mount.h>

namespace Jettison::Vfs
{
namespace Detail
{
class Source;
}

// Enough to tell that the file a path names has changed, or that another mount's now shadows it
// (the resource manager's hot reload, a script's reload). A file in a pack has the pack's time, its
// own size and how many times the pack has been opened again (FileSystem::Refresh), so a pack
// replaced changes every file's info, even one written to keep its time and its files' sizes, and
// the resource manager reloads them all.
struct FileInfo
{
	std::size_t mount{0};
	std::filesystem::file_time_type time{};
	std::uintmax_t size{0};
	std::uint64_t revision{0};

	// Held compressed in its pack, so any range of it is cut from the whole file decompressed
	// (ReadRangeInMount): a reader that would read it a range at a time reads it whole once instead.
	bool compressed{false};

	// A loose file's identity on the disk and the time its inode last changed, none for a file in a
	// pack: a file put in its place at the same size and time is another inode, and one written in
	// place and given its old time back has a later change time.
	std::uint64_t device{0};
	std::uint64_t inode{0};
	std::filesystem::file_time_type changed{};

	bool operator==(const FileInfo &) const = default;
};

struct Layer
{
	std::size_t mount{0};
	std::vector<std::byte> bytes;
};

// One file of a path read with its patches (FileSystem::ReadPatched).
struct PatchedLayer
{
	std::size_t mount{0};
	bool patch{false};

	// What an error about it names: the path and the mount, "scene/main.patch.yaml in 'mod:a'".
	std::string name;
	std::vector<std::byte> bytes;
};

struct PatchedFile
{
	// The topmost whole file first, then the patches over it, each mount's in mount order: what a
	// reader merges, or appends, in that order.
	std::vector<PatchedLayer> layers;

	// Whether the whole file hides a file of a mount below it, which a mod's replacing the base is.
	bool replaced{false};
};

// Mounts in order (base, DLC, mods, user). Whether a mount is a directory or a pack file is
// invisible to callers.
//
// A virtual path is relative to every mount's root, with forward slashes: "models/arm.glb". Its
// segments are not empty, ".", or "..", and it holds no backslash, colon or control character, so
// data cannot name a file outside a mount, and a path a mod uses means the same on every platform.
// A path that breaks these rules is an error in the data that names it, and every call below
// throws std::invalid_argument for one rather than answering as if the file were absent. Paths
// are case-sensitive, as the disk is. A symbolic link inside a mounted directory is followed, but
// for one that leads out of a confined mount (Mount::confined), which is a std::runtime_error.
//
// Mounts are added at start-up, before any reader runs; after that the const calls are safe from
// any thread, the resource manager's I/O worker included, and as SetHidden is called too.
class FileSystem
{
  public:
	FileSystem();

	~FileSystem();

	// Moved, never copied: a mount's open pack is the one file system's.
	FileSystem(FileSystem &&) noexcept;

	FileSystem &operator=(FileSystem &&) noexcept;

	FileSystem(const FileSystem &) = delete;

	FileSystem &operator=(const FileSystem &) = delete;

	// A source that is a regular file is mounted as a pack. Throws std::invalid_argument for a
	// mount with no name, a name already mounted, a second writable mount or a mount after the
	// writable one, and std::runtime_error for a read-only source that is neither a directory nor a
	// pack, naming what is wrong with it, or one not signed by the mount's key (Mount::key). A
	// writable source is a directory, created if it does not exist yet.
	void AddMount(Mount mount);

	// Unmounts one, an index into Mounts(), at start-up as AddMount is: those after it move down one,
	// each read from what it was opened on. Throws std::out_of_range for a mount past Mounts().
	void RemoveMount(std::size_t mount);

	// Hides a mount, or shows it: no call finds a hidden one's files but those that are given the mount
	// itself (FindInMount, ReadInMount, ReadRangeInMount, EnumerateInMount, ReadRangeOf). Its place and
	// its index stay, so what has one goes on reading. A call under way on another thread sees it
	// before or after. From the thread that added the mounts; throws std::out_of_range for a mount past
	// Mounts().
	void SetHidden(std::size_t mount, bool hidden);

	// The key a mounted pack is signed by, its signature checked as it was mounted (PackOptions::
	// signer); nothing for a directory or a pack not signed. Throws std::out_of_range for a mount past
	// Mounts().
	std::optional<PackKey> SignerOf(std::size_t mount) const;

	const std::vector<Mount> &Mounts() const
	{
		return m_mounts;
	}

	// Whether the path names a regular file in any mount. Throws as Find does.
	bool Exists(std::string_view virtualPath) const;

	// The topmost file at the path. Its mount is an index into Mounts(). A link to nothing is no file;
	// throws std::runtime_error naming a path that cannot be looked up for any other reason, as one
	// under a directory that may not be searched, rather than finding the file a mount below has there.
	std::optional<FileInfo> Find(std::string_view virtualPath) const;

	// Find for a check of whether the file has changed: nothing for a path that cannot be looked up
	// either, so that it counts as a change, once, and the read that follows says why.
	std::optional<FileInfo> Stamp(std::string_view virtualPath) const;

	// The topmost file's bytes. Throws std::runtime_error if the file is there and cannot be read,
	// or is damaged in its pack, or its pack was written over in place after it was opened.
	std::optional<std::vector<std::byte>> Read(std::string_view virtualPath) const;

	// Find in one mount alone, an index into Mounts(): nullopt when that mount has no such file,
	// though another may. For a file that is used only with another from the same mount, as a
	// model's meshlet page file is with its GLB (docs/rendering.md, "The meshlet page file").
	// Throws std::out_of_range for a mount past Mounts().
	std::optional<FileInfo> FindInMount(std::size_t mount, std::string_view virtualPath) const;

	// The size bytes from the offset of the file at the path in one mount alone, without reading the
	// rest: a loose file and a file stored in a pack are read in place; a compressed one is read
	// whole and cut, as its frame cannot be entered part-way. Throws std::out_of_range for a mount
	// past Mounts(), std::runtime_error naming the file and the range for a range not within it,
	// before anything is allocated, and as Read does.
	std::optional<std::vector<std::byte>> ReadRangeInMount(
	    std::size_t mount, std::string_view virtualPath, std::uint64_t offset,
	    std::uint64_t size) const;

	// ReadRangeInMount of the file Find gave the info of, in the info's mount, from that file alone:
	// nullopt once the path there names another file or none, or the file has changed: a loose file
	// whose info, read from the descriptor read, differs, or which is no regular file (a FIFO is
	// refused, not waited on); a pack opened again since, or written over in place as the range was
	// read. What was checked of a file and the bytes read are of the same file, as they need not be
	// when Find and ReadRangeInMount are called in turn and the file is replaced, or a mount's copy
	// removed, between the two. Throws std::out_of_range for a mount past Mounts(), and as
	// ReadRangeInMount does.
	std::optional<std::vector<std::byte>> ReadRangeOf(
	    const FileInfo &info, std::string_view virtualPath, std::uint64_t offset,
	    std::uint64_t size) const;

	// The bytes the reads of every mount have returned so far (Read, the calls that read in a mount,
	// and the layers and patches), a count a test or a profile takes the difference of to see what a
	// load read: a file stored compressed in a pack counts what it returned, not its frame.
	std::uint64_t BytesRead() const;

	// The file at the path in every mount that has one, the bottom mount's first. Throws as Read
	// does.
	std::vector<Layer> ReadLayers(std::string_view virtualPath) const;

	// Opens again every pack whose file has changed on the disk since it was opened (its time, size
	// or inode), so that the calls above read the new pack: a pack is otherwise read as it was
	// mounted. Meant for development, the resource manager's hot reload calls it before each check. A
	// pack that cannot be opened, as one half written cannot, keeps the old one, is logged, and is
	// tried again when the file changes again; a pack removed from the disk keeps the old one too,
	// still open. Safe from any thread, as the calls above are.
	void Refresh() const;

	// Writes to the writable mount, replacing any file there whole, through Core::WriteFileDurably:
	// the bytes go to a file beside it that no virtual path names, flushed to the disk and renamed
	// over it, and the directory flushed, so a reader, a crash or a power cut never finds half a
	// save, and a save reported written is on the disk. Throws std::logic_error if there is no
	// writable mount, and std::runtime_error if the write fails.
	void Write(std::string_view virtualPath, std::span<const std::byte> bytes) const;

	// A file as a mod may change it without replacing it, the rules the definitions layer by
	// (docs/files-and-mods.md, "Layering definitions"): in each mount a whole file at the path
	// replaces everything below it, and a patch beside it (PatchPath) goes over it, over the topmost
	// whole file and in mount order. Nullopt when no mount has the file or a patch of it. Throws
	// std::runtime_error for a patch with no whole file in any mount, which is a mod's mistake, and
	// as Read does. The path is the whole file's; a mount's patch is read with its own whole.
	std::optional<PatchedFile> ReadPatched(std::string_view virtualPath) const;

	// The path of the patch of a file: "defs/ship.yaml" is patched by "defs/ship.patch.yaml". Throws
	// std::invalid_argument for a path with no extension to put it before.
	static std::string PatchPath(std::string_view virtualPath);

	// Every file under a directory, recursively, across all mounts, each once, sorted. The
	// directory is a virtual path, or empty for the root. A file whose name is not a valid
	// virtual path is not listed, since nothing could name it. Throws std::runtime_error naming a
	// directory that cannot be listed, or a file that cannot be looked up.
	std::vector<std::string> Enumerate(std::string_view virtualDirectory) const;

	// Read in one mount alone, an index into Mounts(): nullopt when that mount has no such file, though
	// another may. Throws std::out_of_range for a mount past Mounts(), and as Read does.
	std::optional<std::vector<std::byte>> ReadInMount(
	    std::size_t mount, std::string_view virtualPath) const;

	// Enumerate in one mount alone, an index into Mounts(): what a package's own files are, read as
	// it was mounted, where mounting its source again could read another pack put in its place.
	// Throws std::out_of_range for a mount past Mounts().
	std::vector<std::string> EnumerateInMount(
	    std::size_t mount, std::string_view virtualDirectory) const;

	// Whether text follows the rules above.
	static bool IsValidPath(std::string_view virtualPath);

  private:
	bool IsShown(std::size_t mount) const;

	std::vector<Mount> m_mounts;

	// One a mount, in the same order.
	std::vector<std::unique_ptr<const Detail::Source>> m_sources;

	// Mount::hidden, for every thread to read.
	std::vector<std::unique_ptr<std::atomic<bool>>> m_hidden;

	// What the sources have returned; held apart so it stays where they count it as this moves.
	std::unique_ptr<std::atomic<std::uint64_t>> m_pBytesRead{
	    std::make_unique<std::atomic<std::uint64_t>>(0)};
};
} // namespace Jettison::Vfs
