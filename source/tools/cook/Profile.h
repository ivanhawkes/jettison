#pragma once

#include <cstddef>
#include <cstdint>
#include <string_view>
#include <vector>

#include <glm/vec4.hpp>

namespace Jettison::Cook
{
// The texels along a side of a cooked profile (light_list.glsl's kProfileSide).
inline constexpr std::uint32_t kProfileSide = 128;

// How bright a light's fitting is each way, by its maker's photometric file (IES LM-63), as an image:
// across, the turn about its axis, from its texel's middle; down, the angle from the axis, from
// straight along it in the first row to straight behind it in the last. Each texel is a share of what
// one alike all round would be, so the mean over all ways is 1 and a lamp keeps its own lumens, however
// many the file's lamp has.
//
// What is read is what makers' files are: type C photometry with no tilt, its angles from the axis over
// the lower half, the upper or both, and about it whole, by halves, by quarters or alike all round.
// Throws std::runtime_error naming the file and the line for any other, and for one that is not whole.
std::vector<glm::vec4> ReadProfile(std::string_view text, std::string_view name);
} // namespace Jettison::Cook
