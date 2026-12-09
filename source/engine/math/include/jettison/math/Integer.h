#pragma once

#include <algorithm>
#include <cmath>
#include <concepts>
#include <cstdint>
#include <limits>
#include <optional>

namespace Jettison::Math
{
// value / divisor rounded up, which value + divisor - 1 would overflow near the type's largest
// value. The divisor is not 0.
template <std::unsigned_integral T> constexpr T DivideUp(T value, T divisor)
{
	return (value / divisor) + (value % divisor != 0 ? T{1} : T{0});
}


// The least multiple of the alignment not below the value; the alignment is not 0. The caller
// checks a result that could pass the type's largest value.
template <std::unsigned_integral T> constexpr T AlignUp(T value, T alignment)
{
	return DivideUp(value, alignment) * alignment;
}


// Division rounding towards negative infinity, so -1 / 60 is -1, not 0. The divisor is positive.
template <std::signed_integral T> constexpr T FloorDivide(T value, T divisor)
{
	const T quotient = value / divisor;
	return (value % divisor < 0) ? quotient - 1 : quotient;
}


// What FloorDivide leaves, in [0, divisor).
template <std::signed_integral T> constexpr T FloorModulo(T value, T divisor)
{
	return value - (FloorDivide(value, divisor) * divisor);
}


// How MulDiv rounds a quotient that is not whole: towards negative infinity, towards positive
// infinity, or to the nearest, a half towards positive infinity.
enum class Round
{
	Down,
	Up,
	HalfUp
};

// a * b / divisor, the product held exactly in 128 bits, rounded as asked; nothing when the divisor
// is not positive or the result does not fit in 64 bits.
std::optional<std::int64_t> MulDiv(std::int64_t a, std::int64_t b, std::int64_t divisor, Round round);

// The sum, held at the type's least or largest value rather than overflowing.
std::int64_t SaturatingAdd(std::int64_t a, std::int64_t b);


// The value truncated towards 0, held at the integer type's least or largest value where it lies
// outside them; NaN gives 0.
template <std::integral T> T SaturatingCast(double value)
{
	// The type's bounds as doubles: the least is 0 or a power of two, exact, and one past the largest
	// is a power of two, where the largest itself would round up to it.
	constexpr double kLeast = static_cast<double>(std::numeric_limits<T>::min());
	constexpr double kPastLargest = static_cast<double>((std::numeric_limits<T>::max() / 2) + 1) * 2.0;
	if (std::isnan(value))
		return T{0};
	if (value < kLeast)
		return std::numeric_limits<T>::min();
	if (value >= kPastLargest)
		return std::numeric_limits<T>::max();
	return static_cast<T>(value);
}


// A value in [0, 1] as a 16-bit unsigned normalised integer, and one in [-1, 1] as a signed one,
// rounded to the nearest (KHR_mesh_quantization's packing); a value outside is clamped first.
std::uint16_t ToUnorm16(float value);

std::int16_t ToSnorm16(float value);
} // namespace Jettison::Math
