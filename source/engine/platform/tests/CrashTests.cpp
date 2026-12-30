#include <jettison/platform/Crash.h>

#include <doctest/doctest.h>

#include <fcntl.h>
#include <sys/mman.h>
#include <sys/resource.h>
#include <sys/wait.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <csignal>
#include <cstdlib>
#include <filesystem>
#include <format>
#include <fstream>
#include <limits>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include <jettison/core/Assert.h>
#include <jettison/core/Descriptor.h>
#include <jettison/core/File.h>
#include <jettison/core/Log.h>
#include <jettison/test/Checks.h>
#include <jettison/test/LogCapture.h>
#include <jettison/test/Scratch.h>

#include "FailingDirectory.h"

namespace
{
constexpr Jettison::Core::Category kTestLog{"test"};

// What a child exits with when the build's sanitiser keeps the signals and nothing was installed.
constexpr int kNotInstalled = 3;

struct Crashed
{
	int signal{0};
	int exitStatus{-1};
	std::string stderrText;
	std::string report;
	std::size_t reports{0};
};


std::filesystem::path TemporaryDirectory(const std::string &name)
{
	return std::filesystem::temp_directory_path() /
	       ("jettison-platform-tests-" + std::to_string(getpid())) / name;
}


// Installs the handler in a child, logs a line and runs crash, then reads what the child wrote. The
// child's stdout is discarded: doctest's own reports are not the handler's.
template <typename Crash> Crashed CrashInChild(const std::string &name, Crash crash)
{
	const std::filesystem::path directory = TemporaryDirectory(name);
	std::filesystem::remove_all(directory);
	std::array<int, 2> pipeEnds{};
	REQUIRE(pipe(pipeEnds.data()) == 0);
	const pid_t child = fork();
	if (child == 0)
	{
		close(pipeEnds[0]);
		const int devNull = open("/dev/null", O_WRONLY);
		if (devNull < 0 || dup2(devNull, STDOUT_FILENO) < 0 || dup2(pipeEnds[1], STDERR_FILENO) < 0)
			_exit(2);
		if (!Jettison::Platform::InstallCrashHandler({directory, "the platform suite 1.2.3", {}, true}))
			_exit(kNotInstalled);
		Jettison::Core::Log(Jettison::Core::Severity::Info, kTestLog, "the line before the {}", name);
		crash();
		_exit(0);
	}
	close(pipeEnds[1]);
	Crashed crashed;
	std::array<char, 4096> buffer{};
	for (ssize_t count = 0; (count = read(pipeEnds[0], buffer.data(), buffer.size())) > 0;)
		crashed.stderrText.append(buffer.data(), static_cast<std::size_t>(count));
	close(pipeEnds[0]);
	int status = 0;
	waitpid(child, &status, 0);
	crashed.signal = WIFSIGNALED(status) ? WTERMSIG(status) : 0;
	crashed.exitStatus = WIFEXITED(status) ? WEXITSTATUS(status) : -1;
	std::error_code error;
	for (const auto &entry : std::filesystem::directory_iterator{directory, error})
	{
		++crashed.reports;
		crashed.report = Jettison::Core::ReadTextFile(entry.path());
		CHECK(entry.path().filename().string().starts_with("crash-20"));
		CHECK(entry.path().filename().string().ends_with("-" + std::to_string(child) + ".txt"));
	}
	std::filesystem::remove_all(directory);
	return crashed;
}


bool Symbolised()
{
	return std::system("command -v addr2line >/dev/null 2>&1") == 0;
}


// Not inlined, so the report has a frame of its own to name.
[[gnu::noinline]] void WriteThroughNull()
{
	volatile int *volatile pTarget = nullptr;
	*pTarget = 1;
}
} // namespace


TEST_CASE("Crash: a fault writes a report of the signal, the frames and the log's tail")
{
	const Crashed crashed = CrashInChild("fault", [] { WriteThroughNull(); });
	if (crashed.exitStatus == kNotInstalled)
	{
		MESSAGE("The address sanitiser keeps the fatal signals in this build");
		return;
	}
	CHECK(crashed.signal == SIGSEGV);
	REQUIRE(crashed.reports == 1);
	const std::string &report = crashed.report;
	INFO("The report:\n", report, "\nstderr:\n", crashed.stderrText);
	CHECK(
	    Jettison::Test::Contains(
	        report, "Fatal signal SIGSEGV (11), an address that is not mapped, at 0x0\n"));
	CHECK(Jettison::Test::Contains(report, ", the main thread, of process "));
	CHECK(Jettison::Test::Contains(report, "\nBuild the platform suite 1.2.3\n"));
	CHECK(Jettison::Test::Contains(report, "\nCommand "));
	CHECK(Jettison::Test::Contains(report, "jettison_platform_tests"));

	// Frame 0 is the instruction that faulted, in this executable.
	CHECK(Jettison::Test::Contains(report, "\n  #00 0x"));
	CHECK(Jettison::Test::Contains(report, "/jettison_platform_tests+0x"));
	if (Symbolised())
	{
		CHECK(Jettison::Test::Contains(report, "Frames, named by "));
		CHECK(Jettison::Test::Contains(report, "WriteThroughNull() at "));
		CHECK(Jettison::Test::Contains(report, "CrashTests.cpp:"));
	}
	CHECK(Jettison::Test::Contains(report, "The log's tail:\n["));
	CHECK(Jettison::Test::Contains(report, "[info] [test] the line before the fault (CrashTests.cpp:"));

	// stderr has the head and the frames, and where the report is, not the tail.
	CHECK(Jettison::Test::Contains(crashed.stderrText, "Fatal signal SIGSEGV (11)"));
	CHECK(Jettison::Test::Contains(crashed.stderrText, "/jettison_platform_tests+0x"));
	CHECK(Jettison::Test::Contains(crashed.stderrText, "The crash report is "));
	CHECK(report.find("The log's tail") < report.find("Frames, as module+offset"));
	CHECK(!Jettison::Test::Contains(crashed.stderrText, "The log's tail"));
	CHECK(!Jettison::Test::Contains(crashed.stderrText, "the line before the fault (CrashTests.cpp:"));
}


namespace
{
void SayLast() noexcept
{
	constexpr std::string_view kLast = "the last word\n";
	(void)Jettison::Core::WriteAll(STDERR_FILENO, kLast.data(), kLast.size());
}
} // namespace


TEST_CASE(
    "Crash: what is to be called as the program is ended is, once, by a crash or by being told to")
{
	for (const int signal : {SIGSEGV, SIGABRT, SIGINT, SIGTERM, SIGHUP})
	{
		CAPTURE(signal);
		const Crashed crashed = CrashInChild(
		    "ended",
		    [signal]
		    {
			    // The suite's own are not the program's.
			    for (const int number : {SIGINT, SIGTERM, SIGHUP})
				    std::signal(number, SIG_DFL);
			    Jettison::Platform::AtSuddenEnd(SayLast);
			    Jettison::Platform::AtSuddenEnd(SayLast);
			    std::raise(signal);
		    });
		if (crashed.exitStatus == kNotInstalled)
			return;
		CHECK(crashed.signal == signal);
		const std::size_t last = crashed.stderrText.find("the last word");
		CHECK(last != std::string::npos);
		CHECK(crashed.stderrText.find("the last word", last + 1) == std::string::npos);
	}
}


TEST_CASE("Crash: a stderr whose reader has gone costs the report nothing, and the signal stands")
{
	const Crashed crashed = CrashInChild(
	    "closed-stderr",
	    []
	    {
		    std::array<int, 2> ends{};
		    if (pipe(ends.data()) != 0 || close(ends[0]) != 0 || dup2(ends[1], STDERR_FILENO) < 0)
			    _exit(2);
		    WriteThroughNull();
	    });
	if (crashed.exitStatus == kNotInstalled)
		return;
	INFO("The report:\n", crashed.report);
	CHECK(crashed.signal == SIGSEGV);
	REQUIRE(crashed.reports == 1);
	CHECK(Jettison::Test::Contains(crashed.report, "[info] [test] the line before the closed-stderr"));
	CHECK(Jettison::Test::Contains(crashed.report, "/jettison_platform_tests+0x"));
	CHECK(Jettison::Test::Contains(crashed.report, "The crash report is "));
}


TEST_CASE("Crash: a stderr that is full and not read costs the report nothing, nor the signal")
{
	const auto started = std::chrono::steady_clock::now();
	const Crashed crashed = CrashInChild(
	    "full-stderr",
	    []
	    {
		    // Filled without blocking, then blocking again, its reader open and never reading.
		    std::array<int, 2> ends{};
		    if (pipe(ends.data()) != 0 || fcntl(ends[1], F_SETFL, O_NONBLOCK) != 0)
			    _exit(2);
		    const std::array<char, 4096> filler{};
		    while (write(ends[1], filler.data(), filler.size()) > 0) {}
		    if (fcntl(ends[1], F_SETFL, 0) != 0 || dup2(ends[1], STDERR_FILENO) < 0)
			    _exit(2);
		    WriteThroughNull();
	    });
	if (crashed.exitStatus == kNotInstalled)
		return;
	INFO("The report:\n", crashed.report);
	CHECK(crashed.signal == SIGSEGV);
	REQUIRE(crashed.reports == 1);
	CHECK(Jettison::Test::Contains(crashed.report, "/jettison_platform_tests+0x"));
	CHECK(Jettison::Test::Contains(crashed.report, "The crash report is "));
	if (Symbolised())
		CHECK(Jettison::Test::Contains(crashed.report, "WriteThroughNull() at "));

	// Well inside the handler's 30-second time limit: stderr was given up on, not waited out.
	CHECK(std::chrono::steady_clock::now() - started < std::chrono::seconds{20});
}


TEST_CASE("Crash: a report its file has no room for goes to stderr, whole but for the log's tail")
{
	// The file size limit stands in for a full disk, stderr being a pipe: no room at all, then room for
	// the head and some of the tail.
	for (const rlim_t room : {rlim_t{0}, rlim_t{2048}})
	{
		CAPTURE(room);
		const Crashed crashed = CrashInChild(
		    "full-disk",
		    [room]
		    {
			    const rlimit limit{room, room};
			    if (std::signal(SIGXFSZ, SIG_IGN) == SIG_ERR || setrlimit(RLIMIT_FSIZE, &limit) != 0)
				    _exit(2);
			    Jettison::Core::Log(
			        Jettison::Core::Severity::Info, kTestLog, "{}", std::string(4096, 'x'));
			    WriteThroughNull();
		    });
		if (crashed.exitStatus == kNotInstalled)
			return;
		INFO("stderr:\n", crashed.stderrText);
		CHECK(crashed.signal == SIGSEGV);
		const std::size_t head = crashed.stderrText.find("Fatal signal SIGSEGV (11)");
		CHECK(head != std::string::npos);
		CHECK(crashed.stderrText.find("Fatal signal", head + 1) == std::string::npos);
		CHECK(Jettison::Test::Contains(crashed.stderrText, "/jettison_platform_tests+0x"));
		CHECK(
		    Jettison::Test::Contains(crashed.stderrText, "The crash report could not be written to "));
		CHECK(!Jettison::Test::Contains(crashed.stderrText, "The log's tail"));
	}
}


TEST_CASE("Crash: the named frames keep the stack's order across a shared library")
{
	if (!Symbolised())
		return;

	// The comparator faults inside libc's qsort, called from this executable: its frames, then
	// libc's, then this executable's again.
	const Crashed crashed = CrashInChild(
	    "across-libc",
	    []
	    {
		    std::array<int, 2> values{2, 1};
		    std::qsort(
		        values.data(), values.size(), sizeof(int),
		        [](const void *, const void *)
		        {
			        WriteThroughNull();
			        return 0;
		        });
	    });
	if (crashed.exitStatus == kNotInstalled)
		return;
	INFO("The report:\n", crashed.report);
	REQUIRE(crashed.reports == 1);
	const std::size_t named = crashed.report.find("Frames, named by ");
	REQUIRE(named != std::string::npos);

	// Each run of frames in one module is labelled with its first frame's number, in order, and
	// there are at least three runs.
	std::vector<int> labels;
	for (std::size_t at = crashed.report.find("\n  #", named); at != std::string::npos;
	     at = crashed.report.find("\n  #", at + 1))
		labels.push_back(std::stoi(crashed.report.substr(at + 4, 2)));
	CHECK(labels.size() >= 3);
	CHECK(std::ranges::is_sorted(labels));
	REQUIRE_FALSE(labels.empty());
	CHECK(labels.front() == 0);
}


// Not inlined, and using its frame after the call, so each call takes stack and none is a jump.
[[gnu::noinline]] int Recurse(int depth)
{
	std::array<volatile char, 1024> frame{};
	frame[0] = static_cast<char>(depth);
	if (depth == std::numeric_limits<int>::max())
		return 0;
	return Recurse(depth + 1) + frame[0];
}


#if defined(__x86_64__)
// A frame pointer that is not one, as a few bytes written past a local leave it.
[[gnu::noinline]] void SmashedFrame()
{
	__asm__ volatile("mov $0x1000, %rbp\n movl $1, 0");
}


TEST_CASE("Crash: a stack too damaged to walk still leaves the signal and the log's tail")
{
	const Crashed crashed = CrashInChild("smash", [] { SmashedFrame(); });
	if (crashed.exitStatus == kNotInstalled)
		return;
	INFO("The report:\n", crashed.report);
	CHECK(crashed.signal == SIGSEGV);
	REQUIRE(crashed.reports == 1);
	CHECK(Jettison::Test::Contains(crashed.report, "Fatal signal SIGSEGV (11)"));
	CHECK(Jettison::Test::Contains(crashed.report, "\nInstruction 0x"));
	CHECK(
	    Jettison::Test::Contains(
	        crashed.report, "[info] [test] the line before the smash (CrashTests.cpp:"));
}
#endif


TEST_CASE("Crash: a mapped file cut short does not cost the report its frames")
{
	const Crashed crashed = CrashInChild(
	    "short-map",
	    []
	    {
		    // An empty file mapped: reading it is SIGBUS.
		    const int empty = memfd_create("empty", 0);
		    constexpr std::size_t kPage = 4096;
		    if (empty < 0 || mmap(nullptr, kPage, PROT_READ, MAP_SHARED, empty, 0) == MAP_FAILED)
			    _exit(2);
		    WriteThroughNull();
	    });
	if (crashed.exitStatus == kNotInstalled)
		return;
	INFO("The report:\n", crashed.report);
	CHECK(crashed.signal == SIGSEGV);
	REQUIRE(crashed.reports == 1);
	CHECK(Jettison::Test::Contains(crashed.report, "/jettison_platform_tests+0x"));
}


TEST_CASE("Crash: another thread's stack overflowing is reported when it holds a crash stack")
{
	const Crashed crashed = CrashInChild(
	    "overflow",
	    []
	    {
		    std::thread{[]
		                {
			                const Jettison::Platform::ThreadCrashStack crashStack;
			                (void)Recurse(0);
		                }}
		        .join();
	    });
	if (crashed.exitStatus == kNotInstalled)
		return;
	INFO("The report:\n", crashed.report);
	CHECK(crashed.signal == SIGSEGV);
	REQUIRE(crashed.reports == 1);
	CHECK(Jettison::Test::Contains(crashed.report, "Fatal signal SIGSEGV (11)"));
	CHECK(!Jettison::Test::Contains(crashed.report, ", the main thread"));
}


TEST_CASE("Crash: the report lists each module of its frames with its build ID")
{
	const Crashed crashed = CrashInChild("modules", [] { WriteThroughNull(); });
	if (crashed.exitStatus == kNotInstalled)
		return;
	REQUIRE(crashed.reports == 1);
	INFO("The report:\n", crashed.report);
	CHECK(Jettison::Test::Contains(crashed.report, "\nModules:\n  "));

	// The engine's executables are linked with a SHA-1 build ID: 40 hex digits.
	const std::size_t at = crashed.report.find("/jettison_platform_tests build-id ");
	REQUIRE(at != std::string::npos);
	const std::string id =
	    crashed.report.substr(at + std::string{"/jettison_platform_tests build-id "}.size(), 41);
	CHECK(id.find_first_not_of("0123456789abcdef") == 40);
	CHECK(id[40] == '\n');
}


TEST_CASE("Crash: a failed assertion's abort is reported, with the assertion in the log's tail")
{
	const Crashed crashed = CrashInChild("assertion", [] { JETTISON_VERIFY(1 + 1 == 3); });
	if (crashed.exitStatus == kNotInstalled)
		return;
	CHECK(crashed.signal == SIGABRT);
	REQUIRE(crashed.reports == 1);
	CHECK(Jettison::Test::Contains(crashed.report, "Fatal signal SIGABRT (6), sent by a process\n"));
	CHECK(!Jettison::Test::Contains(crashed.report, ", at 0x"));
	CHECK(Jettison::Test::Contains(crashed.report, "[fatal] [assert] Assertion failed: 1 + 1 == 3"));
	if (Symbolised())
		CHECK(Jettison::Test::Contains(crashed.report, "Jettison::Core::AssertionFailed("));
}


TEST_CASE("Crash: an exception that goes uncaught is logged, then reported as an abort")
{
	const Crashed crashed = CrashInChild(
	    "exception",
	    []
	    {
		    // Thrown on a thread, where nothing catches it.
		    std::thread{[] { throw std::runtime_error{"the drive is not where it was"}; }}.join();
	    });
	if (crashed.exitStatus == kNotInstalled)
		return;
	CHECK(crashed.signal == SIGABRT);
	REQUIRE(crashed.reports == 1);
	CHECK(
	    Jettison::Test::Contains(
	        crashed.report,
	        "[fatal] [crash] An exception went uncaught: the drive is not where it was"));
}


TEST_CASE("Crash: the reports written since the last start are named once, oldest first")
{
	const std::filesystem::path directory = TemporaryDirectory("seen");
	std::filesystem::remove_all(directory);
	CHECK(Jettison::Platform::TakeNewCrashReports(directory).empty());
	std::filesystem::create_directories(directory);
	const auto put = [&](const std::string &name)
	{ std::ofstream{directory / name} << "Fatal signal"; };
	put("crash-20261127T101500Z-12.txt");
	put("crash-20261127T091500Z-11.txt");
	put("notes.txt");
	CHECK(
	    Jettison::Platform::TakeNewCrashReports(directory) ==
	    std::vector<std::filesystem::path>{
	        directory / "crash-20261127T091500Z-11.txt", directory / "crash-20261127T101500Z-12.txt"});
	CHECK(Jettison::Platform::TakeNewCrashReports(directory).empty());
	put("crash-20261127T111500Z-13.txt");
	CHECK(
	    Jettison::Platform::TakeNewCrashReports(directory) ==
	    std::vector<std::filesystem::path>{directory / "crash-20261127T111500Z-13.txt"});
	std::filesystem::remove_all(directory);
}


TEST_CASE("Crash: reports that cannot be listed to the end are left for the next start")
{
	const std::filesystem::path directory = TemporaryDirectory("unlisted");
	std::filesystem::remove_all(directory);
	std::filesystem::create_directories(directory);
	for (const char *name : {"crash-20261127T091500Z-11.txt", "crash-20261127T101500Z-12.txt"})
		std::ofstream{directory / name} << "Fatal signal";
	{
		const FailingDirectory failing;
		const Jettison::Test::LogCapture capture;
		std::vector<std::filesystem::path> listed;
		CHECK_NOTHROW(listed = Jettison::Platform::TakeNewCrashReports(directory));
		CHECK(listed.empty());
		REQUIRE(capture.Records().size() == 1);
		CHECK(Jettison::Test::Contains(capture.Records()[0].message, directory.string()));
	}
	CHECK(Jettison::Platform::TakeNewCrashReports(directory).size() == 2);
	std::filesystem::remove_all(directory);
}


TEST_CASE("Crash: an end of the program's own is reported whoever has SIGABRT, with why")
{
	for (const char *how : {"taken", "ignored", "blocked"})
	{
		CAPTURE(how);
		const std::string_view taking{how};
		const Crashed crashed = CrashInChild(
		    how,
		    [taking]
		    {
			    if (taking == "taken")
				    std::signal(SIGABRT, [](int) {});
			    else if (taking == "ignored")
				    std::signal(SIGABRT, SIG_IGN);
			    else
			    {
				    sigset_t abort{};
				    sigemptyset(&abort);
				    sigaddset(&abort, SIGABRT);
				    pthread_sigmask(SIG_BLOCK, &abort, nullptr);
			    }
			    Jettison::Platform::ReportAndAbort("The device was lost\nto a test");
		    });
		if (crashed.exitStatus == kNotInstalled)
			return;
		INFO("The report:\n", crashed.report);
		CHECK(crashed.signal == SIGABRT);
		REQUIRE(crashed.reports == 1);
		CHECK(
		    Jettison::Test::Contains(
		        crashed.report, "Fatal signal SIGABRT (6)\nThe device was lost\nto a test\nThread "));
		CHECK(Jettison::Test::Contains(crashed.report, "the line before the "));
		const std::size_t first = crashed.report.find("\n  #00 ");
		REQUIRE(first != std::string::npos);
		CHECK(
		    Jettison::Test::Contains(
		        crashed.report.substr(first, crashed.report.find('\n', first + 1) - first),
		        "/jettison_platform_tests+0x"));
		CHECK(!Jettison::Test::Contains(crashed.report, "WriteReport"));
	}
}


TEST_CASE("Crash: an abort is reported once SIGABRT is taken back from who took it")
{
	const Crashed crashed = CrashInChild(
	    "taken-back",
	    []
	    {
		    std::signal(SIGABRT, [](int) {});
		    Jettison::Platform::KeepAbortSignal();
		    JETTISON_VERIFY(1 + 1 == 3);
	    });
	if (crashed.exitStatus == kNotInstalled)
		return;
	CHECK(crashed.signal == SIGABRT);
	REQUIRE(crashed.reports == 1);
	CHECK(Jettison::Test::Contains(crashed.report, "Assertion failed: 1 + 1 == 3"));
}


TEST_CASE("Crash: the newest five are kept whole, and none that has not been named goes")
{
	const Jettison::Test::Scratch scratch{"platform-kept-crashes"};
	const std::filesystem::path &directory = scratch.Directory();
	const auto put = [&](int hour)
	{
		const std::string name = std::format("crash-20261127T{:02}1500Z-{}", hour, 100 + hour);
		std::ofstream{directory / (name + ".txt")} << "Fatal signal";
		std::ofstream{directory / (name + ".log")} << "the whole log";
	};
	for (int crash = 1; crash <= 6; ++crash)
	{
		put(crash);
		CHECK(Jettison::Platform::TakeNewCrashReports(directory).size() == 1);
	}
	const auto kept = [&]
	{
		std::vector<std::string> names;
		for (const auto &entry : std::filesystem::directory_iterator{directory})
			if (entry.path().filename() != Jettison::Platform::kSeenReportsFile)
				names.push_back(entry.path().filename().string());
		std::ranges::sort(names);
		return names;
	};
	REQUIRE(kept().size() == 2 * Jettison::Platform::kKeptCrashes);
	CHECK(kept().front() == "crash-20261127T021500Z-102.log");

	// Seven with no start between: all are named before any of them goes.
	for (int crash = 7; crash <= 13; ++crash)
		put(crash);
	CHECK(Jettison::Platform::TakeNewCrashReports(directory).size() == 7);
	CHECK(kept().size() == 2 * 7);
	CHECK(Jettison::Platform::TakeNewCrashReports(directory).empty());
	CHECK(kept().size() == 2 * Jettison::Platform::kKeptCrashes);
	CHECK(kept().front() == "crash-20261127T091500Z-109.log");
}


TEST_CASE(
    "RunLog: the whole log of a run that crashed or was killed is kept, and not of one that was asked "
    "to end")
{
	const Jettison::Test::Scratch scratch{"platform-run-log"};
	const std::filesystem::path log = scratch.Path("game.log");
	const std::filesystem::path crashes = scratch.Path("crashes");
	std::filesystem::create_directories(crashes);

	// Its process ID, once it has ended by the signal.
	const auto endBy = [&](int signal)
	{
		const pid_t child = fork();
		if (child == 0)
		{
			for (const int number : {SIGSEGV, SIGTERM, SIGINT, SIGHUP})
				std::signal(number, SIG_DFL);
			const int devNull = open("/dev/null", O_WRONLY);
			if (devNull < 0 || dup2(devNull, STDERR_FILENO) < 0)
				_exit(2);
			const bool installed = Jettison::Platform::InstallCrashHandler({crashes, "", {}, false});
			const Jettison::Platform::RunLog run{log, crashes};
			Jettison::Core::InitLogging(Jettison::Core::Severity::Info, run.Path());
			Jettison::Core::Log(Jettison::Core::Severity::Info, kTestLog, "the run of {}", getpid());
			if (!installed && signal == SIGSEGV)
				_exit(kNotInstalled);
			raise(signal);
			_exit(0);
		}
		int status = 0;
		waitpid(child, &status, 0);
		CHECK((WIFSIGNALED(status) || WEXITSTATUS(status) == kNotInstalled));
		return child;
	};
	const auto said = [](pid_t process) { return std::format("the run of {}", process); };
	const auto text = [](const std::filesystem::path &path)
	{ return std::filesystem::exists(path) ? Jettison::Core::ReadTextFile(path) : std::string{}; };

	SUBCASE("killed, which no handler sees")
	{
		const pid_t process = endBy(SIGKILL);
		const Jettison::Platform::RunLog next{log, crashes};
		CHECK(next.Path() == log);
		CHECK(!std::filesystem::exists(log));
		const std::vector<std::filesystem::path> named =
		    Jettison::Platform::TakeNewCrashReports(crashes);
		REQUIRE(named.size() == 1);
		CHECK(named[0].filename().string().ends_with(std::format("Z-{}.log", process)));
		CHECK(Jettison::Test::Contains(text(named[0]), said(process)));
	}
	SUBCASE("crashed, with a report")
	{
		const pid_t process = endBy(SIGSEGV);
		const Jettison::Platform::RunLog next{log, crashes};
		const std::vector<std::filesystem::path> named =
		    Jettison::Platform::TakeNewCrashReports(crashes);
		REQUIRE(named.size() == 1);
		if (named[0].extension() == ".log")
			return; // The sanitiser's build, which writes no report.
		std::filesystem::path beside = named[0];
		CHECK(Jettison::Test::Contains(text(beside.replace_extension(".log")), said(process)));
	}
	SUBCASE("asked to end")
	{
		const pid_t process = endBy(SIGTERM);
		const Jettison::Platform::RunLog next{log, crashes};
		CHECK(Jettison::Platform::TakeNewCrashReports(crashes).empty());
		CHECK(Jettison::Test::Contains(text(scratch.Path("game.previous.log")), said(process)));
	}
	std::signal(SIGTERM, SIG_DFL);
	std::signal(SIGINT, SIG_DFL);
	std::signal(SIGHUP, SIG_DFL);
}


TEST_CASE("RunLog: a run beside another has a log of its own")
{
	const Jettison::Test::Scratch scratch{"platform-run-logs"};
	const std::filesystem::path log = scratch.Path("game.log");
	std::filesystem::create_directories(scratch.Path("crashes"));
	const Jettison::Platform::RunLog first{log, scratch.Path("crashes")};
	std::ofstream{first.Path()} << "the first's";
	{
		const Jettison::Platform::RunLog second{log, scratch.Path("crashes")};
		CHECK(second.Path() == scratch.Path("game-2.log"));
		std::ofstream{second.Path()} << "the second's";
	}
	CHECK(Jettison::Core::ReadTextFile(log) == "the first's");

	// The second went without a word, which a third's start finds, the first being on.
	const Jettison::Platform::RunLog third{log, scratch.Path("crashes")};
	CHECK(third.Path() == scratch.Path("game-2.log"));
	const std::vector<std::filesystem::path> named =
	    Jettison::Platform::TakeNewCrashReports(scratch.Path("crashes"));
	REQUIRE(named.size() == 1);
	CHECK(Jettison::Core::ReadTextFile(named[0]) == "the second's");
	third.EndedAsAsked();
	first.EndedAsAsked();
	std::signal(SIGTERM, SIG_DFL);
	std::signal(SIGINT, SIG_DFL);
	std::signal(SIGHUP, SIG_DFL);
}


TEST_CASE(
    "RunLog: a full disk or a directory that cannot be written is refused, the crashed run's log as it "
    "was")
{
	const Jettison::Test::Scratch scratch{"platform-run-log-refused"};
	const std::filesystem::path log = scratch.Put("game.log", "the crashed run's");
	std::filesystem::create_directories(scratch.Path("crashes"));

	// What a disk that is full refuses, the mark's write, a limit on a file's size does too.
	const pid_t child = fork();
	if (child == 0)
	{
		const rlimit limit{0, 0};
		if (std::signal(SIGXFSZ, SIG_IGN) == SIG_ERR || setrlimit(RLIMIT_FSIZE, &limit) != 0)
			_exit(2);
		try
		{
			const Jettison::Platform::RunLog run{log, scratch.Path("crashes")};
		}
		catch (const std::runtime_error &)
		{
			_exit(0);
		}
		_exit(1);
	}
	int status = 0;
	waitpid(child, &status, 0);
	CHECK(WIFEXITED(status));
	CHECK(WEXITSTATUS(status) == 0);
	CHECK(Jettison::Core::ReadTextFile(log) == "the crashed run's");

	scratch.Remove("game.running");
	std::filesystem::permissions(
	    scratch.Directory(), std::filesystem::perms::owner_read | std::filesystem::perms::owner_exec);
	if (access(scratch.Directory().c_str(), W_OK) != 0)
		CHECK_THROWS_AS((Jettison::Platform::RunLog{log, scratch.Path("crashes")}), std::runtime_error);
	std::filesystem::permissions(scratch.Directory(), std::filesystem::perms::owner_all);
	CHECK(Jettison::Core::ReadTextFile(log) == "the crashed run's");
}


TEST_CASE("Crash: a directory that cannot be made is refused as the handler is installed")
{
	CHECK_THROWS_AS(
	    Jettison::Platform::InstallCrashHandler({"/proc/jettison/crashes", "", {}, false}),
	    std::runtime_error);
}
