#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace Jettison::Test
{
// A GLB with one text of its JSON put for another, where it is first; throws where it is not.
inline std::vector<std::byte> GlbWith(
    std::span<const std::byte> glb, std::string_view from, std::string_view to)
{
	constexpr std::size_t kHeader = 12;
	constexpr std::size_t kText = kHeader + 8;
	constexpr std::size_t kAlign = 4;
	std::uint32_t length = 0;
	std::memcpy(&length, glb.data() + kHeader, sizeof length);
	std::string json{reinterpret_cast<const char *>(glb.data()) + kText, length};
	const std::size_t at = json.find(from);
	if (at == std::string::npos)
		throw std::runtime_error("The GLB has no '" + std::string{from} + "'");
	json.replace(at, from.size(), to);
	json.resize((json.size() + kAlign - 1) / kAlign * kAlign, ' ');
	std::vector<std::byte> made{glb.begin(), glb.begin() + kText};
	const auto text = std::as_bytes(std::span{json});
	made.insert(made.end(), text.begin(), text.end());
	made.insert(made.end(), glb.begin() + kText + length, glb.end());
	const auto chunk = static_cast<std::uint32_t>(json.size());
	const auto whole = static_cast<std::uint32_t>(made.size());
	std::memcpy(made.data() + kHeader, &chunk, sizeof chunk);
	std::memcpy(made.data() + kHeader - sizeof whole, &whole, sizeof whole);
	return made;
}
} // namespace Jettison::Test
