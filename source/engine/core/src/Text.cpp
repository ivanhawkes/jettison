#include <jettison/core/Text.h>

#include <algorithm>
#include <format>
#include <functional>

namespace Jettison::Core
{
namespace
{
// JSON's escapes: the bytes below the space are control characters (RFC 8259, section 7).
constexpr unsigned char kFirstPrintable = 0x20;

// UTF-8's lead bytes: below 0x80 a byte stands alone, 0x80 to 0xBF continue a sequence, and 0xC0,
// 0xE0 and 0xF0 start a sequence of 2, 3 and 4 bytes; 0xF8 and above start none (RFC 3629).
constexpr unsigned char kContinuation = 0x80;
constexpr unsigned char kTwo = 0xC0;
constexpr unsigned char kThree = 0xE0;
constexpr unsigned char kFour = 0xF0;
constexpr unsigned char kPastFour = 0xF8;
constexpr std::size_t kLongestSequence = 4;


char LowerAscii(char character)
{
	return character >= 'A' && character <= 'Z' ? static_cast<char>(character - 'A' + 'a') : character;
}
} // namespace


std::optional<bool> ParseSwitch(std::string_view text)
{
	if (text == "true" || text == "on" || text == "1")
		return true;
	if (text == "false" || text == "off" || text == "0")
		return false;
	return std::nullopt;
}


std::string_view Trim(std::string_view text, std::string_view characters)
{
	const std::size_t first = text.find_first_not_of(characters);
	if (first == std::string_view::npos)
		return {};
	return text.substr(first, text.find_last_not_of(characters) - first + 1);
}


std::string ToLowerAscii(std::string_view text)
{
	std::string lower{text};
	std::ranges::transform(lower, lower.begin(), LowerAscii);
	return lower;
}


bool ContainsIgnoringCase(std::string_view text, std::string_view part)
{
	return part.empty() || !std::ranges::search(text, part, {}, LowerAscii, LowerAscii).empty();
}


std::string Join(std::span<const std::string> items, std::string_view separator)
{
	return Join(items, separator, std::identity{});
}


std::string JsonQuote(std::string_view text)
{
	std::string quoted{"\""};
	for (const char character : text)
	{
		if (character == '"' || character == '\\')
			quoted += {'\\', character};
		else if (static_cast<unsigned char>(character) < kFirstPrintable)
			quoted += std::format("\\u{:04x}", static_cast<unsigned>(character));
		else
			quoted += character;
	}
	return quoted + '"';
}


std::size_t Utf8SequenceLength(unsigned char lead)
{
	if (lead < kContinuation)
		return 1;
	if (lead < kTwo)
		return 0;
	if (lead < kThree)
		return 2;
	if (lead < kFour)
		return 3;
	return lead < kPastFour ? kLongestSequence : 0;
}


bool IsUtf8(std::string_view text)
{
	const auto continues = [](char byte)
	{
		const auto value = static_cast<unsigned char>(byte);
		return value >= kContinuation && value < kTwo;
	};
	while (!text.empty())
	{
		const std::size_t length = Utf8SequenceLength(static_cast<unsigned char>(text.front()));
		if (length == 0 || length > text.size() ||
		    !std::ranges::all_of(text.substr(1, length - 1), continues))
			return false;
		text.remove_prefix(length);
	}
	return true;
}
} // namespace Jettison::Core
