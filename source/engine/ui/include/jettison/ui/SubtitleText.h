#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include <jettison/core/Bytes.h>

namespace Jettison::Ui
{
// The columns a row of a subtitle holds, a letter of Chinese, Japanese or Korean taking two: 42
// letters, or 21 of theirs. What a document's widest row must fit, at the player's largest size.
inline constexpr std::size_t kSubtitleColumns = 42;

// The rows shown at once, at most.
inline constexpr std::size_t kSubtitleRows = 2;

// The most of one line's text, a long speech's: past it the text is refused.
inline constexpr std::size_t kMaxSubtitleBytes = 4 * Core::kKibibyte;

// The largest file of a film's lines, and the most lines in one: four hours of a line every two
// seconds, which take half of this.
inline constexpr std::size_t kMaxFilmTextBytes = Core::kMebibyte;
inline constexpr std::size_t kMaxFilmLines = 7200;

// What is on the screen at once of a line.
struct SubtitlePart
{
	// One, or kSubtitleRows at most.
	std::vector<std::string> rows;

	// Where in the line it begins, by the share of the columns before it: from 0 to 1.
	double from{0.0};

	// How long it takes to read.
	double readSeconds{0.0};
};

// A line's text cut into parts, each of two rows at most: broken at a space, or between two letters of
// Chinese or Japanese where neither is a mark that may not begin or end a row (Japanese's kinsoku), and
// a part at the end of a sentence or a clause where it has one past its middle. A newline ends a row.
// A word longer than a row is cut where the row ends. None for a text of no letters. Throws
// std::runtime_error, saying why, for one that is not UTF-8 or is past kMaxSubtitleBytes.
std::vector<SubtitlePart> CutSubtitle(std::string_view text);

// A film's line, shown from one second of the film to another.
struct FilmLine
{
	double from{0.0};
	double to{0.0};
	std::vector<SubtitlePart> parts;
};

// The lines of a SubRip file (.srt): each a number, its times (00:01:02,500 --> 00:01:04,000) and its
// rows of text, then an empty row. The format's <i>, <b>, <u> and <font> are taken out. The file is a
// mod's as much as a game's, so one that is anything else is refused, as is one past the limits above:
// std::runtime_error naming it, the row and why.
std::vector<FilmLine> ReadFilmText(std::string_view file, std::string_view text);
} // namespace Jettison::Ui
