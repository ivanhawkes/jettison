#include <jettison/core/Text.h>

#include <doctest/doctest.h>

#include <cstdint>
#include <limits>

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
