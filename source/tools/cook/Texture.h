#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>
#include <vector>

#include <glm/vec4.hpp>

#include <jettison/geometry/Opacity.h>

#include "Settings.h"

namespace Jettison::Cook
{
// Colour (a base colour or an emissive map) is sRGB, and is mipmapped in linear light; every other map
// is data, whose bytes are taken as they are.
enum class ColourSpace
{
	Srgb,
	Linear
};

// An image file stb_image reads (PNG, JPEG, TGA) as KTX 2, Basis Universal UASTC with the settings'
// quality, rate-distortion optimisation, zstd level and mipmaps. One channel stays one (R8), grey with
// alpha becomes RGBA, three and four stay as they are; a 16-bit data image is mipmapped at 16 bits and
// rounded to 8 a level. A KTX 2 file is returned as it is (a model's
// is held to KHR_texture_basisu by CheckModelImage). Encoded on
// one thread, so the same image and settings give the same bytes. A data image's colour primaries are
// unspecified, as KHR_texture_basisu requires of one in a model. Throws std::runtime_error naming the
// image for bytes it cannot decode or encode.
std::vector<std::byte> EncodeTexture(
    std::span<const std::byte> image, std::string_view name, ColourSpace colourSpace,
    const TextureSettings &settings);

// Throws std::runtime_error naming the image unless the KTX 2 file is what KHR_texture_basisu requires
// of an image in a model: Basis Universal (UASTC with no supercompression or zstd, or ETC1S in
// BasisLZ), with sides that are multiples of 4, and a data image's colour primaries unspecified.
void CheckModelImage(std::span<const std::byte> ktx2, std::string_view name, ColourSpace colourSpace);

// A level of an image, its samples 8 bits, row after row.
struct TextureLevel
{
	std::uint32_t width{0};
	std::uint32_t height{0};
	std::vector<std::uint8_t> pixels;
};

// Levels already made of four channels, each half the one before it but not perforce down to one texel,
// as a KTX 2 file that holds them to the byte: not encoded, but packed by zstd.
std::vector<std::byte> StoreLevels(
    std::span<const TextureLevel> levels, std::string_view name,
    ColourSpace colourSpace = ColourSpace::Linear);

// The same as Basis Universal UASTC, quickly and with no rate-distortion optimisation, whose blocks
// then hang on nothing but themselves: the same bytes on any number of threads. What two images have
// alike on the line they meet on comes out a hair apart (docs/terrain.md, "Maps laid over it").
std::vector<std::byte> EncodeLevels(
    std::span<const TextureLevel> levels, std::string_view name, ColourSpace colourSpace,
    std::uint32_t threads);

// A square image's four channels as half floats, of one level, packed by zstd.
std::vector<std::byte> StoreHalfFloats(
    std::span<const glm::vec4> texels, std::uint32_t side, std::string_view name);

// A KTX 2 file's four channels, level by level, as a device reads them but for the format they are
// transcoded to, an alpha of 255 throughout for one with none; and its alpha alone. It is Basis
// Universal, or as StoreLevels writes one. Throws std::runtime_error naming the image for bytes that do
// not decode.
std::vector<TextureLevel> ColourLevels(std::span<const std::byte> ktx2, std::string_view name);
std::vector<Geometry::AlphaLevel> AlphaLevels(std::span<const std::byte> ktx2, std::string_view name);
} // namespace Jettison::Cook
