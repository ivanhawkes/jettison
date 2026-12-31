#pragma once

#include <array>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <optional>
#include <ranges>
#include <span>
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
	const char *const first = text.data();
	const char *const last = first + text.size();
	const auto [stop, error] = std::from_chars(first, last, value);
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


// The text without the characters given at either end.
std::string_view Trim(std::string_view text, std::string_view characters = " ");


// The text with its ASCII capitals lower-cased and every other byte, UTF-8's included, as it is: what
// a name compared without regard to case is, whatever the process's locale.
std::string ToLowerAscii(std::string_view text);


// Whether part is in the text, ASCII letters matching whatever their case; true for an empty part.
bool ContainsIgnoringCase(std::string_view text, std::string_view part);


// The items with the separator between each two, each as the projection gives it.
template <std::ranges::input_range Range, typename Projection>
std::string Join(Range &&items, std::string_view separator, Projection projection)
{
	std::string joined;
	bool first = true;
	for (auto &&item : items)
	{
		if (!first)
			joined += separator;
		first = false;
		joined += projection(item);
	}
	return joined;
}


// The same for the items themselves.
std::string Join(std::span<const std::string> items, std::string_view separator);


// The text as a quoted JSON string: a quote and a backslash escaped, a byte below 0x20 as \u00xx, and
// every other byte, UTF-8's included, as it is.
std::string JsonQuote(std::string_view text);


// The bytes a UTF-8 sequence takes from its first byte, 1 to 4; 0 for a byte no sequence starts with
// (a continuation byte, or 0xF8 and above).
std::size_t Utf8SequenceLength(unsigned char lead);


// Whether the text is whole UTF-8 sequences: what a mod's text is held to before a reader that takes it
// for granted.
bool IsUtf8(std::string_view text);
} // namespace Jettison::Core
