#pragma once

#include <climits>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>
#include <vector>

#include <jettison/core/Assert.h>

namespace Jettison::Core
{
inline constexpr std::uint64_t kKibibyte = std::uint64_t{1} << 10;
inline constexpr std::uint64_t kMebibyte = std::uint64_t{1} << 20;


// The bytes as text, and text as bytes: views of the same memory, valid while it is.
inline std::string_view AsText(std::span<const std::byte> bytes)
{
	return {reinterpret_cast<const char *>(bytes.data()), bytes.size()};
}


inline std::span<const std::byte> AsBytes(std::string_view text)
{
	return std::as_bytes(std::span{text.data(), text.size()});
}


// The unsigned number in the first width bytes (at most 8), least significant first. The caller has
// checked that the bytes are there: each format's checking function does, so the error names its file.
inline std::uint64_t LoadLittleEndian(std::span<const std::byte> bytes, std::size_t width)
{
	JETTISON_ASSERT(width <= sizeof(std::uint64_t) && width <= bytes.size());
	std::uint64_t value = 0;
	for (std::size_t index = width; index-- > 0;)
		value = (value << CHAR_BIT) | std::to_integer<std::uint64_t>(bytes[index]);
	return value;
}


// The same, most significant first, as an sfnt font stores its numbers.
inline std::uint64_t LoadBigEndian(std::span<const std::byte> bytes, std::size_t width)
{
	JETTISON_ASSERT(width <= sizeof(std::uint64_t) && width <= bytes.size());
	std::uint64_t value = 0;
	for (std::size_t index = 0; index < width; ++index)
		value = (value << CHAR_BIT) | std::to_integer<std::uint64_t>(bytes[index]);
	return value;
}


// Writes the low width bytes of value (at most 8) into the first width bytes, least significant first.
inline void StoreLittleEndian(std::span<std::byte> out, std::uint64_t value, std::size_t width)
{
	JETTISON_ASSERT(width <= sizeof(std::uint64_t) && width <= out.size());
	for (std::size_t index = 0; index < width; ++index)
		out[index] = static_cast<std::byte>(value >> (CHAR_BIT * index));
}


// The same, appended.
inline void AppendLittleEndian(std::vector<std::byte> &out, std::uint64_t value, std::size_t width)
{
	JETTISON_ASSERT(width <= sizeof(std::uint64_t));
	for (std::size_t index = 0; index < width; ++index)
		out.push_back(static_cast<std::byte>(value >> (CHAR_BIT * index)));
}
} // namespace Jettison::Core
