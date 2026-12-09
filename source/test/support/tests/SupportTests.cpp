#include <jettison/test/Checks.h>
#include <jettison/test/LogCapture.h>
#include <jettison/test/Scratch.h>

#include <doctest/doctest.h>

#include <filesystem>
#include <stdexcept>
#include <string>
#include <vector>

#include <jettison/core/File.h>
#include <jettison/core/Log.h>

using namespace Jettison;

TEST_CASE("Scratch: a directory of the run's own, written into and removed as it goes")
{
	std::filesystem::path directory;
	{
		const Test::Scratch scratch{"support-tests"};
		directory = scratch.Directory();
		CHECK(std::filesystem::is_directory(directory));
		const std::filesystem::path file = scratch.Put("a/b.txt", "first, and longer");
		CHECK(file == scratch.Path("a/b.txt"));
		scratch.Put("a/b.txt", "second");
		CHECK(Core::ReadTextFile(file) == "second");
		scratch.Remove("a/b.txt");
		CHECK_FALSE(std::filesystem::exists(file));
		scratch.Remove("a/b.txt");
	}
	CHECK_FALSE(std::filesystem::exists(directory));
}


TEST_CASE("LogCapture: a category's records at a severity and above, while it lives")
{
	constexpr Core::Category kKept{"kept"};
	constexpr Core::Category kOther{"other"};
	Core::InitLogging(Core::Severity::Trace);
	{
		const Test::LogCapture all;
		Test::LogCapture warnings{"kept", Core::Severity::Warning};
		Core::Log(Core::Severity::Info, kKept, "below");
		Core::Log(Core::Severity::Warning, kKept, "the disk is full");
		Core::Log(Core::Severity::Error, kOther, "elsewhere");
		CHECK(warnings.Messages() == std::vector<std::string>{"the disk is full"});
		CHECK(warnings.Contains("disk"));
		CHECK_FALSE(warnings.Contains("elsewhere"));
		CHECK(warnings.Records().front().severity == Core::Severity::Warning);
		CHECK(all.Messages().size() == 3);
		warnings.Clear();
		CHECK(warnings.Messages().empty());
	}
	Core::ShutdownLogging();
}


TEST_CASE("Checks: text and lines that hold a part, and a call's refusal or none")
{
	CHECK(Test::Contains("a line of text", "of"));
	CHECK_FALSE(Test::Contains("a line of text", "off"));
	const std::vector<std::string> lines{"one", "two"};
	CHECK(Test::Contains(lines, "wo"));
	CHECK_FALSE(Test::Contains(lines, "three"));

	CHECK(Test::Refusal([] { throw std::runtime_error{"refused"}; }) == "refused");
	CHECK(Test::Refusal([] {}).empty());
	CHECK_THROWS_AS(
	    Test::Refusal<std::invalid_argument>([] { throw std::runtime_error{"on"}; }),
	    std::runtime_error);
}
