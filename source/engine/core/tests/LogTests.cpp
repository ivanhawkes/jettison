#include <jettison/core/Log.h>

#include <doctest/doctest.h>

#include <array>
#include <chrono>
#include <fcntl.h>
#include <filesystem>
#include <format>
#include <stdexcept>
#include <string>
#include <string_view>
#include <sys/ioctl.h>
#include <thread>
#include <unistd.h>
#include <vector>

#include <jettison/core/File.h>
#include <jettison/test/LogCapture.h>

using namespace Jettison::Core;

namespace
{
constexpr Category kTestLog{"test"};

// Counts the times it is formatted, to show a dropped message is never formatted.
struct CountsFormats
{
	int *count;
};
} // namespace

template <> struct std::formatter<CountsFormats> : std::formatter<int>
{
	auto format(const CountsFormats &value, std::format_context &context) const
	{
		return std::formatter<int>::format(++*value.count, context);
	}
};

namespace
{
std::filesystem::path TemporaryPath(const std::string &name)
{
	return std::filesystem::temp_directory_path() /
	       ("jettison-core-tests-" + std::to_string(getpid())) / name;
}
} // namespace


TEST_CASE("Log: formats its arguments and reports the caller's location")
{
	InitLogging(Severity::Trace);
	const Jettison::Test::LogCapture capture;
	const unsigned line = __LINE__ + 1;
	Log(Severity::Info, kTestLog, "swapchain {}x{}", 640, 480);

	REQUIRE(capture.Records().size() == 1);
	const Jettison::Test::CapturedRecord record = capture.Records().front();
	CHECK(record.severity == Severity::Info);
	CHECK(record.category == "test");
	CHECK(record.message == "swapchain 640x480");
	CHECK(record.line == line);
	CHECK(record.function.find("DOCTEST_ANON_FUNC") != std::string::npos);
	ShutdownLogging();
}


TEST_CASE("Log: messages below the minimum are dropped before they are formatted")
{
	InitLogging(Severity::Warning);
	const Jettison::Test::LogCapture capture;
	CHECK_FALSE(IsLogEnabled(Severity::Info, kTestLog));
	CHECK(IsLogEnabled(Severity::Error, kTestLog));

	int formatted = 0;
	Log(Severity::Info, kTestLog, "{}", CountsFormats{&formatted});
	CHECK(capture.Records().empty());
	CHECK(formatted == 0);

	Log(Severity::Warning, kTestLog, "kept {}", CountsFormats{&formatted});
	Log(Severity::Fatal, kTestLog, "kept too");
	CHECK(capture.Records().size() == 2);
	CHECK(formatted == 1);
	ShutdownLogging();
}


TEST_CASE("Log: the defaults before InitLogging and after ShutdownLogging are Info and above")
{
	ShutdownLogging();
	CHECK_FALSE(IsLogEnabled(Severity::Debug, kTestLog));
	CHECK(IsLogEnabled(Severity::Info, kTestLog));
	ShutdownLogging(); // Twice is safe.
}


TEST_CASE("Log: a category's own minimum stands over the general one, until it is given back")
{
	constexpr Category kOther{"other"};
	SetLogLevel("test", Severity::Debug);
	InitLogging(Severity::Info); // Which leaves the category's.
	const Jettison::Test::LogCapture capture;
	CHECK(IsLogEnabled(Severity::Debug, kTestLog));
	CHECK_FALSE(IsLogEnabled(Severity::Debug, kOther));
	Log(Severity::Debug, kTestLog, "heard");
	Log(Severity::Debug, kOther, "not heard");
	LogMessage(Severity::Debug, kOther, "nor this", std::source_location::current());

	// Above the general one too.
	SetLogLevel("other", Severity::Error);
	Log(Severity::Warning, kOther, "not heard");
	CHECK(DescribeLogLevels() == "info, test=debug, other=error");

	ResetLogLevel("test");
	Log(Severity::Debug, kTestLog, "not heard");
	CHECK(capture.Messages() == std::vector<std::string>{"heard"});
	ShutdownLogging();
	CHECK(DescribeLogLevels() == "info");
}


TEST_CASE("Log: levels are read from text, and a name that is none is refused with those there are")
{
	const std::vector<LogLevel> levels = ParseLogLevels("warning, resource=debug , render = trace");
	REQUIRE(levels.size() == 3);
	CHECK(levels[0].category.empty());
	CHECK(levels[0].minimum == Severity::Warning);
	CHECK(levels[1].category == "resource");
	CHECK(levels[1].minimum == Severity::Debug);
	CHECK(levels[2].category == "render");
	CHECK(levels[2].minimum == Severity::Trace);
	CHECK(ParseLogLevels("").empty());
	CHECK(ParseLogLevels(kSeverityNames).size() == 6);
	for (const std::string_view bad : {"loud", "resource=loud", "resource=", "=debug", "Debug"})
	{
		CAPTURE(bad);
		CHECK_THROWS_AS(ParseLogLevels(bad), std::invalid_argument);
	}
	CHECK_THROWS_WITH(ParseLogLevels("loud"), doctest::Contains(std::string{kSeverityNames}.c_str()));
}


TEST_CASE("Log: a removed callback hears nothing more")
{
	InitLogging(Severity::Trace);
	std::vector<std::string> heard;
	const auto id =
	    AddLogCallback([&heard](const LogRecord &record) { heard.emplace_back(record.message); });
	Log(Severity::Debug, kTestLog, "one");
	RemoveLogCallback(id);
	Log(Severity::Debug, kTestLog, "two");
	CHECK(heard == std::vector<std::string>{"one"});
	ShutdownLogging();
}


TEST_CASE("Log: the file sink writes the date, severity, category and source location")
{
	const auto path = TemporaryPath("log/engine.log");
	std::filesystem::remove_all(path.parent_path());
	InitLogging(Severity::Debug, path);
	Log(Severity::Warning, kTestLog, "dock {} refused", 7);
	Log(Severity::Fatal, kTestLog, "the word the engine uses");
	ShutdownLogging();

	const std::string contents = ReadTextFile(path);
	CHECK(contents.find("[warning] [test] dock 7 refused (LogTests.cpp:") != std::string::npos);
	CHECK(contents.find("[fatal] [test] the word the engine uses") != std::string::npos);
	CHECK(contents.starts_with("[20"));
	std::filesystem::remove_all(path.parent_path().parent_path());
}


TEST_CASE("Log: a file that cannot be opened throws, and the sinks before it keep working")
{
	InitLogging(Severity::Trace);
	const Jettison::Test::LogCapture capture;
	CHECK_THROWS(InitLogging(Severity::Trace, "/proc/jettison/cannot/exist.log"));
	Log(Severity::Debug, kTestLog, "still heard");
	CHECK(capture.Records().size() == 1);
	ShutdownLogging();
}


TEST_CASE("Log: a file that stops taking writes is dropped and said once, and nothing is thrown")
{
	InitLogging(Severity::Trace, "/dev/full");
	const Jettison::Test::LogCapture capture;
	CHECK_NOTHROW(Log(Severity::Error, kTestLog, "the disk is full"));
	CHECK_NOTHROW(Log(Severity::Error, kTestLog, "and still is"));
	REQUIRE(capture.Records().size() == 3);
	CHECK(capture.Records()[0].message == "the disk is full");
	CHECK(capture.Records()[1].severity == Severity::Warning);
	CHECK(capture.Records()[1].message.starts_with("the log file stopped taking writes: "));
	CHECK(capture.Records()[2].message == "and still is");
	CHECK(LogTail().find("the disk is full") != std::string::npos);
	ShutdownLogging();
}


TEST_CASE("Log: a file dropped before shutdown is said once, not again as it closes")
{
	InitLogging(Severity::Trace, "/dev/full");
	const Jettison::Test::LogCapture capture;
	Log(Severity::Info, kTestLog, "a line");
	ShutdownLogging();
	REQUIRE(capture.Records().size() == 2);
	CHECK(capture.Records()[1].message.starts_with("the log file stopped taking writes: "));
	CHECK(LogTail().find("the log file stopped taking writes: ") != std::string::npos);
	Log(Severity::Error, kTestLog, "on stderr alone");
	CHECK(capture.Records().size() == 3);
}


TEST_CASE("Log: a file whose flush fails is dropped, said once, and a new file takes over")
{
	InitLogging(Severity::Trace, "/dev/full");
	const Jettison::Test::LogCapture capture;
	Log(Severity::Info, kTestLog, "a line");
	FlushLogging();
	REQUIRE(capture.Records().size() == 2);
	CHECK(capture.Records()[1].message.starts_with("the log file stopped taking writes: "));
	Log(Severity::Error, kTestLog, "on stderr alone");
	CHECK(capture.Records().size() == 3);

	// Retiring a file that failed does not keep its replacement out, and its failure was said at its
	// own line, before the replacement was there.
	InitLogging(Severity::Trace, "/dev/full");
	Log(Severity::Info, kTestLog, "a line of its own");
	CHECK(capture.Records().size() == 5);
	const auto path = TemporaryPath("log/replacement.log");
	CHECK_NOTHROW(InitLogging(Severity::Debug, path));
	Log(Severity::Error, kTestLog, "in the new file");
	CHECK(ReadTextFile(path).find("in the new file") != std::string::npos);
	CHECK(ReadTextFile(path).find("the log file stopped taking writes: ") == std::string::npos);
	ShutdownLogging();
	std::filesystem::remove_all(path.parent_path().parent_path());
}


TEST_CASE("Log: logging begun again on the same file leaves none of the last run's lines in it")
{
	const auto path = TemporaryPath("log/again.log");
	InitLogging(Severity::Debug, path);
	Log(Severity::Info, kTestLog, "the first run");
	InitLogging(Severity::Debug, path);
	Log(Severity::Info, kTestLog, "the second run");
	ShutdownLogging();

	const std::string contents = ReadTextFile(path);
	CHECK(contents.find("the first run") == std::string::npos);
	CHECK(contents.find("the second run") != std::string::npos);
	std::filesystem::remove_all(path.parent_path().parent_path());
}


TEST_CASE("Log: a callback that throws costs the others nothing")
{
	InitLogging(Severity::Trace);
	const auto throwing =
	    AddLogCallback([](const LogRecord &) { throw std::runtime_error{"a callback"}; });
	const Jettison::Test::LogCapture capture;
	CHECK_NOTHROW(Log(Severity::Info, kTestLog, "heard"));
	CHECK(capture.Records().size() == 1);
	RemoveLogCallback(throwing);
	ShutdownLogging();
}


TEST_CASE("Log: a line is in the file as soon as it is logged, so a process that is killed leaves it")
{
	const auto path = TemporaryPath("log/flushed.log");
	InitLogging(Severity::Debug, path);
	Log(Severity::Debug, kTestLog, "flushed");
	CHECK(ReadTextFile(path).find("[debug] [test] flushed") != std::string::npos);
	ShutdownLogging();
	std::filesystem::remove_all(path.parent_path().parent_path());
}


TEST_CASE("Log: the tail written as more is logged holds only lines from before it began, whole")
{
	InitLogging(Severity::Trace);
	const std::string filler(200, 'x');
	for (int count = 0; count < 400; ++count)
		Log(Severity::Info, kTestLog, "before {} {}", count, filler);

	// A pipe of a page, which the tail overfills, so its write waits until the ring has been
	// written over by the lines after.
	std::array<int, 2> ends{};
	REQUIRE(::pipe(ends.data()) == 0);
	REQUIRE(::fcntl(ends[1], F_SETPIPE_SZ, 4096) >= 0);
	std::thread writer{[&ends]
	                   {
		                   WriteLogTail(ends[1]);
		                   ::close(ends[1]);
	                   }};
	int queued = 0;
	for (int waited = 0; waited < 5000 && queued < 4096; ++waited)
	{
		::ioctl(ends[0], FIONREAD, &queued);
		std::this_thread::sleep_for(std::chrono::milliseconds{1});
	}
	for (int count = 0; count < 400; ++count)
		Log(Severity::Info, kTestLog, "after {} {}", count, filler);

	std::string written;
	std::array<char, 4096> buffer{};
	for (ssize_t count = 0; (count = ::read(ends[0], buffer.data(), buffer.size())) > 0;)
		written.append(buffer.data(), static_cast<std::size_t>(count));
	writer.join();
	::close(ends[0]);
	CHECK(written.find("after") == std::string::npos);
	CHECK(written.find("before 399 ") != std::string::npos);
	for (std::size_t at = 0; at < written.size();)
	{
		const std::size_t end = written.find('\n', at);
		REQUIRE(end != std::string::npos);
		const std::string_view line{written.data() + at, end - at};
		CAPTURE(line);
		CHECK(line.find("] [info] [test] before ") != std::string_view::npos);
		CHECK(line.ends_with(")"));
		at = end + 1;
	}
	ShutdownLogging();
}


TEST_CASE("Log: the tail holds the last lines as the file has them, from a whole line")
{
	InitLogging(Severity::Trace);
	const unsigned line = __LINE__ + 1;
	Log(Severity::Warning, kTestLog, "dock {} refused", 9);
	std::string tail = LogTail();
	CHECK(tail.ends_with(
	    "] [warning] [test] dock 9 refused (LogTests.cpp:" + std::to_string(line) + ")\n"));

	// Past its size it keeps the newest lines, and begins at the start of one.
	const std::string filler(200, 'x');
	for (int count = 0; count < 1000; ++count)
		Log(Severity::Info, kTestLog, "{} {}", count, filler);
	tail = LogTail();
	CHECK(tail.size() <= kLogTailBytes);
	CHECK(tail.size() > kLogTailBytes - 400);
	CHECK(tail.starts_with("[20"));
	CHECK(tail.find("dock 9 refused") == std::string::npos);
	CHECK(tail.find("] [info] [test] 999 x") != std::string::npos);
	CHECK(tail.ends_with(")\n"));

	// And the descriptor gets the same bytes.
	std::array<int, 2> pipeEnds{};
	REQUIRE(pipe(pipeEnds.data()) == 0);
	const std::string expected = LogTail();
	std::thread reader;
	std::string read;
	reader = std::thread{[&]
	                     {
		                     std::array<char, 4096> buffer{};
		                     for (ssize_t count = 0;
		                          (count = ::read(pipeEnds[0], buffer.data(), buffer.size())) > 0;)
			                     read.append(buffer.data(), static_cast<std::size_t>(count));
	                     }};
	WriteLogTail(pipeEnds[1]);
	close(pipeEnds[1]);
	reader.join();
	close(pipeEnds[0]);
	CHECK(read == expected);
	ShutdownLogging();
}
