#pragma once

#include <cstdint>
#include <limits>

namespace Jettison::Core
{
// A typed handle: an index into some owner's table and the generation of that slot when the
// handle was made. A handle whose generation no longer matches the slot's is stale, and the owner
// says so instead of handing back whatever now lives at the index. Caches key on these, not on
// addresses (docs/coding-standards.md, "Ownership and lifetime"), since a reload reuses an address.
// The tag type makes a texture handle and a model handle different types. Null is {0, 0}.
template <typename Tag> struct Handle
{
	std::uint32_t index{0};
	std::uint32_t generation{0};

	constexpr bool IsNull() const
	{
		return generation == 0;
	}

	friend constexpr bool operator==(const Handle &, const Handle &) = default;
};

// The generation a slot takes when what it held goes: the next one, skipping 0, the null handle's, so
// a slot reused 2^32 times never gives out a handle that reads as null.
constexpr std::uint32_t NextGeneration(std::uint32_t generation)
{
	return generation == std::numeric_limits<std::uint32_t>::max() ? 1 : generation + 1;
}
} // namespace Jettison::Core
