#include <jettison/ui/StringTable.h>

#include <yaml-cpp/yaml.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <stdexcept>
#include <utility>

#include <jettison/core/Bytes.h>
#include <jettison/core/Log.h>
#include <jettison/core/Text.h>
#include <jettison/vfs/FileSystem.h>

namespace Jettison::Ui
{
namespace
{
constexpr Core::Category kStrings{"strings"};
constexpr int kFormatVersion = 1;
constexpr std::string_view kExtension = ".yaml";
constexpr std::array<std::string_view, 6> kCategories{"zero", "one", "two", "few", "many", "other"};

// The forms a table with no numbers.* keys reads in: English's separators, ISO 8601's date and time.
constexpr std::string_view kThousands = ",";
constexpr std::string_view kDecimal = ".";
constexpr std::string_view kIsoDate = "{0}-{1:02}-{2:02}";
constexpr std::string_view kIsoTime = "{0:02}:{1:02}";
constexpr std::string_view kTwelveHourClock = "12";

// Digits grouped in threes, the thousands; the lakh's grouping of Indian languages is not read.
constexpr std::ptrdiff_t kGroupDigits = 3;


// The first Count arguments, as std::vformat takes them: the store make_format_args returns refers
// to them, so it lives only as long as the call.
template <std::size_t... Index>
std::string Spread(
    std::string_view text, std::span<const std::string> arguments,
    std::index_sequence<Index...> /*indices*/)
{
	return std::vformat(text, std::make_format_args(arguments[Index]...));
}


template <std::size_t Count>
std::string FormatFirst(std::string_view text, std::span<const std::string> arguments)
{
	return Spread(text, arguments, std::make_index_sequence<Count>{});
}

// A text and where it was read, for the messages that name it.
struct Entry
{
	std::string text;
	std::string file;
};
using EntryMap = std::map<std::string, Entry, std::less<>>;

// What a text refers to: the arguments by position and the data expressions it names.
struct References
{
	std::set<unsigned> arguments;
	std::set<std::string, std::less<>> expressions;
};


// The braces of a text as std::format and RmlUi read them: {0} or {0:spec} an argument, {{ and }} a
// data expression between them, and }} alone a brace. Nothing, for a brace that is none of these.
std::optional<References> FindReferences(std::string_view text)
{
	References references;
	for (std::size_t at = 0; at < text.size(); ++at)
	{
		if (text[at] == '{')
		{
			if (at + 1 < text.size() && text[at + 1] == '{')
			{
				const std::size_t end = text.find("}}", at + 2);
				if (end == std::string_view::npos)
					return std::nullopt;
				references.expressions.emplace(Core::Trim(text.substr(at + 2, end - at - 2)));
				at = end + 1;
				continue;
			}
			std::size_t cursor = at + 1;

			// An index past the arguments a text formats names none, and is refused before its digits
			// could wrap round to one that does.
			unsigned index = 0;
			while (cursor < text.size() && text[cursor] >= '0' && text[cursor] <= '9')
			{
				index = index * 10 + static_cast<unsigned>(text[cursor++] - '0');
				if (index >= StringTable::kMaxArguments)
					return std::nullopt;
			}
			if (cursor == at + 1)
				return std::nullopt;
			const std::size_t end = text.find('}', cursor);
			if (end == std::string_view::npos || (text[cursor] != '}' && text[cursor] != ':'))
				return std::nullopt;
			references.arguments.insert(index);
			at = end;
		}
		else if (text[at] == '}')
		{
			if (at + 1 >= text.size() || text[at + 1] != '}')
				return std::nullopt;
			++at;
		}
	}
	return references;
}


// The digits of a whole number with the separator between each group of them, from the right.
std::string Grouped(std::string digits, std::string_view separator)
{
	const auto size = static_cast<std::ptrdiff_t>(digits.size());
	for (std::ptrdiff_t at = size - kGroupDigits; at > 0; at -= kGroupDigits)
		digits.insert(static_cast<std::size_t>(at), separator);
	return digits;
}


// A language tag's primary subtag: "pt" of "pt-BR".
std::string_view PrimaryLanguage(std::string_view tag)
{
	return tag.substr(0, tag.find('-'));
}


bool IsLanguageTag(std::string_view tag)
{
	// A primary language of two or three letters, then subtags of letters and digits: "de", "pt-BR".
	std::size_t at = 0;
	while (at < tag.size() && tag[at] >= 'a' && tag[at] <= 'z')
		++at;
	if (at < 2 || at > 3)
		return false;
	while (at < tag.size())
	{
		if (tag[at++] != '-')
			return false;
		const std::size_t start = at;
		while (at < tag.size() && std::isalnum(static_cast<unsigned char>(tag[at])) != 0)
			++at;
		if (at - start < 2 || at - start > 8)
			return false;
	}
	return true;
}


std::runtime_error FileError(std::string_view file, const YAML::Mark &mark, std::string_view message)
{
	return std::runtime_error{std::format(
	    "Strings: {}{}: {}", file, mark.is_null() ? "" : ":" + std::to_string(mark.line + 1), message)};
}


void Flatten(const YAML::Node &node, const std::string &prefix, const std::string &file, EntryMap &into)
{
	for (const auto &pair : node)
	{
		const auto name = pair.first.as<std::string>();

		// The root's version is the file's, not a text.
		if (prefix.empty() && name == "version")
			continue;
		std::string key = prefix;
		key.append(prefix.empty() ? "" : ".").append(name);
		const YAML::Node &value = pair.second;
		if (value.IsMap())
			Flatten(value, key, file, into);
		else if (value.IsScalar())
			into.insert_or_assign(key, Entry{value.as<std::string>(), file});
		else
			throw FileError(
			    file, value.Mark(), std::format("'{}' is neither a text nor a mapping of them", key));
	}
}


// One file of a language, every mount's merged into the one below it, key by key.
EntryMap ReadFile(const Vfs::FileSystem &files, const std::string &path)
{
	EntryMap entries;
	for (const Vfs::Layer &layer : files.ReadLayers(path))
	{
		const std::string file = std::format("{}:{}", files.Mounts()[layer.mount].name, path);
		YAML::Node root;
		try
		{
			root = YAML::Load(std::string{Core::AsText(layer.bytes)});
		}
		catch (const YAML::Exception &error)
		{
			throw FileError(file, error.mark, error.msg);
		}
		if (!root.IsMap())
			throw FileError(file, root.Mark(), "a table is a mapping, with its version");
		const YAML::Node version = root["version"];
		if (!version || !version.IsScalar() ||
		    version.as<std::string>() != std::to_string(kFormatVersion))
			throw FileError(file, root.Mark(), std::format("a table is of version {}", kFormatVersion));
		const std::size_t before = entries.size();
		EntryMap layerEntries;
		Flatten(root, {}, file, layerEntries);
		std::size_t changed = 0;
		for (auto &[key, entry] : layerEntries)
		{
			changed += entries.contains(key) ? 1 : 0;
			entries.insert_or_assign(key, std::move(entry));
		}
		if (before != 0)
			Core::Log(
			    Core::Severity::Info, kStrings, "{} changes {} and adds {} string(s)", file, changed,
			    entries.size() - before);
	}
	return entries;
}


EntryMap ReadLanguage(const Vfs::FileSystem &files, std::string_view language)
{
	EntryMap entries;
	const std::string directory = std::format("{}/{}", StringTable::kDirectory, language);
	for (const std::string &path : files.Enumerate(directory))
	{
		if (!path.ends_with(kExtension))
			continue;
		for (auto &[key, entry] : ReadFile(files, path))
		{
			const auto found = entries.find(key);
			if (found != entries.end())
				throw std::runtime_error{std::format(
				    "Strings: '{}' is in both {} and {}", key, found->second.file, entry.file)};
			entries.emplace(key, std::move(entry));
		}
	}
	return entries;
}


// The base's text a translation of the key is held to: the key's, or for a plural form the base
// does not use (Russian's "few", where English has "one" and "other") the base's "other".
const Entry *BaseFor(const EntryMap &base, std::string_view key)
{
	if (const auto found = base.find(key); found != base.end())
		return &found->second;
	const std::size_t dot = key.rfind('.');
	if (dot == std::string_view::npos ||
	    std::ranges::find(kCategories, key.substr(dot + 1)) == kCategories.end())
		return nullptr;
	const auto other = base.find(std::string{key.substr(0, dot)} + ".other");
	return other != base.end() ? &other->second : nullptr;
}


bool Within(const References &translation, const References &base)
{
	return std::ranges::includes(base.arguments, translation.arguments) &&
	       std::ranges::includes(base.expressions, translation.expressions);
}
} // namespace


std::optional<std::string> StringTable::LanguageOfLocale(
    std::string_view locale, std::span<const std::string> languages)
{
	// The codeset and the modifier say nothing of the language: pt_BR.UTF-8@euro is pt_BR's.
	locale = locale.substr(0, locale.find_first_of(".@"));
	if (locale.empty() || locale == "C" || locale == "POSIX")
		return std::nullopt;
	std::string tag{locale};
	std::ranges::replace(tag, '_', '-');
	const std::string primary{PrimaryLanguage(tag)};
	for (const std::string &wanted : {tag, primary})
		if (std::ranges::find(languages, wanted) != languages.end())
			return wanted;
	return std::nullopt;
}


std::map<std::string, std::string, std::less<>> StringTable::Entries(
    const Vfs::FileSystem &files, std::string_view language)
{
	std::map<std::string, std::string, std::less<>> texts;
	for (auto &[key, entry] : ReadLanguage(files, language))
		texts.emplace(key, std::move(entry.text));
	return texts;
}


void StringTable::Load(const Vfs::FileSystem &files, std::string_view language)
{
	if (!IsLanguageTag(language))
		throw std::runtime_error{
		    std::format("Strings: '{}' is not a language, as \"de\" or \"pt-BR\" is", language)};

	EntryMap base = ReadLanguage(files, kBaseLanguage);

	// A build that shipped without its tables would otherwise show every key as itself.
	if (base.empty())
		throw std::runtime_error{std::format(
		    "Strings: there are no tables for the base language under {}/{}/", kDirectory,
		    kBaseLanguage)};
	for (const auto &[key, entry] : base)
		if (!FindReferences(entry.text))
			throw std::runtime_error{std::format(
			    "Strings: {} has '{}' with a brace that is not an argument or a data expression",
			    entry.file, key)};

	std::vector<std::string> chain;
	const std::string_view primary = PrimaryLanguage(language);
	if (primary != kBaseLanguage)
		chain.emplace_back(primary);
	if (language != primary)
		chain.emplace_back(language);

	std::map<std::string, std::string, std::less<>> texts;
	for (auto &[key, entry] : base)
		texts.emplace(key, entry.text);
	std::size_t problems = 0;
	std::set<std::string, std::less<>> translated;
	bool any = chain.empty();
	for (const std::string &level : chain)
	{
		EntryMap entries = ReadLanguage(files, level);
		any = any || !entries.empty();
		for (auto &[key, entry] : entries)
		{
			const Entry *pBase = BaseFor(base, key);
			const std::optional<References> references = FindReferences(entry.text);
			std::string_view refusal;
			if (!pBase)
				refusal = "is a key the base language does not have";
			else if (!references)
				refusal = "has a brace that is not an argument or a data expression";
			else if (!Within(*references, *FindReferences(pBase->text)))
				refusal = "names an argument or a data expression its base text does not";
			if (!refusal.empty())
			{
				Core::Log(
				    Core::Severity::Warning, kStrings, "{}: '{}' {}, and is not read", entry.file, key,
				    refusal);
				++problems;
				continue;
			}
			if (base.contains(key))
				translated.insert(key);
			texts.insert_or_assign(key, std::move(entry.text));
		}
	}

	m_language = std::string{language};
	m_texts = std::move(texts);
	m_missing.clear();
	m_problems = problems;
	if (!any)
		Core::Log(
		    Core::Severity::Warning, kStrings, "There are no tables for '{}': the text is {}'s",
		    language, kBaseLanguage);
	else
		Core::Log(
		    Core::Severity::Info, kStrings, "{} string(s) in '{}'{}", m_texts.size(), m_language,
		    chain.empty()
		        ? std::string{}
		        : std::format(", {} of them translated from '{}'", translated.size(), kBaseLanguage));
}


std::vector<std::string> StringTable::Languages(const Vfs::FileSystem &files)
{
	std::set<std::string, std::less<>> languages;
	for (const std::string &path : files.Enumerate(kDirectory))
	{
		const std::string_view rest = std::string_view{path}.substr(kDirectory.size() + 1);
		const std::size_t slash = rest.find('/');
		if (slash != std::string_view::npos && rest.substr(slash).ends_with(kExtension))
			languages.emplace(rest.substr(0, slash));
	}
	return {languages.begin(), languages.end()};
}


std::optional<std::string_view> StringTable::Find(std::string_view key) const
{
	const auto found = m_texts.find(key);
	if (found == m_texts.end())
		return std::nullopt;
	return found->second;
}


std::string_view StringTable::Text(std::string_view key) const
{
	if (const auto found = m_texts.find(key); found != m_texts.end())
		return found->second;
	if (m_missing.emplace(key).second)
	{
		++m_problems;
		Core::Log(Core::Severity::Warning, kStrings, "No table has the string '{}'", key);
	}
	return *m_missing.find(key);
}


std::string_view StringTable::PluralText(std::string_view key, std::int64_t count) const
{
	const std::string form = std::format("{}.{}", key, PluralCategory(m_language, count));
	if (const auto found = m_texts.find(form); found != m_texts.end())
		return found->second;
	return Text(std::format("{}.other", key));
}


std::string StringTable::FormatText(
    std::string_view key, std::string_view text, std::format_args arguments) const
{
	try
	{
		return std::vformat(text, arguments);
	}
	catch (const std::format_error &error)
	{
		return Unformatted(key, text, error);
	}
}


std::string StringTable::Unformatted(
    std::string_view key, std::string_view text, const std::format_error &error) const
{
	if (m_missing.emplace(std::format("{} (format)", key)).second)
	{
		++m_problems;
		Core::Log(
		    Core::Severity::Warning, kStrings, "The string '{}' does not format its arguments: {}", key,
		    error.what());
	}
	return std::string{text};
}


std::string StringTable::FormatArguments(
    std::string_view key, std::span<const std::string> arguments) const
{
	return FormatSpan(key, Text(key), arguments);
}


std::string StringTable::PluralArguments(
    std::string_view key, std::int64_t count, std::span<const std::string> arguments) const
{
	return FormatSpan(key, PluralText(key, count), arguments);
}


std::string StringTable::FormatSpan(
    std::string_view key, std::string_view text, std::span<const std::string> arguments) const
{
	if (arguments.size() > kMaxArguments)
	{
		if (m_missing.emplace(std::format("{} (arguments)", key)).second)
		{
			++m_problems;
			Core::Log(
			    Core::Severity::Warning, kStrings, "The string '{}' is given {} arguments, past {}",
			    key, arguments.size(), kMaxArguments);
		}
		arguments = arguments.first(kMaxArguments);
	}
	using Formatter = std::string (*)(std::string_view, std::span<const std::string>);
	static constexpr std::array<Formatter, kMaxArguments + 1> kFormatters{
	    FormatFirst<0>, FormatFirst<1>, FormatFirst<2>, FormatFirst<3>, FormatFirst<4>,
	    FormatFirst<5>, FormatFirst<6>, FormatFirst<7>, FormatFirst<8>};
	try
	{
		return kFormatters[arguments.size()](text, arguments);
	}
	catch (const std::format_error &error)
	{
		return Unformatted(key, text, error);
	}
}


std::string StringTable::Number(std::int64_t value) const
{
	const std::uint64_t magnitude =
	    value < 0 ? 0 - static_cast<std::uint64_t>(value) : static_cast<std::uint64_t>(value);
	const std::string digits =
	    Grouped(std::to_string(magnitude), Find("numbers.thousands").value_or(kThousands));
	return value < 0 ? "-" + digits : digits;
}


std::string StringTable::Decimal(double value, unsigned digits) const
{
	const std::string text = std::format("{:.{}f}", std::abs(value), digits);
	const std::size_t point = text.find('.');
	std::string result = Grouped(text.substr(0, point), Find("numbers.thousands").value_or(kThousands));
	if (point != std::string::npos)
		result.append(Find("numbers.decimal").value_or(kDecimal)).append(text.substr(point + 1));

	// What rounds to nothing is not negative: -0.001 to two digits is 0.00.
	const bool negative = std::signbit(value) && text.find_first_not_of("0.") != std::string::npos;
	return negative ? "-" + result : result;
}


std::string StringTable::Date(std::chrono::year_month_day date) const
{
	const int year{date.year()};
	const unsigned month{date.month()};
	const unsigned day{date.day()};
	return FormatText(
	    "numbers.date", Find("numbers.date").value_or(kIsoDate),
	    std::make_format_args(year, month, day));
}


std::string StringTable::Time(std::chrono::minutes timeOfDay) const
{
	const std::chrono::hh_mm_ss clock{timeOfDay - std::chrono::floor<std::chrono::days>(timeOfDay)};
	const bool twelveHour = Find("numbers.clock") == kTwelveHourClock;
	const auto hour = (twelveHour ? std::chrono::make12(clock.hours()) : clock.hours()).count();
	const auto minute = clock.minutes().count();
	const std::string_view period =
	    twelveHour ? Find(std::chrono::is_pm(clock.hours()) ? "numbers.pm" : "numbers.am").value_or("")
	               : "";
	return FormatText(
	    "numbers.time", Find("numbers.time").value_or(kIsoTime),
	    std::make_format_args(hour, minute, period));
}


std::string StringTable::Translate(std::string_view text, int &replaced) const
{
	replaced = 0;
	std::string result;
	std::size_t at = 0;
	while (at < text.size())
	{
		const std::size_t open = text.find("[[", at);
		const std::size_t close = open == std::string_view::npos ? open : text.find("]]", open + 2);
		if (close == std::string_view::npos)
			break;
		const std::string_view key = text.substr(open + 2, close - open - 2);
		const bool isKey =
		    !key.empty() && std::ranges::all_of(
		                        key,
		                        [](char c)
		                        {
			                        return std::isalnum(static_cast<unsigned char>(c)) != 0 ||
			                               c == '.' || c == '_' || c == '-';
		                        });
		result.append(text.substr(at, open - at));
		if (isKey)
		{
			result.append(Text(key));
			++replaced;
		}
		else
			result.append(text.substr(open, close + 2 - open));
		at = close + 2;
	}
	result.append(text.substr(std::min(at, text.size())));
	return result;
}


std::string_view StringTable::PluralCategory(std::string_view language, std::int64_t count)
{
	// The CLDR's rules for whole numbers, for the languages a game is most often translated into;
	// every other language has English's.
	const std::string_view primary = PrimaryLanguage(language);
	const std::uint64_t n =
	    count < 0 ? 0 - static_cast<std::uint64_t>(count) : static_cast<std::uint64_t>(count);
	const std::uint64_t ten = n % 10;
	const std::uint64_t hundred = n % 100;
	const bool fewEnding = ten >= 2 && ten <= 4 && (hundred < 12 || hundred > 14);
	constexpr std::array<std::string_view, 8> kNone{"ja", "zh", "ko", "vi", "th", "id", "ms", "tr"};
	if (std::ranges::find(kNone, primary) != kNone.end())
		return "other";
	if (primary == "fr" || (primary == "pt" && language != "pt-PT"))
		return n <= 1 ? "one" : "other";
	if (primary == "ru" || primary == "uk" || primary == "be")
		return ten == 1 && hundred != 11 ? "one" : fewEnding ? "few" : "many";
	if (primary == "pl")
		return n == 1 ? "one" : fewEnding ? "few" : "many";
	if (primary == "cs" || primary == "sk")
		return n == 1 ? "one" : n >= 2 && n <= 4 ? "few" : "other";
	return n == 1 ? "one" : "other";
}
} // namespace Jettison::Ui
