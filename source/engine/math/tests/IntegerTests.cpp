#include <doctest/doctest.h>

#include <cstdint>
#include <limits>

#include <jettison/math/Integer.h>

using namespace Jettison::Math;

namespace
{
constexpr std::int64_t kMost = std::numeric_limits<std::int64_t>::max();
constexpr std::int64_t kLeast = std::numeric_limits<std::int64_t>::min();
} // namespace


TEST_CASE("Integer: DivideUp and AlignUp round up, without overflowing near the largest value")
{
	static_assert(DivideUp(0u, 4u) == 0u);
	static_assert(DivideUp(8u, 4u) == 2u);
	static_assert(DivideUp(9u, 4u) == 3u);
	constexpr std::size_t kLargest = std::numeric_limits<std::size_t>::max();
	CHECK(DivideUp(kLargest, std::size_t{2}) == (kLargest / 2) + 1);
	static_assert(AlignUp(0u, 4u) == 0u);
	static_assert(AlignUp(5u, 4u) == 8u);
	static_assert(AlignUp(8u, 4u) == 8u);
	CHECK(AlignUp(std::uint64_t{17}, std::uint64_t{16}) == 32);
}


TEST_CASE("Integer: FloorDivide and FloorModulo round towards negative infinity")
{
	CHECK(FloorDivide(7, 2) == 3);
	CHECK(FloorDivide(-7, 2) == -4);
	CHECK(FloorDivide(-8, 2) == -4);
	CHECK(FloorModulo(-1, 60) == 59);
	CHECK(FloorModulo(7, 3) == 1);
	CHECK(FloorModulo(std::int64_t{-86401}, std::int64_t{86400}) == 86399);
}


TEST_CASE("Integer: MulDiv rounds as asked, from the exact product")
{
	CHECK(MulDiv(7, 3, 2, Round::Down) == 10);
	CHECK(MulDiv(7, 3, 2, Round::Up) == 11);
	CHECK(MulDiv(7, 3, 2, Round::HalfUp) == 11);
	CHECK(MulDiv(-7, 3, 2, Round::Down) == -11);
	CHECK(MulDiv(-7, 3, 2, Round::Up) == -10);
	CHECK(MulDiv(-7, 3, 2, Round::HalfUp) == -10);
	CHECK(MulDiv(10, 1, 3, Round::HalfUp) == 3);
	CHECK(MulDiv(11, 1, 3, Round::HalfUp) == 4);
	CHECK(MulDiv(6, 4, 2, Round::Up) == 12);

	// The product past 64 bits, the quotient within them.
	CHECK(MulDiv(kMost, kMost, kMost, Round::Down) == kMost);
	CHECK(MulDiv(kLeast, kMost, kMost, Round::Down) == kLeast);
	CHECK(MulDiv(kLeast, kLeast, kMost, Round::Down) == std::nullopt);
	CHECK(MulDiv(kMost, 2, 1, Round::Down) == std::nullopt);
	CHECK(MulDiv(1, 1, 0, Round::Down) == std::nullopt);
	CHECK(MulDiv(1, 1, -1, Round::Down) == std::nullopt);
}


TEST_CASE("Integer: SaturatingAdd and SaturatingCast hold at the type's ends")
{
	CHECK(SaturatingAdd(1, 2) == 3);
	CHECK(SaturatingAdd(kMost, 1) == kMost);
	CHECK(SaturatingAdd(kLeast, -1) == kLeast);
	CHECK(SaturatingAdd(kMost, kLeast) == -1);

	CHECK(SaturatingCast<std::int64_t>(2.75) == 2);
	CHECK(SaturatingCast<std::int64_t>(-2.75) == -2);
	CHECK(SaturatingCast<std::int64_t>(0x1p63) == kMost);
	CHECK(SaturatingCast<std::int64_t>(-0x1p64) == kLeast);
	CHECK(SaturatingCast<std::int64_t>(std::numeric_limits<double>::quiet_NaN()) == 0);
	CHECK(SaturatingCast<std::uint64_t>(-1.0) == 0);
	CHECK(SaturatingCast<std::uint64_t>(0x1p64) == std::numeric_limits<std::uint64_t>::max());
	CHECK(SaturatingCast<std::uint32_t>(4294967295.0) == 4294967295u);
	CHECK(SaturatingCast<std::int32_t>(1e10) == std::numeric_limits<std::int32_t>::max());
}


TEST_CASE("Integer: ToUnorm16 and ToSnorm16 round to the nearest and clamp")
{
	CHECK(ToUnorm16(0.0f) == 0);
	CHECK(ToUnorm16(1.0f) == 65535);
	CHECK(ToUnorm16(0.5f) == 32768);
	CHECK(ToUnorm16(-1.0f) == 0);
	CHECK(ToUnorm16(2.0f) == 65535);
	CHECK(ToSnorm16(-1.0f) == -32767);
	CHECK(ToSnorm16(1.0f) == 32767);
	CHECK(ToSnorm16(0.0f) == 0);
	CHECK(ToSnorm16(-2.0f) == -32767);
}
