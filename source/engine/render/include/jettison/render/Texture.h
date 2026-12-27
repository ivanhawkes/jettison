#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

namespace Jettison::Render
{
// The texel formats a decoded texture comes in: what the GPU side uploads without converting.
enum class TextureFormat : std::uint8_t
{
	Rgba8Unorm,
	Rgba8Srgb,
	Bc7Unorm,
	Bc7Srgb,

	// Data an 8-bit channel is too coarse for, such as where a road lies: read as it is, with no levels
	// made for it.
	Rgba16Float,
};

// What a Basis Universal texture is transcoded to. Chosen once, from what the device samples:
// BC7 where it has block compression, which every desktop GPU does, and plain RGBA8 elsewhere.
enum class TranscodeTarget : std::uint8_t
{
	Bc7,
	Rgba8,
};

struct TextureLevel
{
	std::uint32_t width{0};
	std::uint32_t height{0};

	// Where the level's texels are in TextureData::bytes.
	std::size_t offset{0};
	std::size_t size{0};
};

// A 2D texture on the CPU, decoded and with its mip chain, ready to be copied to the device level
// by level. Made on the I/O worker: nothing here touches a device.
struct TextureData
{
	TextureFormat format{TextureFormat::Rgba8Srgb};
	std::uint32_t width{0};
	std::uint32_t height{0};

	// The largest first, down to 1x1 for a chain this module built.
	std::vector<TextureLevel> levels;
	std::vector<std::byte> bytes;
};

bool IsSrgb(TextureFormat format);

bool IsBlockCompressed(TextureFormat format);

// The bytes a level of width by height texels takes in the format, as a decode lays it out.
std::uint64_t TextureLevelBytes(TextureFormat format, std::uint32_t width, std::uint32_t height);

// A KTX 2 file: Basis Universal (ETC1S or UASTC, either supercompression) is transcoded to the
// target; an uncompressed RGBA8 or RGBA16F or a BC7 file is taken as it is. The colour space is the
// file's, from its data format descriptor. A file of one RGBA8 level gets its mip chain built here; a
// block-compressed one keeps the levels it has, since this module does not encode BC7. Cube maps,
// arrays and 3D textures are refused until something draws one. Throws std::runtime_error naming
// the file.
TextureData DecodeKtx2(std::span<const std::byte> bytes, TranscodeTarget target, std::string_view name);

// A PNG, JPEG or other file stb_image reads, for development textures: decoded to RGBA8 with a
// mip chain. sRGB unless the caller says it holds linear data (a normal or a mask).
TextureData DecodeImage(std::span<const std::byte> bytes, bool srgb, std::string_view name);

// An image file's width and height as its header gives them, checked as DecodeImage checks them,
// without decoding a texel: what a texture drawn at its own size is laid out by before it is decoded.
// Throws std::runtime_error naming the file.
std::pair<std::uint32_t, std::uint32_t> ImageSize(
    std::span<const std::byte> bytes, std::string_view name);

// DecodeImage's top level alone, for a texture drawn at its own size (the UI's images), which would
// throw the rest of the chain away.
TextureData DecodeImageTopLevel(std::span<const std::byte> bytes, bool srgb, std::string_view name);

// By the virtual path's extension: ".ktx2" is DecodeKtx2, anything else DecodeImage, sRGB unless its
// map word is data (Geometry::MapWord: "panels-normal.png" is linear); a name with no map word is sRGB.
TextureData DecodeTexture(
    std::span<const std::byte> bytes, std::string_view virtualPath, TranscodeTarget target);

// The mip chain of an RGBA8 texture with one level, made with a 2x2 box filter. An sRGB texture is
// averaged in linear light, and alpha always is. An odd dimension folds its last row or column
// into the texel beside it, so every texel of a level is weighed once. Throws std::logic_error for
// a block-compressed texture or one that already has a chain.
void BuildMipChain(TextureData &texture);

// A KTX 2 file's levels as its index places them, and what a decode of some of them needs from the
// rest of the file, for a texture whose finer levels are read by range as draws want them
// (docs/rendering.md, "Streaming textures"). Read by ReadKtx2Levels from the start of the file.
struct Ktx2Levels
{
	struct Level
	{
		std::uint64_t offset{0};
		std::uint64_t length{0};
		std::uint64_t uncompressed{0};
	};

	std::uint32_t width{0};
	std::uint32_t height{0};

	// The file's header, its data format descriptor and its key/value data, from its start.
	std::vector<std::byte> head;

	// Level 0, the largest, first.
	std::vector<Level> levels;

	// The finest level a texture of it is loaded with: the first no more than kStreamedLevelTexels a
	// side.
	std::uint32_t loadedFirst{0};
};

// A KTX 2 file's header, which a file is read from the start of (KTX 2.0, section 3.1).
inline constexpr std::size_t kKtx2HeaderBytes = 80;

// The bytes from the start of a KTX 2 file ReadKtx2Levels needs, from its first 80, its header:
// through its level index, data format descriptor, key/value data and supercompression global data.
// Throws std::runtime_error naming the file for a header whose regions do not lie within fileSize.
std::uint64_t Ktx2HeadBytes(
    std::span<const std::byte> header, std::uint64_t fileSize, std::string_view name);

// A KTX 2 file's levels from its first Ktx2HeadBytes bytes, each checked to lie within fileSize.
// Nullopt for a file whose finer levels are not read apart from its coarser ones: one of BasisLZ,
// whose levels share its global data, one whose levels are not laid out smallest first, one no larger
// than kStreamedLevelTexels a side, or one whose first level that small is not its largest halved
// exactly, which a device would sample at other weights. Throws std::runtime_error naming the file as
// DecodeKtx2 does.
std::optional<Ktx2Levels> ReadKtx2Levels(
    std::span<const std::byte> head, std::uint64_t fileSize, std::string_view name);

// The largest a texture's coarsest levels, which it is loaded with, are a side: its finer ones are
// read once a draw is near enough to show them. A level of a few KiB, and a material's worth of them
// a fraction of a megabyte, so a scene's textures load at once.
inline constexpr std::uint32_t kStreamedLevelTexels = 128;

// The bytes of the file levels first and coarser take, as an offset and a size: one range, as the
// file holds the smallest first.
std::pair<std::uint64_t, std::uint64_t> Ktx2LevelRange(const Ktx2Levels &levels, std::uint32_t first);

// Levels first and coarser of a KTX 2 file, from the bytes of their range (Ktx2LevelRange), decoded as
// DecodeKtx2 decodes the whole file: the same bytes level for level, level first the texture's
// largest. Throws std::runtime_error naming the file for bytes that are not the range's or do not
// decode.
TextureData DecodeKtx2Levels(
    const Ktx2Levels &levels, std::uint32_t first, std::span<const std::byte> range,
    TranscodeTarget target, std::string_view name);

// The levels past the finest a surface samples that a streamed texture keeps besides, for what a
// device's level-of-detail arithmetic and anisotropic filtering take finer than the bound on the
// texture's texels a pixel says: a level, twice the texels.
inline constexpr std::uint32_t kStreamedLevelMargin = 1;

// What the material textures hold on the device unless the renderer is given another budget
// (RendererOptions::textureBudget), a best guess until a game's scenes measure it (docs/rendering.md,
// "The texture budget"): an eighth of the 16 GiB of the smallest card measured, about twenty heads
// of MetaHuman maps at 2048 a side, every level.
inline constexpr std::uint64_t kDefaultTextureBudget = std::uint64_t{2} << 30;

// The anisotropy the material textures are filtered at, at most (MaterialCache's sampler): a device
// samples a level as fine as the surface's texels a pixel along its shorter axis, or along its longer
// one divided by this, whichever is coarser.
inline constexpr float kMaterialAnisotropy = 16.0f;

// The finest level of a texture width by height texels, with levels of them, that a surface samples
// where a unit of its texture coordinates covers at most pixelsPerCoordinate pixels, less
// kStreamedLevelMargin: 0 for one that covers more than the texture has texels, or for none known. A
// unit of the coordinates spans the width along one axis and the height along the other, and either
// may be the one a pixel's footprint is shortest along, so it is taken over the shorter side, which
// the device samples no finer than.
std::uint32_t WantedTextureLevel(
    double pixelsPerCoordinate, std::uint32_t width, std::uint32_t height, std::uint32_t levels);

// A 1x1 texture of one colour: the stand-in for a texture slot a material leaves empty.
TextureData SolidTexture(
    std::uint8_t red, std::uint8_t green, std::uint8_t blue, std::uint8_t alpha, bool srgb);
} // namespace Jettison::Render
