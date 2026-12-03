#include <jettison/vfs/Pack.h>

#include <jettison/core/Log.h>
#include <jettison/vfs/FileSystem.h>

#include <sodium.h>
#include <zstd.h>

#include <algorithm>
#include <array>
#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <format>
#include <fstream>
#include <limits>
#include <memory>
#include <mutex>
#include <span>
#include <stdexcept>
#include <string_view>
#include <sys/stat.h>
#include <system_error>
#include <unistd.h>
#include <utility>

#include "Source.h"

namespace Jettison::Vfs
{
namespace
{
constexpr Core::Category kVfs{"vfs"};

constexpr std::array<char, 8> kMagic{'J', 'E', 'T', 'P', 'A', 'C', 'K', '\0'};
constexpr std::size_t kHeaderSize = 8 + 4 + 4 + 8 + 8;

// A record's fixed part: its path's length, its method, its offset and its two sizes.
constexpr std::size_t kRecordSize = 4 + 1 + 8 + 8 + 8;

// The most a zstd frame's bytes can decompress to, each: a block regenerates at most
// ZSTD_BLOCKSIZE_MAX (128 KiB) and takes four bytes at the least, its 3-byte header and an RLE block's
// one byte (RFC 8878, 3.1.1.2). A size an index claims past it is refused before it is allocated.
constexpr std::uint64_t kZstdMostPerByte = ZSTD_BLOCKSIZE_MAX / 4;

// A signed pack's end: its signer's public key, then the signature of every byte before them.
constexpr std::size_t kSignatureBytes = crypto_sign_BYTES;
constexpr std::size_t kTrailerSize = kPackKeyBytes + kSignatureBytes;
static_assert(kPackKeyBytes == crypto_sign_PUBLICKEYBYTES && kPackKeyBytes == crypto_sign_SEEDBYTES);

// How much of a pack is read at a time as its signature is made or checked.
constexpr std::size_t kSigningChunk = std::size_t{1} << 20;


void StartSodium()
{
	static const bool started = sodium_init() >= 0;
	if (!started)
		throw std::runtime_error{"Vfs: libsodium could not start, so no pack can be signed or checked"};
}


const unsigned char *Bytes(const PackKey &key)
{
	return reinterpret_cast<const unsigned char *>(key.data());
}


// Feeds the file's first size bytes to an Ed25519ph signature's state, a chunk at a time, so a pack
// of any size is signed or checked in bounded memory.
void Digest(int descriptor, std::uint64_t size, crypto_sign_state &state, std::string_view name)
{
	std::vector<unsigned char> chunk(
	    static_cast<std::size_t>(std::min<std::uint64_t>(size, kSigningChunk)));
	for (std::uint64_t at = 0; at < size;)
	{
		const auto want = static_cast<std::size_t>(std::min<std::uint64_t>(size - at, chunk.size()));
		const ssize_t count = ::pread(descriptor, chunk.data(), want, static_cast<off_t>(at));
		if (count < 0 && errno == EINTR)
			continue;
		if (count <= 0)
			throw std::runtime_error{std::format(
			    "Vfs: the pack {} could not be read for its signature: {}", name,
			    count < 0 ? std::generic_category().message(errno) : "it is short")};
		crypto_sign_update(&state, chunk.data(), static_cast<unsigned long long>(count));
		at += static_cast<std::uint64_t>(count);
	}
}


std::string SignerText(const std::optional<PackKey> &signer)
{
	return signer ? "signed by " + PackKeyText(*signer) : "not signed";
}

enum class Method : std::uint8_t
{
	Stored = 0,
	Zstd = 1,
};

struct Entry
{
	std::string path;
	Method method{Method::Stored};
	std::uint64_t offset{0};
	std::uint64_t stored{0};
	std::uint64_t size{0};
};


void Put(std::vector<std::byte> &out, std::uint64_t value, std::size_t width)
{
	for (std::size_t byte = 0; byte < width; ++byte)
		out.push_back(static_cast<std::byte>((value >> (8 * byte)) & 0xff));
}

class Cursor
{
  public:
	explicit Cursor(std::span<const std::byte> bytes) : m_bytes{bytes}
	{
	}


	std::size_t Left() const
	{
		return m_bytes.size() - m_at;
	}


	std::optional<std::uint64_t> Take(std::size_t width)
	{
		if (Left() < width)
			return std::nullopt;
		std::uint64_t value = 0;
		for (std::size_t byte = 0; byte < width; ++byte)
			value |= static_cast<std::uint64_t>(m_bytes[m_at + byte]) << (8 * byte);
		m_at += width;
		return value;
	}


	std::optional<std::string_view> Text(std::size_t length)
	{
		if (Left() < length)
			return std::nullopt;
		const std::string_view text{reinterpret_cast<const char *>(m_bytes.data() + m_at), length};
		m_at += length;
		return text;
	}

  private:
	std::span<const std::byte> m_bytes;
	std::size_t m_at{0};
};

// What tells one pack file from another on the disk: a pack written in place changes its time or
// size, and one renamed over it, as WritePack does, its inode. Its change time is left out: unlinking
// the file, as a pack renamed over it is, changes that, and such a pack is still the one read.
// shortcut: a pack written over in place at the same size with its modification time put back passes
// as the same pack, until such an edit must be caught: then check what each read returns against a
// hash the index records (docs/files-and-mods.md, "Packs").
struct Signature
{
	std::uint64_t device{0};
	std::uint64_t inode{0};
	std::uint64_t size{0};
	std::int64_t seconds{0};
	std::int64_t nanoseconds{0};


	bool operator==(const Signature &) const = default;
};


Signature SignatureOf(const struct stat &status)
{
	return {
	    static_cast<std::uint64_t>(status.st_dev), static_cast<std::uint64_t>(status.st_ino),
	    static_cast<std::uint64_t>(status.st_size), static_cast<std::int64_t>(status.st_mtim.tv_sec),
	    static_cast<std::int64_t>(status.st_mtim.tv_nsec)};
}


// The pack's file stays open for as long as this reads it, so a pack replaced on the disk is read
// as it was, rather than at the old offsets of the new one (ReopeningPackSource opens the new one
// beside it). Reads are pread, which keeps no position, so the main thread and the I/O worker read
// at once.
class PackSource final : public Detail::Source
{
  public:
	// The revision is how many times the pack's file has been opened again before this.
	explicit PackSource(const std::filesystem::path &pack, std::uint64_t revision = 0)
	    : m_name{pack.string()}, m_revision{revision}
	{
		// Not blocking, so a path that has become a FIFO or a device is refused at once rather than
		// waited on.
		m_descriptor = ::open(pack.c_str(), O_RDONLY | O_NONBLOCK | O_CLOEXEC);
		if (m_descriptor < 0)
			throw std::runtime_error{std::format(
			    "the pack {} could not be opened: {}", m_name, std::generic_category().message(errno))};
		try
		{
			struct stat status{};
			if (::fstat(m_descriptor, &status) != 0)
				Fail(std::format("it could not be read: {}", std::generic_category().message(errno)));
			if (!S_ISREG(status.st_mode))
				Fail("it is not a regular file");
			m_fileSize = static_cast<std::uint64_t>(status.st_size);
			m_signature = SignatureOf(status);
			std::error_code error;
			m_time = std::filesystem::last_write_time(pack, error);
			ReadIndex();
		}
		catch (...)
		{
			::close(m_descriptor);
			throw;
		}
	}


	~PackSource() override
	{
		::close(m_descriptor);
	}


	PackSource(const PackSource &) = delete;


	PackSource &operator=(const PackSource &) = delete;


	const Signature &Stamp() const
	{
		return m_signature;
	}


	std::optional<PackKey> Signer() const override
	{
		return m_signer;
	}


	std::optional<FileInfo> Find(std::string_view virtualPath) const override
	{
		const Entry *entry = Lookup(virtualPath);
		if (!entry)
			return std::nullopt;
		return FileInfo{0, m_time, entry->size, m_revision, entry->method == Method::Zstd};
	}


	std::optional<std::vector<std::byte>> Read(std::string_view virtualPath) const override
	{
		const Entry *entry = Lookup(virtualPath);
		if (!entry)
			return std::nullopt;
		std::vector<std::byte> stored = ReadAt(entry->offset, entry->stored, entry->path);
		if (entry->method == Method::Stored)
			return stored;

		const unsigned long long declared = ZSTD_getFrameContentSize(stored.data(), stored.size());
		if (declared != entry->size)
			throw std::runtime_error{std::format(
			    "Vfs: {} in the pack {} is damaged: its frame does not hold the size the index gives",
			    entry->path, m_name)};
		std::vector<std::byte> bytes(entry->size);
		const std::size_t written =
		    ZSTD_decompress(bytes.data(), bytes.size(), stored.data(), stored.size());
		if (ZSTD_isError(written) || written != bytes.size())
			throw std::runtime_error{std::format(
			    "Vfs: {} in the pack {} is damaged: {}", entry->path, m_name,
			    ZSTD_isError(written) ? ZSTD_getErrorName(written) : "it is short")};
		return bytes;
	}


	std::optional<std::vector<std::byte>> ReadRange(
	    std::string_view virtualPath, std::uint64_t offset, std::uint64_t size) const override
	{
		const Entry *entry = Lookup(virtualPath);
		if (!entry)
			return std::nullopt;
		Detail::CheckRange(
		    std::format("{} in the pack {}", entry->path, m_name), offset, size, entry->size);
		if (entry->method == Method::Stored)
			return ReadAt(entry->offset + offset, size, entry->path);
		if (offset == 0 && size == entry->size)
			return Read(virtualPath);

		// shortcut: a compressed file is decompressed whole to cut its range; zstd's streaming decoder
		// would stop at the range's end, when something reads compressed files in ranges.
		std::vector<std::byte> bytes = *Read(virtualPath);
		const auto first = bytes.begin() + static_cast<std::ptrdiff_t>(offset);
		return std::vector<std::byte>{first, first + static_cast<std::ptrdiff_t>(size)};
	}


	// Nothing once the pack is written over in place; ReadRange throws if that happens as the range
	// is read.
	std::optional<std::vector<std::byte>> ReadRangeOf(
	    const FileInfo &info, std::string_view virtualPath, std::uint64_t offset,
	    std::uint64_t size) const override
	{
		if (Find(virtualPath) != info || !Intact())
			return std::nullopt;
		return ReadRange(virtualPath, offset, size);
	}


	void List(std::string_view virtualDirectory, std::vector<std::string> &paths) const override
	{
		if (virtualDirectory.empty())
		{
			for (const Entry &entry : m_entries)
				paths.push_back(entry.path);
			return;
		}
		const std::string prefix = std::string{virtualDirectory} + '/';
		auto entry = std::ranges::lower_bound(m_entries, prefix, {}, &Entry::path);
		for (; entry != m_entries.end() && entry->path.starts_with(prefix); ++entry)
			paths.push_back(entry->path);
	}

  private:
	[[noreturn]] void Fail(std::string_view problem) const
	{
		throw std::runtime_error{std::format("{} is not a pack this build reads: {}", m_name, problem)};
	}


	const Entry *Lookup(std::string_view virtualPath) const
	{
		const auto entry = std::ranges::lower_bound(m_entries, virtualPath, {}, &Entry::path);
		return entry != m_entries.end() && entry->path == virtualPath ? &*entry : nullptr;
	}


	// Whether the open file is still the one opened, its index read from it.
	bool Intact() const
	{
		struct stat status{};
		return ::fstat(m_descriptor, &status) == 0 && SignatureOf(status) == m_signature;
	}


	// Every read of the pack's bytes, checked after they are read, so a pack written over in place
	// before or as they were read is not read at the old index's offsets.
	std::vector<std::byte> ReadAt(std::uint64_t offset, std::uint64_t size, std::string_view what) const
	{
		std::vector<std::byte> bytes =
		    Detail::ReadAt(m_descriptor, offset, size, std::format("{} in the pack {}", what, m_name));
		if (!Intact())
			throw std::runtime_error{std::format(
			    "Vfs: {} in the pack {} cannot be read: the pack was written over in place after "
			    "it was opened",
			    what, m_name)};
		return bytes;
	}


	void ReadIndex()
	{
		if (m_fileSize < kHeaderSize)
			Fail("it is shorter than a header");
		const std::vector<std::byte> header = ReadAt(0, kHeaderSize, "the header");
		if (std::memcmp(header.data(), kMagic.data(), kMagic.size()) != 0)
			Fail("it does not begin as a pack does");
		Cursor fields{std::span{header}.subspan(kMagic.size())};
		const std::uint64_t layout = *fields.Take(4);
		const std::uint64_t count = *fields.Take(4);
		const std::uint64_t indexOffset = *fields.Take(8);
		const std::uint64_t indexSize = *fields.Take(8);
		if (layout != kPackLayout)
			Fail(std::format("its layout is {}, and this build reads {}", layout, kPackLayout));
		if (indexOffset < kHeaderSize || indexOffset > m_fileSize ||
		    indexSize > m_fileSize - indexOffset)
			Fail("its index is not where its header says");
		const std::uint64_t after = m_fileSize - indexOffset - indexSize;
		if (after != 0 && after != kTrailerSize)
			Fail("its index is not at its end, nor followed by a signature alone");
		if (count > indexSize / kRecordSize)
			Fail("its index is too short for the files its header counts");

		const std::vector<std::byte> index = ReadAt(indexOffset, indexSize, "the index");
		Cursor records{index};
		m_entries.reserve(count);
		for (std::uint64_t record = 0; record < count; ++record)
		{
			const std::optional<std::uint64_t> length = records.Take(4);
			const std::optional<std::string_view> path =
			    length ? records.Text(*length) : std::optional<std::string_view>{};
			if (!path)
				Fail(std::format("its index ends inside file {}", record));
			if (!FileSystem::IsValidPath(*path))
				Fail(
				    std::format(
				        "file {} has the path '{}', which is not a virtual path", record, *path));
			if (!m_entries.empty() && !(m_entries.back().path < *path))
				Fail(std::format("its index is not sorted by path, each once, at '{}'", *path));
			const std::optional<std::uint64_t> method = records.Take(1);
			const std::optional<std::uint64_t> offset = records.Take(8);
			const std::optional<std::uint64_t> stored = records.Take(8);
			const std::optional<std::uint64_t> size = records.Take(8);
			if (!size)
				Fail(std::format("its index ends inside the record of '{}'", *path));
			if (*method > static_cast<std::uint64_t>(Method::Zstd))
				Fail(
				    std::format(
				        "'{}' is stored by method {}, which this build does not know", *path, *method));
			if (*offset < kHeaderSize || *offset > indexOffset || *stored > indexOffset - *offset)
				Fail(std::format("the bytes of '{}' are not between its header and its index", *path));
			if (static_cast<Method>(*method) == Method::Stored && *stored != *size)
				Fail(std::format("'{}' is stored as it is, at a size other than its own", *path));
			if (*size / kZstdMostPerByte > *stored)
				Fail(
				    std::format(
				        "'{}' claims {} bytes, more than its {} stored bytes can hold", *path, *size,
				        *stored));
			if (*size > std::numeric_limits<std::size_t>::max())
				Fail(std::format("'{}' is larger than this build can hold", *path));
			m_entries.push_back(
			    {std::string{*path}, static_cast<Method>(*method), *offset, *stored, *size});
		}
		if (records.Left() != 0)
			Fail("its index runs on past the files its header counts");
		if (after == kTrailerSize)
			CheckSignature(indexOffset + indexSize);
	}


	// Every byte before the signature, read again whole: what was signed is what is read from here on,
	// unless the file is written over in place, which Refresh opens and checks again.
	void CheckSignature(std::uint64_t signedSize)
	{
		const std::vector<std::byte> trailer = ReadAt(signedSize, kTrailerSize, "the signature");
		PackKey key{};
		std::copy_n(trailer.begin(), kPackKeyBytes, key.begin());
		StartSodium();
		crypto_sign_state state{};
		crypto_sign_init(&state);
		Digest(m_descriptor, signedSize, state, m_name);
		if (crypto_sign_final_verify(
		        &state, reinterpret_cast<const unsigned char *>(trailer.data() + kPackKeyBytes),
		        Bytes(key)) != 0)
			throw std::runtime_error{std::format(
			    "the pack {} does not match its signature: it was changed after it was signed, or its "
			    "signature is damaged",
			    m_name)};
		m_signer = key;
	}

	std::string m_name;
	int m_descriptor{-1};
	std::uint64_t m_fileSize{0};
	std::filesystem::file_time_type m_time{};
	std::uint64_t m_revision{0};
	Signature m_signature;
	std::optional<PackKey> m_signer;

	// Sorted by path.
	std::vector<Entry> m_entries;
};


// A pack that follows its file: Refresh opens the file again when it is no longer the one this
// holds, so a rebuilt mod is seen without a restart (the resource manager's hot reload asks for it
// before it compares each loaded file). The pack replaced stays open for any read that began on
// it, which holds its own reference.
class ReopeningPackSource final : public Detail::Source
{
  public:
	explicit ReopeningPackSource(std::filesystem::path pack)
	    : m_path{std::move(pack)}, m_current{std::make_shared<const PackSource>(m_path)},
	      m_signer{m_current->Signer()}
	{
	}


	// The signer it was mounted with, which a pack opened again must have too.
	std::optional<PackKey> Signer() const override
	{
		return m_signer;
	}


	std::optional<FileInfo> Find(std::string_view virtualPath) const override
	{
		return Current()->Find(virtualPath);
	}


	std::optional<std::vector<std::byte>> Read(std::string_view virtualPath) const override
	{
		return Current()->Read(virtualPath);
	}


	std::optional<std::vector<std::byte>> ReadRange(
	    std::string_view virtualPath, std::uint64_t offset, std::uint64_t size) const override
	{
		return Current()->ReadRange(virtualPath, offset, size);
	}


	// One pack compared and read: a Refresh between the two cannot swap it.
	std::optional<std::vector<std::byte>> ReadRangeOf(
	    const FileInfo &info, std::string_view virtualPath, std::uint64_t offset,
	    std::uint64_t size) const override
	{
		return Current()->ReadRangeOf(info, virtualPath, offset, size);
	}


	void List(std::string_view virtualDirectory, std::vector<std::string> &paths) const override
	{
		Current()->List(virtualDirectory, paths);
	}


	void Refresh() const override
	{
		struct stat status{};
		if (::stat(m_path.c_str(), &status) != 0)
			return;
		const Signature onDisk = SignatureOf(status);
		const std::scoped_lock lock{m_mutex};
		if (onDisk == m_current->Stamp() || onDisk == m_refused)
			return;
		try
		{
			auto next = std::make_shared<const PackSource>(m_path, ++m_revision);
			if (next->Signer() != m_signer)
				throw std::runtime_error{std::format(
				    "it is {}, and was {} as it was mounted", SignerText(next->Signer()),
				    SignerText(m_signer))};
			m_current = std::move(next);
			Core::Log(
			    Core::Severity::Info, kVfs, "the pack {} changed and was opened again",
			    m_path.string());
		}
		catch (const std::runtime_error &problem)
		{
			// Tried again only once the file changes again, so a broken pack is reported once rather
			// than every check. A pack replaced by a new file (as WritePack writes one, renamed over
			// it) is read as it was until then, from the old file this still holds open; one written
			// over in place has no old file left to read, so its reads fail until it is whole.
			m_refused = onDisk;
			const Signature &held = m_current->Stamp();
			const bool inPlace = onDisk.device == held.device && onDisk.inode == held.inode;
			Core::Log(
			    Core::Severity::Warning, kVfs, "the pack {} changed but cannot be opened, so {}: {}",
			    m_path.string(),
			    inPlace
			        ? "it was written over in place, and its files fail to read until it is whole again"
			        : "the one before it is kept",
			    problem.what());
		}
	}

  private:
	std::shared_ptr<const PackSource> Current() const
	{
		const std::scoped_lock lock{m_mutex};
		return m_current;
	}

	std::filesystem::path m_path;
	mutable std::mutex m_mutex;
	mutable std::shared_ptr<const PackSource> m_current;
	mutable Signature m_refused;
	mutable std::uint64_t m_revision{0};
	const std::optional<PackKey> m_signer;
};


struct ContextDeleter
{
	void operator()(ZSTD_CCtx *context) const
	{
		ZSTD_freeCCtx(context);
	}
};


// The size and checksum go in the frame: PackSource::Read checks both.
std::vector<std::byte> Compress(ZSTD_CCtx &context, std::span<const std::byte> bytes, int level)
{
	ZSTD_CCtx_reset(&context, ZSTD_reset_session_and_parameters);
	ZSTD_CCtx_setParameter(&context, ZSTD_c_compressionLevel, level);
	ZSTD_CCtx_setParameter(&context, ZSTD_c_checksumFlag, 1);
	ZSTD_CCtx_setParameter(&context, ZSTD_c_contentSizeFlag, 1);
	std::vector<std::byte> frame(ZSTD_compressBound(bytes.size()));
	const std::size_t size =
	    ZSTD_compress2(&context, frame.data(), frame.size(), bytes.data(), bytes.size());
	if (ZSTD_isError(size))
		throw std::runtime_error{std::format("Vfs: zstd failed: {}", ZSTD_getErrorName(size))};
	frame.resize(size);
	return frame;
}


// Signs the pack written so far, its first size bytes, and appends its signer's key and the
// signature.
void AppendSignature(
    const std::filesystem::path &pack, std::uint64_t size, const PackSigningKey &signer)
{
	StartSodium();
	crypto_sign_state state{};
	crypto_sign_init(&state);
	{
		const int descriptor = ::open(pack.c_str(), O_RDONLY | O_NONBLOCK | O_CLOEXEC);
		if (descriptor < 0)
			throw std::runtime_error{std::format(
			    "Vfs: {} could not be read to sign it: {}", pack.string(),
			    std::generic_category().message(errno))};
		struct Closer
		{
			int descriptor;


			~Closer()
			{
				::close(descriptor);
			}
		} closer{descriptor};
		struct stat status{};
		if (::fstat(descriptor, &status) != 0 || !S_ISREG(status.st_mode))
			throw std::runtime_error{std::format(
			    "Vfs: {} could not be read to sign it: it is not a regular file", pack.string())};
		Digest(descriptor, size, state, pack.string());
	}

	std::array<unsigned char, crypto_sign_SECRETKEYBYTES> secret{};
	std::array<unsigned char, crypto_sign_PUBLICKEYBYTES> publicKey{};
	crypto_sign_seed_keypair(publicKey.data(), secret.data(), Bytes(signer.seed));
	std::array<unsigned char, kSignatureBytes> signature{};
	crypto_sign_final_create(&state, signature.data(), nullptr, secret.data());
	sodium_memzero(secret.data(), secret.size());

	std::ofstream out{pack, std::ios::binary | std::ios::app};
	out.write(reinterpret_cast<const char *>(publicKey.data()), publicKey.size());
	out.write(reinterpret_cast<const char *>(signature.data()), signature.size());
	out.close();
	if (!out)
		throw std::runtime_error{std::format("Vfs: {} could not be signed", pack.string())};
}
} // namespace


PackSigningKey PackSigningKeyFrom(const PackKey &seed)
{
	StartSodium();
	PackSigningKey key{seed, {}};
	std::array<unsigned char, crypto_sign_SECRETKEYBYTES> secret{};
	crypto_sign_seed_keypair(
	    reinterpret_cast<unsigned char *>(key.publicKey.data()), secret.data(), Bytes(seed));
	sodium_memzero(secret.data(), secret.size());
	return key;
}


PackSigningKey MakePackSigningKey()
{
	StartSodium();
	PackKey seed{};
	randombytes_buf(seed.data(), seed.size());
	return PackSigningKeyFrom(seed);
}


std::string PackKeyText(const PackKey &key)
{
	std::string text(2 * kPackKeyBytes + 1, '\0');
	sodium_bin2hex(text.data(), text.size(), Bytes(key), key.size());
	text.pop_back();
	return text;
}


std::optional<PackKey> ParsePackKey(std::string_view text)
{
	PackKey key{};
	std::size_t length = 0;
	if (text.size() != 2 * kPackKeyBytes ||
	    sodium_hex2bin(
	        reinterpret_cast<unsigned char *>(key.data()), key.size(), text.data(), text.size(),
	        nullptr, &length, nullptr) != 0 ||
	    length != kPackKeyBytes)
		return std::nullopt;
	return key;
}


std::shared_ptr<const Detail::Source> Detail::MakePackSource(const std::filesystem::path &pack)
{
	return std::make_shared<ReopeningPackSource>(pack);
}


std::vector<std::byte> Detail::ReadWhole(const std::filesystem::path &path)
{
	std::ifstream file{path, std::ios::binary | std::ios::ate};
	const std::streamoff size = file ? static_cast<std::streamoff>(file.tellg()) : -1;
	if (size < 0)
		throw std::runtime_error{std::format("Vfs: {} could not be opened", path.string())};
	std::vector<std::byte> bytes(static_cast<std::size_t>(size));
	file.seekg(0);
	file.read(reinterpret_cast<char *>(bytes.data()), size);
	if (file.gcount() != size)
		throw std::runtime_error{std::format("Vfs: {} could not be read", path.string())};
	return bytes;
}


PackSummary WritePack(
    const std::filesystem::path &directory, const std::filesystem::path &pack, PackOptions options)
{
	if (options.level < 1 || options.level > ZSTD_maxCLevel())
		throw std::invalid_argument{std::format(
		    "Vfs: the pack's level is {}, and zstd's run from 1 to {}", options.level,
		    ZSTD_maxCLevel())};
	std::error_code error;
	if (!std::filesystem::is_directory(directory, error))
		throw std::runtime_error{std::format("Vfs: {} is not a directory to pack", directory.string())};

	PackSummary summary;
	std::vector<std::pair<std::string, std::filesystem::path>> files;
	std::vector<std::filesystem::path> roots;
	for (const std::string &path : options.paths)
	{
		if (!FileSystem::IsValidPath(path))
			throw std::invalid_argument{std::format("Vfs: '{}' is not a virtual path to pack", path)};
		const std::filesystem::path named = directory / path;
		if (std::filesystem::is_regular_file(named, error))
			files.emplace_back(path, named);
		else if (std::filesystem::is_directory(named, error))
			roots.push_back(named);
		else
			throw std::runtime_error{
			    std::format("Vfs: {} is neither a directory nor a file to pack", named.string())};
	}
	if (options.paths.empty())
		roots.push_back(directory);

	for (const std::filesystem::path &root : roots)
	{
		for (auto entry =
		         std::filesystem::recursive_directory_iterator{
		             root, std::filesystem::directory_options::follow_directory_symlink, error};
		     !error && entry != std::filesystem::recursive_directory_iterator{}; entry.increment(error))
		{
			std::error_code entryError;
			if (!entry->is_regular_file(entryError))
				continue;
			std::string path = entry->path().lexically_relative(directory).generic_string();
			if (FileSystem::IsValidPath(path))
				files.emplace_back(std::move(path), entry->path());
			else
				summary.skipped.push_back(std::move(path));
		}
		if (error)
			throw std::runtime_error{
			    std::format("Vfs: {} could not be listed: {}", root.string(), error.message())};
	}

	// Directories named twice, or one inside another, pack their files once.
	std::ranges::sort(files);
	const auto repeated =
	    std::ranges::unique(files, {}, &std::pair<std::string, std::filesystem::path>::first);
	files.erase(repeated.begin(), repeated.end());
	std::ranges::sort(summary.skipped);
	if (files.size() > std::numeric_limits<std::uint32_t>::max())
		throw std::runtime_error{
		    std::format("Vfs: {} holds more files than a pack can", directory.string())};

	const std::filesystem::path partial = pack.string() + ".partial";
	if (pack.has_parent_path())
		std::filesystem::create_directories(pack.parent_path(), error);

	// Removed on every way out but the rename, a source that cannot be read or a zstd failure
	// among them. Declared before the stream, so the stream is closed first.
	struct Discard
	{
		const std::filesystem::path &path;
		bool kept{false};


		~Discard()
		{
			std::error_code ignored;
			if (!kept)
				std::filesystem::remove(path, ignored);
		}
	} discard{partial};
	std::ofstream out{partial, std::ios::binary | std::ios::trunc};
	if (!out)
		throw std::runtime_error{std::format("Vfs: {} could not be written", partial.string())};

	// The header is written again once the index's place is known.
	const std::vector<std::byte> blank(kHeaderSize);
	out.write(reinterpret_cast<const char *>(blank.data()), static_cast<std::streamsize>(blank.size()));

	const std::unique_ptr<ZSTD_CCtx, ContextDeleter> context{ZSTD_createCCtx()};
	if (!context)
		throw std::runtime_error{"Vfs: zstd could not make a context"};
	std::vector<std::byte> index;
	std::uint64_t offset = kHeaderSize;
	for (const auto &[path, source] : files)
	{
		std::vector<std::byte> bytes = Detail::ReadWhole(source);
		const std::uint64_t size = bytes.size();
		Method method = Method::Stored;
		std::vector<std::byte> stored;
		const bool storedAlways = std::ranges::any_of(
		    options.storedSuffixes, [&](const std::string &suffix) { return path.ends_with(suffix); });
		if (std::vector<std::byte> trial =
		        storedAlways ? std::vector<std::byte>{} : Compress(*context, bytes, 1);
		    !storedAlways && !bytes.empty() && trial.size() + bytes.size() / 32 <= bytes.size())
		{
			method = Method::Zstd;
			stored = options.level == 1 ? std::move(trial) : Compress(*context, bytes, options.level);
			++summary.compressed;
		}
		else
			stored = std::move(bytes);

		Put(index, path.size(), 4);
		for (const char character : path)
			index.push_back(static_cast<std::byte>(character));
		Put(index, static_cast<std::uint64_t>(method), 1);
		Put(index, offset, 8);
		Put(index, stored.size(), 8);
		Put(index, size, 8);
		out.write(
		    reinterpret_cast<const char *>(stored.data()), static_cast<std::streamsize>(stored.size()));
		offset += stored.size();
		summary.bytes += size;
		++summary.files;
	}
	out.write(reinterpret_cast<const char *>(index.data()), static_cast<std::streamsize>(index.size()));

	std::vector<std::byte> header{
	    reinterpret_cast<const std::byte *>(kMagic.data()),
	    reinterpret_cast<const std::byte *>(kMagic.data()) + kMagic.size()};
	Put(header, kPackLayout, 4);
	Put(header, files.size(), 4);
	Put(header, offset, 8);
	Put(header, index.size(), 8);
	out.seekp(0);
	out.write(
	    reinterpret_cast<const char *>(header.data()), static_cast<std::streamsize>(header.size()));
	out.close();
	summary.packedBytes = offset + index.size();
	if (!out)
		throw std::runtime_error{std::format("Vfs: {} could not be written", partial.string())};
	if (options.signer)
	{
		AppendSignature(partial, summary.packedBytes, *options.signer);
		summary.packedBytes += kTrailerSize;
	}
	std::filesystem::rename(partial, pack, error);
	if (error)
		throw std::runtime_error{
		    std::format("Vfs: {} could not be put in place: {}", pack.string(), error.message())};
	discard.kept = true;
	return summary;
}
} // namespace Jettison::Vfs
