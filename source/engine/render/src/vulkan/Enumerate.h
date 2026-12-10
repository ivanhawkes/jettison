#pragma once

#include <vulkan/vulkan.h>

#include <cstdint>
#include <format>
#include <stdexcept>
#include <string_view>
#include <vector>

namespace Jettison::Render
{
// What a Vulkan list query gives, asked the specification's two-call way: the count, then the list.
// Asked again when the list grew between the two (VK_INCOMPLETE), and cut to the count the second
// call wrote when it shrank. query(pCount, pItems) is the Vulkan call with its other arguments bound.
// Throws std::runtime_error naming the query and its VkResult when either call fails.
template <typename Item, typename Query> std::vector<Item> Enumerate(std::string_view what, Query query)
{
	for (;;)
	{
		std::uint32_t count = 0;
		if (const VkResult result = query(&count, nullptr); result != VK_SUCCESS)
			throw std::runtime_error(std::format("{} failed (VkResult {})", what, int{result}));
		std::vector<Item> items(count);
		const VkResult result = query(&count, items.data());
		if (result == VK_INCOMPLETE)
			continue;
		if (result != VK_SUCCESS)
			throw std::runtime_error(std::format("{} failed (VkResult {})", what, int{result}));
		items.resize(count);
		return items;
	}
}
} // namespace Jettison::Render
