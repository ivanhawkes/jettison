#pragma once

#include <exception>
#include <span>
#include <string>
#include <string_view>
#include <utility>

namespace Jettison::Test
{
// Whether the text holds the part.
inline bool Contains(std::string_view text, std::string_view part)
{
	return text.find(part) != std::string_view::npos;
}


// Whether any of the lines holds the part.
inline bool Contains(std::span<const std::string> lines, std::string_view part)
{
	for (const std::string &line : lines)
		if (Contains(line, part))
			return true;
	return false;
}


// The message of the Error the call throws, or empty when it throws none; any other exception goes on
// through.
template <typename Error = std::exception, typename Call> std::string Refusal(Call &&call)
{
	try
	{
		std::forward<Call>(call)();
	}
	catch (const Error &error)
	{
		return error.what();
	}
	return {};
}
} // namespace Jettison::Test
