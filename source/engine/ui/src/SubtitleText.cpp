#include <jettison/ui/SubtitleText.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <format>
#include <optional>
#include <span>
#include <stdexcept>
#include <utility>

#include <jettison/core/Text.h>

namespace Jettison::Ui
{
namespace
{
// How fast a player reads, in letters a second, and the least a part is up however short it is, long
// enough to be noticed: best guesses. A letter of Chinese or Japanese says more, so fewer are read.
constexpr double kReadLettersASecond = 17.0;
constexpr double kReadWideLettersASecond = 6.0;
constexpr double kLeastReadSeconds = 1.0;

// UTF-8's continuation bytes: 10xxxxxx, six bits of the letter each.
constexpr unsigned kContinuationMask = 0xc0;
constexpr unsigned kContinuation = 0x80;
constexpr unsigned kContinuationBits = 6;

// What may not begin a row: closing brackets and quotes, stops, small kana and marks that repeat or
// lengthen the letter before (JIS X 4051's rules), and what European languages set after a space of
// their own ("Quoi ?").
constexpr std::u32string_view kNotFirst =
    U"、。，．・：；？！゛゜ヽヾゝゞ々ー〜）］｝〕〉》」』】〙〗〟’”»›…‥―％℃"
    U"ぁぃぅぇぉっゃゅょゎゕゖァィゥェォッャュョヮヵヶ｡｣､･ﾞﾟ)]},.!?:;%";

// What may not end one: opening brackets and quotes, and what goes before a number.
constexpr std::u32string_view kNotLast = U"（［｛〔〈《「『【〘〖〝‘“«‹([{￥＄￡$£¥";

// Where a part best ends: a sentence, or else a clause; and what closes after either.
constexpr std::u32string_view kSentenceEnds = U".!?。！？…";
constexpr std::u32string_view kClauseEnds = U",;:、，；：―";
constexpr std::u32string_view kClosers = U")]}\"'’”»）］｝〕〉》」』】";

// How well a row or a part ends before a letter, the best first.
enum class Ending : std::uint8_t
{
	Sentence,
	Clause,

	// A space, or in Japanese a kana before a letter that is none, where a word most often begins.
	Word,
	Letter
};

// What two rows may differ by, in columns, to end the first at a clause rather than a word, or at a
// word rather than within one: half a row.
constexpr std::size_t kEndingColumns = kSubtitleColumns / 2;

struct Range
{
	char32_t first;
	char32_t last;
};

// Letters two columns wide (Unicode's East Asian Width, W and F), in blocks; and of them Korean's,
// which is written with spaces and broken at them.
constexpr std::array<Range, 11> kWide{
    {{0x1100, 0x115f},
     {0x2e80, 0x303e},
     {0x3041, 0x4dbf},
     {0x4e00, 0xa4cf},
     {0xac00, 0xd7a3},
     {0xf900, 0xfaff},
     {0xfe30, 0xfe6f},
     {0xff00, 0xff60},
     {0xffe0, 0xffe6},
     {0x1f300, 0x1faff},
     {0x20000, 0x3fffd}}};
constexpr std::array<Range, 2> kKorean{{{0x1100, 0x115f}, {0xac00, 0xd7a3}}};

constexpr std::array<Range, 1> kHiragana{{{0x3041, 0x309f}}};

// Marks set over the letter before.
constexpr std::array<Range, 2> kCombining{{{0x0300, 0x036f}, {0xfe00, 0xfe0f}}};
constexpr char32_t kIdeographicSpace = 0x3000;

struct Letter
{
	char32_t code{0};
	std::size_t at{0};
	std::size_t columns{1};
};


bool Within(std::span<const Range> ranges, char32_t code)
{
	return std::ranges::any_of(
	    ranges, [code](const Range &range) { return code >= range.first && code <= range.last; });
}


bool Has(std::u32string_view letters, char32_t code)
{
	return letters.find(code) != std::u32string_view::npos;
}


bool IsSpace(char32_t code)
{
	return code == U' ' || code == U'\t' || code == U'\r' || code == U'\n' || code == kIdeographicSpace;
}


// Whether a row may be broken on either side of the letter with no space there.
bool StandsAlone(const Letter &letter)
{
	return letter.columns == 2 && !Within(kKorean, letter.code);
}


std::vector<Letter> Decode(std::string_view text)
{
	std::vector<Letter> letters;
	letters.reserve(text.size());
	for (std::size_t at = 0; at < text.size();)
	{
		const auto lead = static_cast<unsigned char>(text[at]);
		const std::size_t length = Core::Utf8SequenceLength(lead);
		if (length == 0 || length > text.size() - at)
			throw std::runtime_error{"it is not UTF-8"};

		// The lead byte's own bits: all seven of one alone, or what its length leaves.
		constexpr unsigned kLeadBits = 7;
		char32_t code = length == 1 ? lead : lead & ((1u << (kLeadBits - length)) - 1u);
		for (std::size_t next = 1; next < length; ++next)
		{
			const auto byte = static_cast<unsigned char>(text[at + next]);
			if ((byte & kContinuationMask) != kContinuation)
				throw std::runtime_error{"it is not UTF-8"};
			code = (code << kContinuationBits) | (byte & ~kContinuationMask);
		}
		const std::size_t columns = Within(kCombining, code) || code == U'\n' ? 0
		                            : Within(kWide, code)                     ? 2
		                                                                      : 1;
		letters.push_back({code, at, columns});
		at += length;
	}
	return letters;
}

// A text's rows and parts, as runs of its letters.
class Cutter
{
  public:
	explicit Cutter(std::string_view text) : m_text{text}, m_letters{Decode(text)}
	{
	}


	std::vector<SubtitlePart> Cut() const
	{
		const std::size_t all = m_letters.size();
		const double columns = static_cast<double>(std::max<std::size_t>(Columns(0, all), 1));
		std::vector<SubtitlePart> parts;
		for (std::size_t begin = PastSpaces(0); begin < all;)
		{
			const std::size_t end = PartEnd(begin);
			SubtitlePart &part = parts.emplace_back();
			part.from = static_cast<double>(Columns(0, begin)) / columns;
			part.readSeconds = ReadSeconds(begin, end);
			const std::size_t second = SecondRow(begin, end);
			part.rows.push_back(Row(begin, second));
			if (second < end)
				part.rows.push_back(Row(second, end));
			begin = PastSpaces(end);
		}
		return parts;
	}

  private:
	std::size_t PastSpaces(std::size_t at) const
	{
		while (at < m_letters.size() && IsSpace(m_letters[at].code))
			++at;
		return at;
	}


	// The letters without the spaces at either end.
	std::span<const Letter> Trimmed(std::size_t begin, std::size_t end) const
	{
		while (begin < end && IsSpace(m_letters[begin].code))
			++begin;
		while (end > begin && IsSpace(m_letters[end - 1].code))
			--end;
		return std::span{m_letters}.subspan(begin, end - begin);
	}


	std::size_t Columns(std::size_t begin, std::size_t end) const
	{
		std::size_t columns = 0;
		for (const Letter &letter : Trimmed(begin, end))
			columns += letter.columns;
		return columns;
	}


	std::string Row(std::size_t begin, std::size_t end) const
	{
		const std::span<const Letter> row = Trimmed(begin, end);
		if (row.empty())
			return {};
		const std::size_t past = static_cast<std::size_t>(&row.back() - m_letters.data()) + 1;
		const std::size_t to = past < m_letters.size() ? m_letters[past].at : m_text.size();
		return std::string{m_text.substr(row.front().at, to - row.front().at)};
	}


	double ReadSeconds(std::size_t begin, std::size_t end) const
	{
		double seconds = 0.0;
		for (const Letter &letter : Trimmed(begin, end))
			seconds += letter.columns == 2 ? 1.0 / kReadWideLettersASecond : 1.0 / kReadLettersASecond;
		return std::max(seconds, kLeastReadSeconds);
	}


	// Whether a row may end before the letter, which is neither the first nor past the last.
	bool MayBreak(std::size_t at) const
	{
		const Letter &before = m_letters[at - 1];
		const Letter &after = m_letters[at];
		if (before.code == U'\n')
			return true;
		if (IsSpace(after.code) || after.columns == 0 || Has(kNotFirst, after.code) ||
		    Has(kNotLast, before.code))
			return false;
		return IsSpace(before.code) || StandsAlone(before) || StandsAlone(after);
	}


	// Where the row that begins there ends: the last place it may within its columns, a newline, or,
	// with neither, where it is full.
	std::size_t RowEnd(std::size_t begin) const
	{
		std::size_t fits = begin;
		std::size_t columns = 0;
		std::size_t spaces = 0;
		for (std::size_t end = begin + 1; end <= m_letters.size(); ++end)
		{
			const Letter &letter = m_letters[end - 1];
			if (IsSpace(letter.code))
				spaces += columns > 0 ? letter.columns : 0;
			else
				columns += std::exchange(spaces, 0) + letter.columns;
			if (columns > kSubtitleColumns)
				return fits > begin ? fits : end - 1;
			if (end == m_letters.size() || letter.code == U'\n')
				return end;
			if (MayBreak(end))
				fits = end;
		}
		return m_letters.size();
	}


	// What ends before the letter, whatever closes after it.
	Ending EndingAt(std::size_t at) const
	{
		std::size_t last = at - 1;
		while (last > 0 && (IsSpace(m_letters[last].code) || Has(kClosers, m_letters[last].code)))
			--last;
		if (Has(kSentenceEnds, m_letters[last].code))
			return Ending::Sentence;
		if (Has(kClauseEnds, m_letters[last].code))
			return Ending::Clause;
		return IsSpace(m_letters[at - 1].code) || (Within(kHiragana, m_letters[at - 1].code) &&
		                                           !Within(kHiragana, m_letters[at].code))
		           ? Ending::Word
		           : Ending::Letter;
	}


	std::size_t PartEnd(std::size_t begin) const
	{
		const std::size_t first = RowEnd(begin);
		const std::size_t full = first < m_letters.size() ? RowEnd(first) : first;
		if (PastSpaces(full) == m_letters.size())
			return m_letters.size();
		const std::size_t half = Columns(begin, full) / 2;
		for (const Ending ending : {Ending::Sentence, Ending::Clause, Ending::Word})
			for (std::size_t end = full; end > begin && Columns(begin, end) > half; --end)
				if (MayBreak(end) && EndingAt(end) <= ending)
					return end;
		return full;
	}


	// Where the part's second row begins, its end for a part of one: at its newline, or where the two
	// are nearest in length, a better ending counting for some of that.
	std::size_t SecondRow(std::size_t begin, std::size_t end) const
	{
		const std::size_t full = RowEnd(begin);
		if (PastSpaces(full) >= end)
			return end;
		std::size_t best = full;
		if (m_letters[full - 1].code == U'\n')
			return best;
		const auto cost = [&](std::size_t at)
		{
			const std::size_t first = Columns(begin, at);
			const std::size_t second = Columns(at, end);
			const Ending ending = EndingAt(at);
			return std::max(first, second) - std::min(first, second) +
			       (ending == Ending::Letter ? 2 * kEndingColumns
			        : ending == Ending::Word ? kEndingColumns
			                                 : 0);
		};
		for (std::size_t at = full - 1; at > begin; --at)
			if (MayBreak(at) && Columns(at, end) <= kSubtitleColumns && cost(at) < cost(best))
				best = at;
		return best;
	}

	std::string_view m_text;
	std::vector<Letter> m_letters;
};

// A SubRip time, 01:02:03,456: always this long.
constexpr std::size_t kTimeLetters = 12;
constexpr std::string_view kTimeArrow = " --> ";
constexpr double kSecondsAMinute = 60.0;
constexpr double kMinutesAnHour = 60.0;
constexpr double kMillisecondsASecond = 1000.0;
constexpr std::string_view kByteOrderMark = "\xef\xbb\xbf";


std::optional<double> ReadTime(std::string_view text)
{
	// Some writers put a full stop for the comma.
	if (text.size() != kTimeLetters || text[2] != ':' || text[5] != ':' ||
	    (text[8] != ',' && text[8] != '.'))
		return std::nullopt;
	const auto hours = Core::ParseNumber<unsigned>(text.substr(0, 2));
	const auto minutes = Core::ParseNumber<unsigned>(text.substr(3, 2));
	const auto seconds = Core::ParseNumber<unsigned>(text.substr(6, 2));
	const auto milliseconds = Core::ParseNumber<unsigned>(text.substr(9));
	if (!hours || !minutes || !seconds || !milliseconds || *minutes >= kMinutesAnHour ||
	    *seconds >= kSecondsAMinute)
		return std::nullopt;
	return (*hours * kMinutesAnHour + *minutes) * kSecondsAMinute + *seconds +
	       *milliseconds / kMillisecondsASecond;
}


// The text without its marks, <i> and </font>: a < that begins none stays.
std::string WithoutMarks(std::string_view text)
{
	std::string plain;
	for (std::size_t at = 0; at < text.size(); ++at)
	{
		const std::size_t end = text[at] == '<' ? text.find('>', at) : std::string_view::npos;
		if (end != std::string_view::npos)
		{
			std::string_view name = text.substr(at + 1, end - at - 1);
			name = name.substr(name.starts_with('/') ? 1 : 0);
			name = name.substr(0, name.find(' '));
			if (name == "i" || name == "b" || name == "u" || name == "font")
			{
				at = end;
				continue;
			}
		}
		plain += text[at];
	}
	return plain;
}
} // namespace


std::vector<SubtitlePart> CutSubtitle(std::string_view text)
{
	if (text.size() > kMaxSubtitleBytes)
		throw std::runtime_error{std::format(
		    "it is {} bytes, more than the {} a line may be", text.size(), kMaxSubtitleBytes)};
	return Cutter{text}.Cut();
}


std::vector<FilmLine> ReadFilmText(std::string_view file, std::string_view text)
{
	std::size_t row = 0;
	const auto refuse = [&](std::string_view why)
	{ throw std::runtime_error{std::format("Subtitles: {}:{}: {}", file, row, why)}; };
	if (text.size() > kMaxFilmTextBytes)
		refuse(
		    std::format("it is {} bytes, more than the {} it may be", text.size(), kMaxFilmTextBytes));
	if (text.starts_with(kByteOrderMark))
		text.remove_prefix(kByteOrderMark.size());

	const auto next = [&]() -> std::optional<std::string_view>
	{
		if (text.empty())
			return std::nullopt;
		++row;
		const std::size_t end = text.find('\n');
		const std::string_view found = Core::Trim(text.substr(0, end), " \t\r");
		text.remove_prefix(end == std::string_view::npos ? text.size() : end + 1);
		return found;
	};
	std::vector<FilmLine> lines;
	while (const std::optional<std::string_view> number = next())
	{
		if (number->empty())
			continue;
		if (!Core::ParseNumber<std::uint32_t>(*number))
			refuse("a line begins with its number");
		if (lines.size() == kMaxFilmLines)
			refuse(std::format("it has more than the {} lines it may", kMaxFilmLines));
		const std::string_view times = next().value_or("");
		constexpr std::size_t kTimesLetters = 2 * kTimeLetters + kTimeArrow.size();
		const std::optional<double> from = ReadTime(times.substr(0, kTimeLetters));
		const std::optional<double> to =
		    times.size() == kTimesLetters && times.substr(kTimeLetters, kTimeArrow.size()) == kTimeArrow
		        ? ReadTime(times.substr(kTimeLetters + kTimeArrow.size()))
		        : std::nullopt;
		if (!from || !to)
			refuse("a line's times are written 00:01:02,500 --> 00:01:04,000");
		if (*to <= *from)
			refuse("a line ends before it begins");
		std::string words;
		for (std::optional<std::string_view> said = next(); said && !said->empty(); said = next())
			words.append(words.empty() ? "" : "\n").append(*said);
		try
		{
			lines.push_back({*from, *to, CutSubtitle(WithoutMarks(words))});
		}
		catch (const std::runtime_error &error)
		{
			refuse(error.what());
		}
	}
	return lines;
}
} // namespace Jettison::Ui
