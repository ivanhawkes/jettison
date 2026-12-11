#pragma once

#include <algorithm>
#include <functional>
#include <memory>
#include <ranges>

namespace Jettison::Core
{
// The element of a range sorted by the projection whose projection equals the key, or null: a lookup
// in a sorted vector kept in place of a map. Where a caller needs the insertion position or the start
// of a scan, it calls std::ranges::lower_bound itself.
template <std::ranges::contiguous_range Range, typename Key, typename Projection = std::identity>
auto *FindSorted(Range &range, const Key &key, Projection projection = {})
{
	const auto found = std::ranges::lower_bound(range, key, {}, projection);
	return found != std::ranges::end(range) && std::invoke(projection, *found) == key
	           ? std::to_address(found)
	           : nullptr;
}
} // namespace Jettison::Core
