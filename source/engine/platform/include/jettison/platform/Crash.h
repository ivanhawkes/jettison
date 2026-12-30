#pragma once

#include <cstddef>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <jettison/core/FileLock.h>

namespace Jettison::Platform
{
// Crash handling (docs/runtime.md, "Crash reports"). A fatal signal - SIGSEGV, SIGBUS, SIGFPE,
// SIGILL, or SIGABRT, which a failed assertion and std::terminate end in - writes a report into a
// directory: the signal and what it says of its cause, the thread, the build and its command line,
// the log's tail (Core::WriteLogTail), the stack's frames as a module and an offset into it, and the
// same frames named by a symboliser when the machine has one: what cannot fail first, so a stack too
// damaged to walk, or a symboliser that hangs, costs only what comes after. The report's head and its
// frames go to stderr as well, and alone when the file cannot be written. Then the signal is raised
// again under its default action, so the process ends as it would have, with the same status and core
// dump.
//
// Until the symboliser, the handler calls only what a signal handler may: it opens, reads and
// writes with system calls into buffers made as it is installed, so a crash inside malloc or with
// the log's lock held still writes its report. The frames are found by glibc's backtrace, whose
// unwinder is loaded as the handler is installed. The symboliser is a child process, started by
// vfork and exec, which run no fork handlers; the report is on the disk before it starts, and the
// process is ended by SIGALRM if the handler has not finished in 30 seconds.
//
// The handler runs on a stack of its own on the thread that installs it, and on every thread that
// holds a ThreadCrashStack, so their stacks overflowing are reported too; the engine's threads hold
// one. Another thread's overflow ends the process unreported.
//
// Each module in the frames is listed with its GNU build ID, read from its loaded ELF notes, so the
// debug files kept for a stripped release are found by it (scripts/symbolise-crash.sh).
//
// Under the address or thread sanitiser, whose report of a fatal signal names more than this one
// can, nothing is installed.
struct CrashOptions
{
	// Where reports go, made as the handler is installed: crash-<UTC time>-<process id>.txt.
	std::filesystem::path directory;

	// The build, as the report names it: what the game is and the engine's version.
	std::string build;

	// What names the frames: addr2line, GNU's or LLVM's, or anything taking the same arguments.
	// Empty finds addr2line on PATH as the handler is installed; with none, the report's frames are
	// modules and offsets, which scripts/symbolise-crash.sh names against the build that wrote it.
	std::filesystem::path symboliser;
	bool symbolise{true};
};

// Installs the handler for the fatal signals, and a std::terminate handler that logs the exception
// that went uncaught at Fatal before it aborts. Installing again replaces the options. Throws
// std::runtime_error naming the directory when it cannot be made, or a path too long for the
// handler's buffers. Returns false, having installed nothing, under the address or thread sanitiser,
// after the directory is made. Call it from the main thread, before other threads are started.
bool InstallCrashHandler(const CrashOptions &options);

// Takes SIGABRT back where a library has taken it since the handler was installed, as NVIDIA's shader
// compiler does as it makes a pipeline (docs/runtime.md, "Crash reports"): an abort would then end the
// process unreported. One system call, so a frame makes it, and whoever has had pipelines made.
// Does nothing with no handler installed. For any thread.
void KeepAbortSignal() noexcept;

// Ends the process as an abort does, its report written first by this call, whoever has SIGABRT, and
// why, which may be several lines, at the report's head (kWhyBytes of it at most). For an end the
// program chooses, such as a graphics device that is lost. With no handler installed it only aborts.
[[noreturn]] void ReportAndAbort(std::string_view why) noexcept;

inline constexpr std::size_t kWhyBytes = 4096;

// Has a function called as the program is ended before its time, which leaves what it has outside
// itself, notes that sound on an instrument say, as nobody else would: first thing in the crash
// handler, where that is installed, and by SIGINT, SIGTERM and SIGHUP, where they would otherwise end
// the program at once. The program ends of the signal all the same. It is called from a signal handler,
// and so does only what one may, on any thread, with the others running on. Each is called once, and
// kept for good: asked for again, it is the one it was. Throws std::logic_error for more than four.
// Nothing is called for SIGKILL.
void AtSuddenEnd(void (*last)() noexcept);

// The crashes kept in a directory: each its report, crash-<UTC time>-<process id>.txt, and its run's
// whole log, the same name ending in .log (RunLog), or either alone.
inline constexpr std::size_t kKeptCrashes = 5;

// The crashes in the directory since this was last asked, oldest first, each by its report, or its log
// where it has none, which it marks seen (kSeenReportsFile beside them names the newest), so a program
// names each once, on its next start. Of those named before, it first removes the oldest past
// kKeptCrashes in all; one not yet named is never removed. None for a directory that does not exist.
// One that cannot be listed to its end is logged and gives none, for the next start to name; a mark
// that cannot be written is logged, and the reports named again.
std::vector<std::filesystem::path> TakeNewCrashReports(const std::filesystem::path &directory);

inline constexpr std::string_view kSeenReportsFile = "seen";

// How many runs of one program may have a log of their own at once.
inline constexpr int kMostRunsAtOnce = 8;

// The file a run logs to, held so that no other run writes over it, and the log of a run that crashed
// kept. A mark beside the log, <name>.running, is locked by the run and names it until it ends as asked
// (EndedAsAsked, or SIGINT, SIGTERM or SIGHUP). One that names a run which is gone is a crash's,
// whether or not any handler saw it, a kill or a power cut: its whole log goes to the crashes'
// directory, beside the report that run wrote if it wrote one. The log of a run that ended as asked is
// the one before, <name>.previous.log, until the next start.
class RunLog
{
  public:
	// Keeps what the runs before left, and takes the first free of log, <name>-2.log and so on, which
	// is then not there, for Core::InitLogging to make. Call it once InstallCrashHandler has made the
	// directory. Throws std::runtime_error naming the file when the mark or the logs cannot be written,
	// or every name is taken; the logs are then as they were.
	RunLog(const std::filesystem::path &log, const std::filesystem::path &crashes);

	RunLog(const RunLog &) = delete;

	RunLog &operator=(const RunLog &) = delete;

	const std::filesystem::path &Path() const
	{
		return m_path;
	}

	// The run is over and was no crash: called last, once the log is closed.
	void EndedAsAsked() const noexcept;

  private:
	std::filesystem::path m_path;
	std::filesystem::path m_mark;
	std::optional<Core::FileLock> m_lock;
};

// A stack of its own for the crash handler on the thread that makes it, so that thread's stack
// overflowing is reported; given up as it is destroyed, on the same thread. Made first thing in a
// thread the engine starts. Harmless with no handler installed, and under a sanitiser.
class ThreadCrashStack
{
  public:
	ThreadCrashStack();

	~ThreadCrashStack();

	ThreadCrashStack(const ThreadCrashStack &) = delete;

	ThreadCrashStack &operator=(const ThreadCrashStack &) = delete;

  private:
	std::unique_ptr<std::byte[]> m_pStack;
};
} // namespace Jettison::Platform
