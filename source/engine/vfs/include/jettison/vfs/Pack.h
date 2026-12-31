#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace Jettison::Vfs
{
// A pack file: a directory's files in one file, which FileSystem mounts as it does the directory,
// for shipping. Each file is kept on its own, stored as it is or compressed as one zstd frame with
// its checksum, so one is read without reading the rest, and a damaged one is caught as it is
// read. A file is compressed only where that pays: the retired space sample's assets were 87 MB, 75 MB
// of them textures already zstd-supercompressed in their KTX 2 files, and zstd at level 1 saves under
// 0.1 % on those and on the models, about half on the text (measured 2026-11-13).
//
// The layout, little-endian:
//   header   "JETPACK" and a zero byte; u32 layout (1); u32 file count; u64 index offset; u64 index
//            size
//   data     every file's bytes, as stored, in the index's order
//   index    for each file: u32 path length, the path (a valid virtual path), u8 method (0 stored,
//            1 zstd), u64 offset of its bytes, u64 their size as stored, u64 its size
//   signature, in a signed pack alone: the signer's Ed25519 public key (32 bytes), then the Ed25519ph
//            signature (64 bytes) of every byte before it
// The index is sorted by path, each once, and every file's bytes lie between the header and the
// index; a pack that breaks any of this, or whose signature does not match its bytes, is refused as
// it is mounted (docs/files-and-mods.md, "Signed packs").
inline constexpr std::uint32_t kPackLayout = 1;

// A pack's file name ends with it, which is how the shell tells a mod's pack from its directory.
inline constexpr std::string_view kPackExtension = ".pack";

inline constexpr std::size_t kPackKeyBytes = 32;

// An Ed25519 public key, which a signed pack names as its signer, or the seed its secret is made from.
using PackKey = std::array<std::byte, kPackKeyBytes>;

// What signs a pack: an Ed25519 key pair made from its seed, which is all its author keeps secret.
struct PackSigningKey
{
	PackKey seed{};
	PackKey publicKey{};
};

// A new key pair from a random seed.
PackSigningKey MakePackSigningKey();

// The key pair the seed makes, the same every time.
PackSigningKey PackSigningKeyFrom(const PackKey &seed);

// A key as 64 lower-case hexadecimal digits, as a player's mod list and a key file hold it.
std::string PackKeyText(const PackKey &key);

// The key the text holds, in PackKeyText's form, or nothing for text that is not one.
std::optional<PackKey> ParsePackKey(std::string_view text);

struct PackOptions
{
	// zstd's level for a file that compresses (1 to 22). A file is tried at level 1 first, and
	// stored as it is unless that saves a thirty-second of it, so the level is spent on the files
	// it helps: over the retired space sample's assets, measured 2026-11-13, level 19 packed them in
	// under a second, against 22 CPU-seconds for the whole tree at 19.
	int level{19};

	// The directories and files under the root to pack, as virtual paths, or every file under it
	// when empty: a build's staged assets share their directory with the build system's own files.
	std::vector<std::string> paths;

	// The files stored as they are whatever compression would save, by the ends of their names: those
	// read in ranges, which a compressed one is read whole for (FileSystem::ReadRangeInMount), as a
	// model's meshlet page file is a page at a time (docs/rendering.md, "Streaming meshlets") and a
	// sound file a read-ahead at a time (docs/audio.md, "Files and formats"), and a texture a level at
	// a time (docs/rendering.md, "Streaming textures"), and a film a window at a time (docs/video.md),
	// which refuses one compressed. FLAC, MP3, Ogg and films barely shrink anyway, and a cooked texture
	// is zstd inside already.
	std::vector<std::string> storedSuffixes{".meshlets", ".wav",  ".flac", ".mp3",
	                                        ".ogg",      ".ktx2", ".webm"};

	// Signs the pack as a whole with the key when set, so a mount names who signed it and refuses it
	// changed since (FileSystem::SignerOf). Its key file is neither packed nor written over.
	std::optional<PackSigningKey> signer{};
};

struct PackSummary
{
	std::size_t files{0};
	std::size_t compressed{0};
	std::uintmax_t bytes{0};
	std::uintmax_t packedBytes{0};

	// Files under the directory whose names no virtual path could have, so nothing could read
	// them, and left out.
	std::vector<std::string> skipped;
};

// Packs every regular file under the directory, or the files and every file under the directories
// the options name, recursively, its path under the directory its virtual path, so the pack mounted
// reads as the directory does. The same files give the same bytes. The pack is written beside the
// output, its directory made if it is missing, and renamed over it once complete, so a reader never
// finds half of one. Throws std::invalid_argument for a level out of range or a path to pack that is
// not a virtual path, and std::runtime_error for a path that is neither a directory nor a file, a
// directory that cannot be read, a pack that cannot be written, or a file to pack or the pack's own
// path that is the signer's key file.
PackSummary WritePack(
    const std::filesystem::path &directory, const std::filesystem::path &pack,
    PackOptions options = {});
} // namespace Jettison::Vfs
