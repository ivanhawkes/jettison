#pragma once

#include <concepts>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <format>
#include <functional>
#include <source_location>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

#include <jettison/core/Bytes.h>

namespace Jettison::Core
{
// Logging: a severity, a category and a message, to sinks (stderr, a file, and callbacks such as
// the console's). Engine code logs through here and never through spdlog directly, so categories
// and sinks stay the engine's (docs/history/catalogue.md, entry 3). spdlog writes the stderr and file
// sinks; this file owns which messages reach them.
//
// Before InitLogging is called, and after ShutdownLogging, messages at Info and above go to
// stderr: a log line that goes nowhere is a lost report. Every function here is thread-safe.
enum class Severity : std::uint8_t
{
	Trace,
	Debug,
	Info,
	Warning,
	Error,
	// The report a failed assertion makes before it aborts. Logging at Fatal does not abort.
	Fatal
};

// A category is a name a sink can filter on: "render", "sim", "vfs". The name is not copied, so
// it has to outlive the call: a literal or a constant.
struct Category
{
	std::string_view name;
};

// The category of every "'<path>' reloaded" line, whichever module read the file again, so one
// level shows them all.
inline constexpr Category kResourceLog{"resource"};

// One message, as a callback sees it. The views are valid for the duration of the call only.
struct LogRecord
{
	Severity severity;
	std::string_view category;
	std::string_view message;
	std::source_location location;
};

// A format string checked at compile time, with the caller's location captured alongside it. It
// lets Log take a variadic argument list and still default the location to the call site.
template <typename... Args> struct LogFormat
{
	template <typename Text>
	    requires std::convertible_to<const Text &, std::string_view>

	// Implicit, so a string literal is the argument.
	consteval LogFormat(const Text &text, std::source_location where = std::source_location::current())
	    : format{text}, location{where}
	{
	}

	std::format_string<Args...> format;
	std::source_location location;
};

// Whether a message of this severity and category would reach the sinks; Log checks it before
// formatting. Below every minimum it costs one relaxed atomic load; past that it takes the logging
// lock to look the category up, so a callback may not call it.
bool IsLogEnabled(Severity severity, const Category &category) noexcept;

// The least severity of a category's messages that are logged, in place of the general one, which an
// empty category names and InitLogging also sets. InitLogging leaves the categories' own as they are,
// so one may be set before or after it; ShutdownLogging drops them.
void SetLogLevel(std::string_view category, Severity minimum);

// Gives a category back to the general minimum.
void ResetLogLevel(std::string_view category) noexcept;

// The severities by the names a line has them, and ParseLogLevels takes them.
inline constexpr std::string_view kSeverityNames = "trace, debug, info, warning, error, fatal";

// A minimum for SetLogLevel.
struct LogLevel
{
	std::string category;
	Severity minimum;
};

// "info, resource=debug, render=trace": a name alone is the general minimum. Throws
// std::invalid_argument, naming the severities there are, for text that is not that.
std::vector<LogLevel> ParseLogLevels(std::string_view text);

// The minimums in force, as ParseLogLevels reads them.
std::string DescribeLogLevels();

// Delivers an already formatted message. Log formats and calls this; the assertion report calls
// it directly. Nothing a sink or a callback does reaches the caller: a file that cannot be written (a
// full disk) is dropped with a warning to the rest, and a callback that throws is passed over.
void LogMessage(
    Severity severity, const Category &category, std::string_view message,
    const std::source_location &location) noexcept;

// Log(Severity::Info, kRender, "swapchain {}x{}", width, height). The arguments are formatted
// only when the severity is enabled for the category. A runtime string is logged as Log(severity,
// category, "{}", text): the format must be a constant, which is what lets std::format check it. It
// throws only what formatting the arguments does.
template <typename... Args>
void Log(
    Severity severity, const Category &category, LogFormat<std::type_identity_t<Args>...> format,
    Args &&...args)
{
	if (!IsLogEnabled(severity, category))
		return;
	LogMessage(
	    severity, category, std::format(format.format, std::forward<Args>(args)...), format.location);
}

// Installs the sinks: stderr always, and the file when one is given, truncated, its directory
// created. Messages below minimum are dropped, but for a category with its own (SetLogLevel). Called
// once by a program before it logs (the shell does, in Application::InitUser), and again to change the
// sinks. Throws when the file cannot be opened.
void InitLogging(Severity minimum, const std::filesystem::path &file = {});

// Flushes and closes the file sink, and returns to the stderr default above. A file whose last flush
// fails is closed all the same, and the failure said once to the tail, stderr and the callbacks.
// Callbacks stay registered: their owners remove them.
void ShutdownLogging() noexcept;

// Writes out whatever the sinks have buffered, which is nothing of a file's: each line is given to the
// kernel as it is logged, so a process that is killed leaves them all, and a power cut costs what the
// kernel had yet to write to the disk. A file whose flush fails is dropped and said once, as for a
// message.
void FlushLogging() noexcept;

// The log's tail: the last kLogTailBytes of what reached the sinks, as the file has each line (the
// date, the severity, the category, the message, the source location), kept in memory whether or not
// there is a file, for a crash report (Platform::InstallCrashHandler). It begins at the oldest whole
// line it holds.
inline constexpr std::size_t kLogTailBytes = 64 * kKibibyte;

std::string LogTail();

// The same, written to the descriptor. Async-signal-safe: it takes no lock and allocates nothing,
// calling write(2) alone, so a signal handler can call it while another thread, or the thread it
// interrupted, holds the log's lock. What it writes is the whole lines the tail held as it began,
// less any a writer overwrote as it copied them, never a line logged after. One call at a time: it
// copies into one static buffer, as a crash handler's stack may be small.
void WriteLogTail(int fileDescriptor) noexcept;

// What a tool exits with when it is given arguments it does not take, once it has reported its usage
// line: 2, as the POSIX utilities and the shell's builtins do.
inline constexpr int kUsageExitCode = 2;

// A sink the engine provides itself, such as the console's log view. It is called for every
// message at or above its category's minimum, on the thread that logged it, with the logging lock held:
// it must not log, and should return quickly.
using LogCallback = std::function<void(const LogRecord &)>;
using LogCallbackId = std::uint32_t;

LogCallbackId AddLogCallback(LogCallback callback);

void RemoveLogCallback(LogCallbackId id);
} // namespace Jettison::Core
