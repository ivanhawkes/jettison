#include <jettison/math/Colour.h>

#include <algorithm>
#include <cmath>

namespace Jettison::Math
{
namespace
{
// The transfer function's constants: where its straight part ends on each side, its slope, and the
// curve's offset, scale and exponent.
constexpr float kSrgbLinearLimit = 0.04045f;
constexpr float kLinearSrgbLimit = 0.0031308f;
constexpr float kSrgbLinearSlope = 12.92f;
constexpr float kSrgbOffset = 0.055f;
constexpr float kSrgbScale = 1.055f;
constexpr float kSrgbGamma = 2.4f;

constexpr float kByteMax = 255.0f;
} // namespace


float SrgbToLinear(float encoded)
{
	return encoded <= kSrgbLinearLimit ? encoded / kSrgbLinearSlope
	                                   : std::pow((encoded + kSrgbOffset) / kSrgbScale, kSrgbGamma);
}


float LinearToSrgb(float linear)
{
	return linear <= kLinearSrgbLimit
	           ? linear * kSrgbLinearSlope
	           : (kSrgbScale * std::pow(linear, 1.0f / kSrgbGamma)) - kSrgbOffset;
}


std::uint8_t UnitToByte(float value)
{
	return static_cast<std::uint8_t>(std::lround(std::clamp(value, 0.0f, 1.0f) * kByteMax));
}
} // namespace Jettison::Math
