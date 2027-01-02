#include <jettison/vfs/FileSystem.h>

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <fcntl.h>
#include <format>
#include <iterator>
#include <ranges>
#include <stdexcept>
#include <sys/stat.h>
#include <system_error>
#include <unistd.h>
#include <utility>

#include <jettison/core/Descriptor.h>
#include <jettison/core/File.h>

#include "Source.h"

namespace Jettison::Vfs
{
namespace
{
// A patch of a file is named for it, the marker before its extension.
constexpr std::string_view kPatchMarker = ".patch";


void Validate(std::string_view virtualPath)
{
	if (!FileSystem::IsValidPath(virtualPath))
		throw std::invalid_argument{std::format("Vfs: '{}' is not a valid virtual path", virtualPath)};
}


// A loose file's info, from stat or from fstat of the descriptor read.
FileInfo InfoOf(const struct stat &status)
{
	FileInfo info;
	info.time = Detail::TimeOf(status.st_mtim);
	info.size = static_cast<std::uintmax_t>(status.st_size);
	info.device = static_cast<std::uint64_t>(status.st_dev);
	info.inode = static_cast<std::uint64_t>(status.st_ino);
	info.changed = Detail::TimeOf(status.st_ctim);
	return info;
}


std::runtime_error LookupError(const std::filesystem::path &path, const std::error_code &error)
{
	return std::runtime_error{
	    std::format("Vfs: {} could not be looked up: {}", path.string(), error.message())};
}

class DirectorySource final : public Detail::Source
{
  public:
	DirectorySource(std::filesystem::path root, bool confined) : m_root{std::move(root)}
	{
		if (confined)
			m_within = std::filesystem::canonical(m_root);
	}


	std::optional<FileInfo> Find(std::string_view virtualPath) const override
	{
		const std::filesystem::path path = m_root / virtualPath;
		CheckWithin(path);
		struct stat status{};
		if (::stat(path.c_str(), &status) != 0)
		{
			const std::error_code error{errno, std::generic_category()};
			if (Detail::IsAbsent(error))
				return std::nullopt;
			throw LookupError(path, error);
		}
		return S_ISREG(status.st_mode) ? std::optional{InfoOf(status)} : std::nullopt;
	}


	std::optional<std::vector<std::byte>> Read(std::string_view virtualPath) const override
	{
		return ReadRangeIf(nullptr, virtualPath, 0, std::nullopt);
	}


	std::optional<std::vector<std::byte>> ReadRange(
	    std::string_view virtualPath, std::uint64_t offset, std::uint64_t size) const override
	{
		return ReadRangeIf(nullptr, virtualPath, offset, size);
	}


	std::optional<std::vector<std::byte>> ReadRangeOf(
	    const FileInfo &info, std::string_view virtualPath, std::uint64_t offset,
	    std::uint64_t size) const override
	{
		return ReadRangeIf(&info, virtualPath, offset, size);
	}


	void List(std::string_view virtualDirectory, std::vector<std::string> &paths) const override
	{
		const std::filesystem::path root = m_root / virtualDirectory;
		CheckWithin(root);
		std::error_code error;
		const bool isDirectory = std::filesystem::is_directory(root, error);
		if (error && !Detail::IsAbsent(error))
			throw LookupError(root, error);
		if (!isDirectory)
			return;
		Detail::VisitFiles(
		    root,
		    [&](const std::filesystem::path &file)
		    {
			    std::string path = file.lexically_relative(m_root).generic_string();
			    if (FileSystem::IsValidPath(path))
				    paths.push_back(std::move(path));
		    },
		    [this](const std::filesystem::path &link) { CheckWithin(link); });
	}

  private:
	// Throws for a path that leads out of a confined mount by a link. What is not there leads nowhere.
	void CheckWithin(const std::filesystem::path &path) const
	{
		if (!m_within)
			return;
		std::error_code error;
		const std::filesystem::path real = std::filesystem::canonical(path, error);
		if (error && Detail::IsAbsent(error))
			return;
		if (error)
			throw LookupError(path, error);
		if (std::ranges::mismatch(*m_within, real).in1 != m_within->end())
			throw std::runtime_error{
			    std::format("Vfs: {} is a link that leads out of {}", path.string(), m_root.string())};
	}


	// The size bytes from the offset, or to the end with no size. A file found is checked after its
	// bytes are read too, so one written in place as they were read fails as well.
	std::optional<std::vector<std::byte>> ReadRangeIf(
	    const FileInfo *pFound, std::string_view virtualPath, std::uint64_t offset,
	    std::optional<std::uint64_t> size) const
	{
		const std::filesystem::path path = m_root / virtualPath;
		CheckWithin(path);
		const std::optional<Detail::File> file = Detail::File::Open(path);
		if (!file)
			return std::nullopt;
		const struct stat status = file->Status();
		if (pFound && InfoOf(status) != *pFound)
			return std::nullopt;
		const auto fileSize = static_cast<std::uint64_t>(status.st_size);
		const std::uint64_t length = size.value_or(fileSize - std::min(offset, fileSize));
		Detail::CheckRange(path.string(), offset, length, fileSize);
		std::vector<std::byte> bytes =
		    Detail::ReadAt(file->Descriptor(), offset, length, path.string());
		if (pFound && InfoOf(file->Status()) != *pFound)
			return std::nullopt;
		return bytes;
	}

	std::filesystem::path m_root;

	// The root with its own links followed, of a confined mount alone.
	std::optional<std::filesystem::path> m_within;
};

// A mount's source, counting the bytes its reads return.
class CountingSource final : public Detail::Source
{
  public:
	CountingSource(std::shared_ptr<const Detail::Source> pSource, std::atomic<std::uint64_t> &count)
	    : m_pSource{std::move(pSource)}, m_count{count}
	{
	}


	std::optional<FileInfo> Find(std::string_view virtualPath) const override
	{
		return m_pSource->Find(virtualPath);
	}


	std::optional<std::vector<std::byte>> Read(std::string_view virtualPath) const override
	{
		return Counted(m_pSource->Read(virtualPath));
	}


	std::optional<std::vector<std::byte>> ReadRange(
	    std::string_view virtualPath, std::uint64_t offset, std::uint64_t size) const override
	{
		return Counted(m_pSource->ReadRange(virtualPath, offset, size));
	}


	std::optional<std::vector<std::byte>> ReadRangeOf(
	    const FileInfo &info, std::string_view virtualPath, std::uint64_t offset,
	    std::uint64_t size) const override
	{
		return Counted(m_pSource->ReadRangeOf(info, virtualPath, offset, size));
	}


	void List(std::string_view virtualDirectory, std::vector<std::string> &paths) const override
	{
		m_pSource->List(virtualDirectory, paths);
	}


	void Refresh() const override
	{
		m_pSource->Refresh();
	}


	std::optional<PackKey> Signer() const override
	{
		return m_pSource->Signer();
	}

  private:
	std::optional<std::vector<std::byte>> Counted(std::optional<std::vector<std::byte>> bytes) const
	{
		if (bytes)
			m_count.fetch_add(bytes->size(), std::memory_order_relaxed);
		return bytes;
	}

	std::shared_ptr<const Detail::Source> m_pSource;
	std::atomic<std::uint64_t> &m_count;
};
} // namespace


bool Detail::IsAbsent(const std::error_code &error)
{
	return error == std::errc::no_such_file_or_directory || error == std::errc::not_a_directory;
}


void Detail::VisitFiles(
    const std::filesystem::path &directory,
    const std::function<void(const std::filesystem::path &)> &visit,
    const std::function<void(const std::filesystem::path &)> &check)
{
	std::error_code error;
	for (auto entry =
	         std::filesystem::recursive_directory_iterator{
	             directory, std::filesystem::directory_options::follow_directory_symlink, error};
	     !error && entry != std::filesystem::recursive_directory_iterator{}; entry.increment(error))
	{
		std::error_code entryError;
		if (check && entry->is_symlink(entryError))
			check(entry->path());
		const bool isFile = entry->is_regular_file(entryError);
		if (entryError && !IsAbsent(entryError))
			throw LookupError(entry->path(), entryError);
		if (isFile)
			visit(entry->path());
	}
	if (error)
		throw std::runtime_error{
		    std::format("Vfs: {} could not be listed: {}", directory.string(), error.message())};
}


std::shared_ptr<const Detail::Source> Detail::MakeDirectorySource(
    std::filesystem::path root, bool confined)
{
	return std::make_shared<DirectorySource>(std::move(root), confined);
}


// The file clock holds about 292 years either side of its epoch (2174 in libstdc++): a time past
// either end is held at that end, rather than refusing a file that reads for its time alone. A loose
// file's identity does not rest on it: the inode's change time is the kernel's own clock.
std::filesystem::file_time_type Detail::TimeOf(const timespec &time)
{
	using std::chrono::seconds;
	using Time = std::filesystem::file_time_type;

	// In seconds until the epochs are shifted: as nanoseconds from 1970, a time past 2262 overflows.
	const seconds since =
	    std::chrono::file_clock::from_sys(std::chrono::sys_seconds{seconds{time.tv_sec}})
	        .time_since_epoch();
	if (since >= std::chrono::floor<seconds>(Time::max().time_since_epoch()))
		return Time::max();
	if (since <= std::chrono::ceil<seconds>(Time::min().time_since_epoch()))
		return Time::min();
	return Time{since + std::chrono::nanoseconds{time.tv_nsec}};
}


std::optional<Detail::File> Detail::File::Open(const std::filesystem::path &path)
{
	Core::UniqueDescriptor descriptor{::open(path.c_str(), O_RDONLY | O_NONBLOCK | O_CLOEXEC)};
	if (descriptor.Get() < 0)
	{
		if (errno == ENOENT || errno == ENOTDIR)
			return std::nullopt;
		throw std::runtime_error{
		    std::format("Vfs: {} could not be opened: {}", path.string(), Core::ErrnoText())};
	}
	File file{std::move(descriptor), path.string()};
	if (!S_ISREG(file.Status().st_mode))
		return std::nullopt;
	return file;
}


Detail::File::File(Core::UniqueDescriptor descriptor, std::string name)
    : m_descriptor{std::move(descriptor)}, m_name{std::move(name)}
{
}


struct stat Detail::File::Status() const
{
	struct stat status{};
	if (::fstat(m_descriptor.Get(), &status) != 0)
		throw std::runtime_error{
		    std::format("Vfs: {} could not be read: {}", m_name, Core::ErrnoText())};
	return status;
}


void Detail::CheckRange(
    std::string_view what, std::uint64_t offset, std::uint64_t size, std::uint64_t fileSize)
{
	if (offset > fileSize || size > fileSize - offset)
		throw std::runtime_error{std::format(
		    "Vfs: {} holds {} bytes, and {} from byte {} are not within them", what, fileSize, size,
		    offset)};
}


std::vector<std::byte> Detail::ReadAt(
    int descriptor, std::uint64_t offset, std::uint64_t size, std::string_view what)
{
	std::vector<std::byte> bytes(static_cast<std::size_t>(size));
	std::size_t done = 0;
	while (done < bytes.size())
	{
		const ssize_t count = ::pread(
		    descriptor, bytes.data() + done, bytes.size() - done, static_cast<off_t>(offset + done));
		if (count < 0 && errno == EINTR)
			continue;
		if (count <= 0)
			throw std::runtime_error{std::format(
			    "Vfs: {} could not be read: {}", what, count < 0 ? Core::ErrnoText() : "it is short")};
		done += static_cast<std::size_t>(count);
	}
	return bytes;
}


FileSystem::FileSystem() = default;


FileSystem::~FileSystem() = default;


FileSystem::FileSystem(FileSystem &&) noexcept = default;


FileSystem &FileSystem::operator=(FileSystem &&) noexcept = default;


bool FileSystem::IsValidPath(std::string_view virtualPath)
{
	if (virtualPath.empty())
		return false;
	for (std::string_view rest = virtualPath;;)
	{
		const std::size_t slash = rest.find('/');
		const std::string_view segment = rest.substr(0, slash);
		if (segment.empty() || segment == "." || segment == "..")
			return false;
		for (const char character : segment)
		{
			if (character == '\\' || character == ':' || static_cast<unsigned char>(character) < 0x20 ||
			    character == 0x7f)
				return false;
		}
		if (slash == std::string_view::npos)
			return true;
		rest.remove_prefix(slash + 1);
	}
}


void FileSystem::AddMount(Mount mount)
{
	if (mount.name.empty())
		throw std::invalid_argument{"Vfs: a mount needs a name"};
	for (const Mount &existing : m_mounts)
	{
		if (existing.name == mount.name)
			throw std::invalid_argument{
			    std::format("Vfs: a mount named '{}' is already mounted", mount.name)};
		if (existing.writable)
			throw std::invalid_argument{std::format(
			    "Vfs: '{}' is mounted after the writable mount '{}', which must be last so a file "
			    "written is the file read",
			    mount.name, existing.name)};
	}

	mount.source = std::filesystem::absolute(mount.source).lexically_normal();
	std::error_code error;
	if (mount.writable)
	{
		std::filesystem::create_directories(mount.source, error);
		if (error)
			throw std::runtime_error{std::format(
			    "Vfs: the writable mount '{}' at {} could not be created: {}", mount.name,
			    mount.source.string(), error.message())};
	}
	std::shared_ptr<const Detail::Source> source;
	if (std::filesystem::is_directory(mount.source, error))
		source = Detail::MakeDirectorySource(mount.source, mount.confined);
	else if (!mount.writable && std::filesystem::is_regular_file(mount.source, error))
	{
		try
		{
			source = Detail::MakePackSource(mount.source);
		}
		catch (const std::runtime_error &problem)
		{
			throw std::runtime_error{
			    std::format("Vfs: the mount '{}' cannot be read: {}", mount.name, problem.what())};
		}
	}
	else
		throw std::runtime_error{std::format(
		    "Vfs: the mount '{}' at {} is not a directory{}", mount.name, mount.source.string(),
		    mount.writable ? "" : " or a pack")};
	if (mount.key && source->Signer() != mount.key)
	{
		const std::optional<PackKey> signer = source->Signer();
		throw std::runtime_error{std::format(
		    "Vfs: the mount '{}' at {} must be signed by {}, and is {}", mount.name,
		    mount.source.string(), PackKeyText(*mount.key),
		    signer ? "signed by " + PackKeyText(*signer) : std::string{"not signed"})};
	}
	m_hidden.push_back(std::make_unique<std::atomic<bool>>(mount.hidden));
	m_mounts.push_back(std::move(mount));
	m_sources.push_back(std::make_unique<CountingSource>(std::move(source), *m_pBytesRead));
}


void FileSystem::RemoveMount(std::size_t mount)
{
	if (mount >= m_mounts.size())
		throw std::out_of_range(
		    std::format("no mount {} to remove: {} are mounted", mount, m_mounts.size()));
	m_mounts.erase(m_mounts.begin() + static_cast<std::ptrdiff_t>(mount));
	m_sources.erase(m_sources.begin() + static_cast<std::ptrdiff_t>(mount));
	m_hidden.erase(m_hidden.begin() + static_cast<std::ptrdiff_t>(mount));
}


void FileSystem::SetHidden(std::size_t mount, bool hidden)
{
	m_hidden.at(mount)->store(hidden, std::memory_order_relaxed);
	m_mounts[mount].hidden = hidden;
}


bool FileSystem::IsShown(std::size_t mount) const
{
	return !m_hidden[mount]->load(std::memory_order_relaxed);
}


std::optional<PackKey> FileSystem::SignerOf(std::size_t mount) const
{
	return m_sources.at(mount)->Signer();
}


std::uint64_t FileSystem::BytesRead() const
{
	return m_pBytesRead->load(std::memory_order_relaxed);
}


bool FileSystem::Exists(std::string_view virtualPath) const
{
	return Find(virtualPath).has_value();
}


std::optional<FileInfo> FileSystem::Find(std::string_view virtualPath) const
{
	Validate(virtualPath);
	for (std::size_t index = m_sources.size(); index-- > 0;)
	{
		if (!IsShown(index))
			continue;
		if (std::optional<FileInfo> info = m_sources[index]->Find(virtualPath))
		{
			info->mount = index;
			return info;
		}
	}
	return std::nullopt;
}


std::optional<FileInfo> FileSystem::Stamp(std::string_view virtualPath) const
{
	try
	{
		return Find(virtualPath);
	}
	catch (const std::runtime_error &)
	{
		return std::nullopt;
	}
}


std::optional<std::vector<std::byte>> FileSystem::Read(std::string_view virtualPath) const
{
	Validate(virtualPath);
	for (std::size_t index = m_sources.size(); index-- > 0;)
	{
		if (!IsShown(index))
			continue;
		if (std::optional<std::vector<std::byte>> bytes = m_sources[index]->Read(virtualPath))
			return bytes;
	}
	return std::nullopt;
}


std::optional<FileInfo> FileSystem::FindInMount(std::size_t mount, std::string_view virtualPath) const
{
	Validate(virtualPath);
	if (mount >= m_sources.size())
		throw std::out_of_range(
		    std::format(
		        "no mount {} to find {} in: {} are mounted", mount, virtualPath, m_sources.size()));
	std::optional<FileInfo> info = m_sources[mount]->Find(virtualPath);
	if (info)
		info->mount = mount;
	return info;
}


std::optional<std::vector<std::byte>> FileSystem::ReadRangeInMount(
    std::size_t mount, std::string_view virtualPath, std::uint64_t offset, std::uint64_t size) const
{
	Validate(virtualPath);
	if (mount >= m_sources.size())
		throw std::out_of_range(
		    std::format(
		        "no mount {} to read {} from: {} are mounted", mount, virtualPath, m_sources.size()));
	return m_sources[mount]->ReadRange(virtualPath, offset, size);
}


std::optional<std::vector<std::byte>> FileSystem::ReadRangeOf(
    const FileInfo &info, std::string_view virtualPath, std::uint64_t offset, std::uint64_t size) const
{
	Validate(virtualPath);
	if (info.mount >= m_sources.size())
		throw std::out_of_range(
		    std::format(
		        "no mount {} to read {} from: {} are mounted", info.mount, virtualPath,
		        m_sources.size()));
	FileInfo found = info;
	found.mount = 0;
	return m_sources[info.mount]->ReadRangeOf(found, virtualPath, offset, size);
}


std::vector<Layer> FileSystem::ReadLayers(std::string_view virtualPath) const
{
	Validate(virtualPath);
	std::vector<Layer> layers;
	for (std::size_t index = 0; index < m_sources.size(); ++index)
	{
		if (!IsShown(index))
			continue;
		if (std::optional<std::vector<std::byte>> bytes = m_sources[index]->Read(virtualPath))
			layers.push_back({index, std::move(*bytes)});
	}
	return layers;
}


void FileSystem::Refresh() const
{
	for (const auto &source : m_sources)
		source->Refresh();
}


std::string FileSystem::PatchPath(std::string_view virtualPath)
{
	Validate(virtualPath);
	const std::size_t name = virtualPath.rfind('/') + 1;
	const std::size_t dot = virtualPath.rfind('.');
	if (dot == std::string_view::npos || dot <= name)
		throw std::invalid_argument{
		    std::format("Vfs: '{}' has no extension to patch beside", virtualPath)};
	return std::format("{}{}{}", virtualPath.substr(0, dot), kPatchMarker, virtualPath.substr(dot));
}


std::optional<PatchedFile> FileSystem::ReadPatched(std::string_view virtualPath) const
{
	const std::string patchPath = PatchPath(virtualPath);

	// From the top down to the topmost whole file, in each mount its patch and then its whole file, and
	// so turned about afterwards. Nothing below it is read.
	PatchedFile file;
	const auto take = [&](std::size_t mount, const std::string &path, bool patch)
	{
		std::optional<std::vector<std::byte>> bytes = m_sources[mount]->Read(path);
		if (bytes)
			file.layers.push_back(
			    {mount, patch, std::format("{} in '{}'", path, m_mounts[mount].name),
			     std::move(*bytes)});
		return bytes.has_value();
	};
	const std::string wholePath{virtualPath};
	std::size_t mount = m_sources.size();
	bool whole = false;
	while (!whole && mount > 0)
	{
		--mount;
		if (!IsShown(mount))
			continue;
		take(mount, patchPath, true);
		whole = take(mount, wholePath, false);
	}
	if (file.layers.empty())
		return std::nullopt;
	if (!whole)
		throw std::runtime_error{
		    std::format("Vfs: {} patches a file that no mount has a whole file for", patchPath)};
	std::ranges::reverse(file.layers);
	while (!file.replaced && mount > 0)
	{
		--mount;
		file.replaced =
		    IsShown(mount) && (m_sources[mount]->Find(wholePath) || m_sources[mount]->Find(patchPath));
	}
	return file;
}


void FileSystem::Write(std::string_view virtualPath, std::span<const std::byte> bytes) const
{
	Validate(virtualPath);
	const auto mount =
	    std::ranges::find_if(m_mounts, [](const Mount &candidate) { return candidate.writable; });
	if (mount == m_mounts.end())
		throw std::logic_error{
		    std::format("Vfs: '{}' cannot be written: there is no writable mount", virtualPath)};

	const std::filesystem::path path = mount->source / virtualPath;
	try
	{
		Core::WriteFileDurably(path, bytes);
	}
	catch (const std::runtime_error &error)
	{
		throw std::runtime_error{std::format("Vfs: {}", error.what())};
	}
}


std::vector<std::string> FileSystem::Enumerate(std::string_view virtualDirectory) const
{
	if (!virtualDirectory.empty())
		Validate(virtualDirectory);

	std::vector<std::string> paths;
	for (std::size_t index = 0; index < m_sources.size(); ++index)
		if (IsShown(index))
			m_sources[index]->List(virtualDirectory, paths);
	std::ranges::sort(paths);
	const auto duplicates = std::ranges::unique(paths);
	paths.erase(duplicates.begin(), duplicates.end());
	return paths;
}


std::optional<std::vector<std::byte>> FileSystem::ReadInMount(
    std::size_t mount, std::string_view virtualPath) const
{
	Validate(virtualPath);
	if (mount >= m_sources.size())
		throw std::out_of_range(
		    std::format(
		        "no mount {} to read {} from: {} are mounted", mount, virtualPath, m_sources.size()));
	return m_sources[mount]->Read(virtualPath);
}


std::vector<std::string> FileSystem::EnumerateInMount(
    std::size_t mount, std::string_view virtualDirectory) const
{
	if (!virtualDirectory.empty())
		Validate(virtualDirectory);
	if (mount >= m_sources.size())
		throw std::out_of_range(
		    std::format(
		        "no mount {} to list {} in: {} are mounted", mount, virtualDirectory,
		        m_sources.size()));
	std::vector<std::string> paths;
	m_sources[mount]->List(virtualDirectory, paths);
	std::ranges::sort(paths);
	return paths;
}
} // namespace Jettison::Vfs
