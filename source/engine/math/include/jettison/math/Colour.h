#pragma once

#include <cstdint>

namespace Jettison::Math
{
// The sRGB transfer function (IEC 61966-2-1), each way, for a channel in [0, 1]: what an sRGB
// image stores to the light it means, and back. The shaders' colour.glsl is the same formula.
float SrgbToLinear(float encoded);

float LinearToSrgb(float linear);

// A channel in [0, 1] as a byte, rounded to the nearest; a value outside is clamped first.
std::uint8_t UnitToByte(float value);
} // namespace Jettison::Math
