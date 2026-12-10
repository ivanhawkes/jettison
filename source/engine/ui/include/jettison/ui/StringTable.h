#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <format>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace Jettison::Vfs
{
class FileSystem;
}

namespace Jettison::Ui
{
// The text a player reads, in their language (docs/ui.md, "String tables"): string tables
// read through the VFS, a key to a text, which documents name as [[market.buy]] and the game's code
// formats with Format and Plural. Developer text - the log, the console, the dev tools - stays in
// English and does not come through here.
//
// A language's tables are every file under strings/<language>/, YAML, a version and a mapping:
//
//   version: 1
//   market:
//     buy: Buy
//     crossing:
//       one: "; {0} crate crossing the deck"
//       other: "; {0} crates crossing the deck"
//
// nested mappings joined into keys by dots: "market.buy", "market.crossing.one". The same file in
// several mounts is merged key by key, the bottom mount's first, so a mod changes the strings it
// names and keeps the rest; a mod's new file adds strings, and a mod's new directory a language. A
// key two files of one language both define is refused, as a mistake that would otherwise depend on
// the files' order.
//
// A language is the base, English ("en"), which every key has; a language such as "pt-BR" is read
// over its primary language, "pt", which is read over the base, so a key a translation lacks reads
// the base's text. A key no table has reads as the key itself, and counts as a problem, which the
// smoke test holds at none.
//
// A text formats its arguments as std::format does, by position, {0} and {1:>8}, so a translation
// can put them in its own order; a document's text may hold RmlUi's data expressions, {{screen.used}},
// and markup, both of which RmlUi reads after the text replaces the key. A translation that names an
// argument or a data expression its base text does not is refused as it is read, and the base's
// text stands, so a document never reads what the screen does not bind. A translation whose format does
// not suit the arguments a call gives (a {0:d} given a name) reads the text below it, logged, so a
// player never sees a pattern for a text; the date and time forms, whose arguments are known, are
// checked as they are read.
class StringTable
{
  public:
	static constexpr std::string_view kBaseLanguage = "en";
	static constexpr std::string_view kDirectory = "strings";

	// Reads the language's tables over the base's, replacing what the table held. Throws
	// std::runtime_error naming the file, its mount and the line for a file that is not a table,
	// for a language that is not a language tag ("de", "pt-BR"), and when the base has no tables.
	// A language with no tables of its own reads as the base, and is logged.
	void Load(const Vfs::FileSystem &files, std::string_view language);

	const std::string &Language() const
	{
		return m_language;
	}

	// The languages with tables under strings/, sorted.
	static std::vector<std::string> Languages(const Vfs::FileSystem &files);

	// Of the languages given, the one a POSIX locale names (pt_BR.UTF-8): its region's where there is
	// one, else its language's, as pt-BR then pt. None for the C locale, or for one none is.
	static std::optional<std::string> LanguageOfLocale(
	    std::string_view locale, std::span<const std::string> languages);

	// The language's own texts by key, as Load reads its tables, with no other language's beneath
	// them and no translation checked against the base: for a check of the tables themselves, as a
	// game's that every language has every key. Throws as Load does for a file that is not a table.
	static std::map<std::string, std::string, std::less<>> Entries(
	    const Vfs::FileSystem &files, std::string_view language);

	// The key's text, or nothing, without counting it missing: for text that falls back to the
	// game's data, as a good's name falls back to its definition's.
	std::optional<std::string_view> Find(std::string_view key) const;

	// The key's text, or the key, counted and logged once, when no table has it.
	std::string_view Text(std::string_view key) const;

	// The key's text with the arguments formatted into it. A translation whose format does not suit
	// the arguments (a {0:d} given a name) is logged once and the language below it is tried, down to
	// the base; a text none of them formats is read unformatted.
	template <typename... Args> std::string Format(std::string_view key, const Args &...args) const
	{
		return FormatText(key, Candidates(key, std::nullopt), std::make_format_args(args...));
	}

	// The form of the key for the count, key.one or key.few, as the plural rule of the language whose
	// table has the key says for a whole number (the CLDR's), or that table's key.other when it has no
	// such form, so a translation that lacks the key reads the base's form for the base's rule; the
	// count is {0} and the arguments follow it.
	template <typename... Args>
	std::string Plural(std::string_view key, std::int64_t count, const Args &...args) const
	{
		return FormatText(key, Candidates(key, count), std::make_format_args(count, args...));
	}

	// Format and Plural for arguments known only as the game runs, each already words, as a
	// reason's are: at most kMaxArguments, past which the rest are left out and the call counted as
	// a problem. Plural's count chooses the form and is not itself an argument.
	static constexpr std::size_t kMaxArguments = 8;

	std::string FormatArguments(std::string_view key, std::span<const std::string> arguments) const;

	std::string PluralArguments(
	    std::string_view key, std::int64_t count, std::span<const std::string> arguments) const;

	// A whole number as the language writes it, its thousands grouped by the table's
	// numbers.thousands: 1,250,000 in English, 1.250.000 in German. What a document's
	// {{value | thousands}} shows.
	std::string Number(std::int64_t value) const;

	// A number with a fraction as the language writes it, rounded to the digits asked for after the
	// table's numbers.decimal, its whole part grouped as Number's: 1,250.50 in English, 1.250,50 in
	// German. What a document's {{value | decimal(2)}} shows. The digits are std::format's, so a
	// machine's locale never changes them.
	std::string Decimal(double value, unsigned digits) const;

	// A date as the table's numbers.date writes it, the year {0}, the month {1} and the day {2}:
	// 11/27/2026 in English, 27.11.2026 in German. What {{days | date}} shows, for a count of days
	// since 1970-01-01. A table with no numbers.date writes 2026-11-27.
	std::string Date(std::chrono::year_month_day date) const;

	// A time of day as the table's numbers.time writes it: the hour {0} on the clock numbers.clock
	// counts, "12" or "24", the minute {1}, and on a 12-hour clock numbers.am or numbers.pm {2}:
	// 3:05 PM in English, 15:05 in German. What {{minutes | time}} shows, for minutes since
	// midnight; a time past a day is taken within its day. A table with no numbers.time writes 15:05.
	std::string Time(std::chrono::minutes timeOfDay) const;

	// Each [[key]] in the text replaced with the key's text, as RmlUi asks of a document's text;
	// returns how many were.
	std::string Translate(std::string_view text, int &replaced) const;

	std::size_t Count() const
	{
		return m_count;
	}

	// Keys asked for that no table has, and translations refused.
	std::size_t Problems() const
	{
		return m_problems;
	}

	// The CLDR plural category of a whole number in the language: "zero", "one", "two", "few", "many"
	// or "other".
	static std::string_view PluralCategory(std::string_view language, std::int64_t count);

  private:
	// A language's texts: the regional, the primary and the base, each read on its own, so a text
	// that fails to format or a plural form a translation lacks falls back to the one below it.
	struct Level
	{
		std::string language;
		std::map<std::string, std::string, std::less<>> texts;
	};

	// The key's texts, the most specific language's first and the base's last; a plural's form is
	// chosen by each level's own rule. Then the fallback, when there is one, or with none the key's
	// missing text, counted once, when no level has it.
	std::vector<std::string_view> Candidates(
	    std::string_view key, std::optional<std::int64_t> count,
	    std::optional<std::string_view> fallback = std::nullopt) const;

	std::string FormatText(
	    std::string_view key, std::span<const std::string_view> texts,
	    std::format_args arguments) const;

	std::string FormatSpan(
	    std::string_view key, std::span<const std::string_view> texts,
	    std::span<const std::string> arguments) const;

	// The first of the texts the call formats, each that fails logged and counted once a key, and
	// the first as it is when none does.
	template <typename Call>
	std::string FirstFormatted(
	    std::string_view key, std::span<const std::string_view> texts, Call &&format) const;

	std::string m_language{kBaseLanguage};
	std::vector<Level> m_levels;
	std::size_t m_count{0};
	mutable std::set<std::string, std::less<>> m_missing;
	mutable std::size_t m_problems{0};
};
} // namespace Jettison::Ui
