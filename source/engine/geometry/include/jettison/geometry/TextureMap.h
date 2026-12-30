#pragma once

#include <cstdint>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

namespace Jettison::Geometry
{
// A texture's map word, the last word of its file name before the extension, with "detail-" before it
// for a detail layer: color, normal, orm, emissive, height, mask, mask-b, roughness or metallic, as
// Manifest's art standards name maps ("hull-plating-a-detail-normal.png" is detail-normal). A view
// into path; nothing for a name that ends in none, or that is no more than the word.
std::optional<std::string_view> MapWord(std::string_view path);

// Whether a map word is colour, and so sRGB: color and emissive. A detail layer's colour is data, as
// the import script encodes it, and so is every other map.
bool IsColourMap(std::string_view word);

// The mip level below an image of `channels` interleaved samples a pixel (8 or 16 bits), by a box
// filter: each pixel the mean of the two by two above it, or of three along a side where an odd side's
// last pixel takes the row or column left over, so every pixel above is weighed once. Each side
// halves, rounded down, and never goes below one. An 8-bit sRGB image's colour is averaged in linear
// light; its fourth channel, alpha, and every other sample, as integers rounded to the nearest.
template <typename Sample>
std::vector<Sample> HalveImage(
    std::span<const Sample> pixels, std::uint32_t width, std::uint32_t height, int channels, bool srgb);

// An sRGB image of three 8-bit channels brought down to a size no greater either way: each pixel the
// mean, in linear light, of the part of the image it covers.
std::vector<std::uint8_t> ShrinkImage(
    std::span<const std::uint8_t> pixels, std::uint32_t width, std::uint32_t height,
    std::uint32_t toWidth, std::uint32_t toHeight);
} // namespace Jettison::Geometry
