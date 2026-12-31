#include <jettison/core/Text.h>

#include <doctest/doctest.h>

#include <cstdint>
#include <limits>
#include <span>
#include <string>
#include <vector>

using namespace Jettison::Core;


TEST_CASE("ParseNumber: the whole text, in range, and a float finite")
{
	CHECK(ParseNumber<int>("42") == 42);
	CHECK(ParseNumber<int>("-7") == -7);
	CHECK(ParseNumber<double>("0.25") == 0.25);
	CHECK(ParseNumber<float>("1e3") == 1000.0f);
	CHECK_FALSE(ParseNumber<int>(""));
	CHECK_FALSE(ParseNumber<int>("+1"));
	CHECK_FALSE(ParseNumber<int>(" 1"));
	CHECK_FALSE(ParseNumber<int>("1x"));
	CHECK_FALSE(ParseNumber<std::uint8_t>("256"));
	CHECK_FALSE(ParseNumber<unsigned>("-1"));
	CHECK_FALSE(ParseNumber<double>("inf"));
	CHECK_FALSE(ParseNumber<double>("nan"));
	CHECK_FALSE(ParseNumber<double>("1e999"));
}


TEST_CASE("FormatShortest: the shortest text that reads back the same")
{
	CHECK(FormatShortest(0.1) == "0.1");
	CHECK(FormatShortest(0.1f) == "0.1");
	CHECK(FormatShortest(1e21) == "1e+21");
	CHECK(FormatShortest(std::numeric_limits<double>::denorm_min()) == "5e-324");
	CHECK(FormatShortest(-std::numeric_limits<double>::min()) == "-2.2250738585072014e-308");
	CHECK(FormatShortest(std::numeric_limits<std::int64_t>::min()) == "-9223372036854775808");
	CHECK(FormatShortest(std::int8_t{-5}) == "-5");
	const double third = 1.0 / 3.0;
	CHECK(ParseNumber<double>(FormatShortest(third)) == third);
}


TEST_CASE("ParseSwitch: true, on and 1, false, off and 0, and nothing else")
{
	for (const std::string_view on : {"true", "on", "1"})
		CHECK(ParseSwitch(on) == true);
	for (const std::string_view off : {"false", "off", "0"})
		CHECK(ParseSwitch(off) == false);
	for (const std::string_view neither : {"", "yes", "True", "ON", "2", " on"})
		CHECK_FALSE(ParseSwitch(neither));
}


TEST_CASE("Trim: the characters given off both ends, and only those")
{
	CHECK(Trim("  a b  ") == "a b");
	CHECK(Trim("   ").empty());
	CHECK(Trim("").empty());
	CHECK(Trim("\ta\t") == "\ta\t");
	CHECK(Trim(" \t\r\na\n", " \t\r\n") == "a");
}


TEST_CASE("ToLowerAscii and ContainsIgnoringCase: ASCII letters only, other bytes as they are")
{
	CHECK(ToLowerAscii("Hack-Regular.TTF") == "hack-regular.ttf");
	CHECK(ToLowerAscii("\xC3\x89t\xC3\xA9") == "\xC3\x89t\xC3\xA9");
	CHECK(ContainsIgnoringCase("NVIDIA GeForce RTX 5060 Ti", "geforce rtx"));
	CHECK(ContainsIgnoringCase("anything", ""));
	CHECK_FALSE(ContainsIgnoringCase("Hack", "mono"));
	CHECK_FALSE(ContainsIgnoringCase("\xC3\x89", "\xC3\xA9"));
}


TEST_CASE("Join: a separator between each two items, or projected items")
{
	const std::vector<std::string> items{"a", "", "c"};
	CHECK(Join(items, ", ") == "a, , c");
	CHECK(Join(std::span<const std::string>{}, ", ").empty());
	CHECK(Join(std::vector<std::string>{"one"}, ", ") == "one");
	CHECK(Join(items, "+", [](const std::string &item) { return "'" + item + "'"; }) == "'a'+''+'c'");
}


TEST_CASE("JsonQuote: quotes and backslashes escaped, control bytes by number, UTF-8 as it is")
{
	CHECK(JsonQuote("") == "\"\"");
	CHECK(JsonQuote("say \"hi\" \\ bye") == R"("say \"hi\" \\ bye")");
	CHECK(JsonQuote("a\nb\x1f") == R"("a\u000ab\u001f")");
	CHECK(JsonQuote("caf\xC3\xA9 \xE6\x97\xA5") == "\"caf\xC3\xA9 \xE6\x97\xA5\"");
}


TEST_CASE("IsUtf8: whole sequences alone")
{
	for (const char *text : {"", "bid", "Grüße", "日本", "\xF0\x9F\x9A\x80"})
		CHECK(IsUtf8(text));
	for (const char *text : {"\xC3", "\xC3(", "a\x80", "\xE6\x97", "\xFF"})
		CHECK_FALSE(IsUtf8(text));
}


TEST_CASE("Utf8SequenceLength: from the lead byte, 0 for a byte no sequence starts with")
{
	CHECK(Utf8SequenceLength('a') == 1);
	CHECK(Utf8SequenceLength(0x7F) == 1);
	CHECK(Utf8SequenceLength(0x80) == 0);
	CHECK(Utf8SequenceLength(0xBF) == 0);
	CHECK(Utf8SequenceLength(0xC3) == 2);
	CHECK(Utf8SequenceLength(0xE3) == 3);
	CHECK(Utf8SequenceLength(0xF0) == 4);
	CHECK(Utf8SequenceLength(0xF8) == 0);
	CHECK(Utf8SequenceLength(0xFF) == 0);
}
