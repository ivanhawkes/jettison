#pragma once

#include <optional>
#include <string_view>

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
} // namespace Jettison::Geometry
