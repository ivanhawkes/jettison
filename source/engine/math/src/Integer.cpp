#include <jettison/math/Integer.h>

#include <algorithm>
#include <cmath>

namespace Jettison::Math
{
std::optional<std::int64_t> MulDiv(std::int64_t a, std::int64_t b, std::int64_t divisor, Round round)
{
	if (divisor <= 0)
		return std::nullopt;
	const __int128 product = static_cast<__int128>(a) * b;

	// The quotient towards negative infinity and what is left, in [0, divisor): the remainder's
	// double is below 2^64, where the product's would overflow 128 bits at -2^63 squared.
	__int128 quotient = product / divisor;
	__int128 remainder = product % divisor;
	if (remainder < 0)
	{
		quotient -= 1;
		remainder += divisor;
	}
	if (round == Round::Up && remainder != 0)
		quotient += 1;
	else if (round == Round::HalfUp && 2 * remainder >= divisor)
		quotient += 1;
	if (quotient < std::numeric_limits<std::int64_t>::min() ||
	    quotient > std::numeric_limits<std::int64_t>::max())
		return std::nullopt;
	return static_cast<std::int64_t>(quotient);
}


std::int64_t SaturatingAdd(std::int64_t a, std::int64_t b)
{
	return static_cast<std::int64_t>(std::clamp<__int128>(
	    static_cast<__int128>(a) + b, std::numeric_limits<std::int64_t>::min(),
	    std::numeric_limits<std::int64_t>::max()));
}
} // namespace Jettison::Math
