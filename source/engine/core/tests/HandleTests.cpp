#include <jettison/core/Handle.h>

#include <doctest/doctest.h>

#include <cstdint>
#include <limits>

using namespace Jettison::Core;

TEST_CASE("Handle: null is generation 0, and a slot's next generation is never 0")
{
	using TestHandle = Handle<struct TestTag>;
	CHECK(TestHandle{}.IsNull());
	CHECK_FALSE(TestHandle{0, 1}.IsNull());

	static_assert(NextGeneration(1) == 2);
	CHECK(NextGeneration(0) == 1);
	CHECK(
	    NextGeneration(std::numeric_limits<std::uint32_t>::max() - 1) ==
	    std::numeric_limits<std::uint32_t>::max());
	CHECK(NextGeneration(std::numeric_limits<std::uint32_t>::max()) == 1);
}
