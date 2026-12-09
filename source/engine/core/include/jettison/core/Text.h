#pragma once

#include <array>
#include <charconv>
#include <cmath>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <type_traits>

namespace Jettison::Core
{
// The number the whole text spells, in std::from_chars's form: no leading '+' or space, and nothing
// for empty text, text with anything after the number, a value out of T's range, or a float that is
// not finite. A caller that takes a '+' or other spellings (YAML's .inf) handles them first, and
// keeps its own range checks.
template <typename T>
    requires std::is_arithmetic_v<T> && (!std::is_same_v<T, bool>)
std::optional<T> ParseNumber(std::string_view text)
{
	if (text.empty())
		return std::nullopt;
	T value{};
	const char *const last = text.data() + text.size();
	const auto [stop, error] = std::from_chars(text.data(), last, value);
	if (error != std::errc{} || stop != last)
		return std::nullopt;
	if constexpr (std::is_floating_point_v<T>)
	{
		if (!std::isfinite(value))
			return std::nullopt;
	}
	return value;
}


// The shortest text std::from_chars reads back as the same value (std::to_chars's form): what the
// YAML files store, so it is part of their bytes.
template <typename T>
    requires std::is_arithmetic_v<T> && (!std::is_same_v<T, bool>)
std::string FormatShortest(T value)
{
	// Past the longest form: a double's -2.2250738585072014e-308 is 24 characters.
	constexpr std::size_t kMostCharacters = 32;
	std::array<char, kMostCharacters> buffer{};
	const auto result = std::to_chars(buffer.data(), buffer.data() + buffer.size(), value);
	return {buffer.data(), result.ptr};
}


// A switch's setting: true, on or 1, false, off or 0; nothing for any other text.
std::optional<bool> ParseSwitch(std::string_view text);
} // namespace Jettison::Core
