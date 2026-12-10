#include <jettison/core/Log.h>

#include <spdlog/details/log_msg.h>
#include <spdlog/pattern_formatter.h>
#include <spdlog/sinks/basic_file_sink.h>
#include <spdlog/sinks/stdout_color_sinks.h>


#include <algorithm>
#include <array>
#include <atomic>
#include <ctime>
#include <exception>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include <jettison/core/Descriptor.h>

namespace Jettison::Core
{
namespace
{
constexpr Severity kDefaultMinimum = Severity::Info;


spdlog::level::level_enum ToSpdlog(Severity severity)
{
	switch (severity)
	{
		case Severity::Trace: return spdlog::level::trace;
		case Severity::Debug: return spdlog::level::debug;
		case Severity::Info: return spdlog::level::info;
		case Severity::Warning: return spdlog::level::warn;
		case Severity::Error: return spdlog::level::err;
		case Severity::Fatal: return spdlog::level::critical;
	}
	return spdlog::level::critical;
}


std::string_view SeverityName(spdlog::level::level_enum level)
{
	switch (level)
	{
		case spdlog::level::trace: return "trace";
		case spdlog::level::debug: return "debug";
		case spdlog::level::info: return "info";
		case spdlog::level::warn: return "warning";
		case spdlog::level::err: return "error";
		case spdlog::level::critical: return "fatal";
		case spdlog::level::off:
		case spdlog::level::n_levels: break;
	}
	return "unknown";
}

// %* in a pattern: the engine's name for the severity. spdlog's own %l says "critical" for what
// the engine calls Fatal, and a report should use the word the code uses.
class SeverityFlag final : public spdlog::custom_flag_formatter
{
  public:
	void format(
	    const spdlog::details::log_msg &message, const std::tm & /*unused*/,
	    spdlog::memory_buf_t &dest) override
	{
		const std::string_view name = SeverityName(message.level);
		dest.append(name.data(), name.data() + name.size());
	}


	std::unique_ptr<custom_flag_formatter> clone() const override
	{
		return std::make_unique<SeverityFlag>();
	}
};


std::unique_ptr<spdlog::formatter> MakeFormatter(const std::string &pattern)
{
	auto formatter = std::make_unique<spdlog::pattern_formatter>();
	formatter->add_flag<SeverityFlag>('*').set_pattern(pattern);
	return formatter;
}


// stderr is for a person watching: the time of day, the severity in colour, the category. The file
// is for reading afterwards, so it carries the date and the source location as well.
std::shared_ptr<spdlog::sinks::sink> MakeStderrSink()
{
	auto sink = std::make_shared<spdlog::sinks::stderr_color_sink_mt>();
	sink->set_formatter(MakeFormatter("[%H:%M:%S.%e] [%^%*%$] [%n] %v"));
	return sink;
}

constexpr std::string_view kFilePattern = "[%Y-%m-%d %H:%M:%S.%e] [%*] [%n] %v (%s:%#)";


std::shared_ptr<spdlog::sinks::sink> MakeFileSink(const std::filesystem::path &file)
{
	auto sink = std::make_shared<spdlog::sinks::basic_file_sink_mt>(file.string(), true);
	sink->set_formatter(MakeFormatter(std::string{kFilePattern}));
	return sink;
}

// The log's tail, a ring of bytes written under the log's lock and read by a crash handler without
// it, so each byte is an atomic. A writer says how far it is about to write before it writes, and how
// far it wrote after; a reader copies what was written, then drops what a writer has reached since,
// so it never returns a byte written after it began. Constant-initialised, apart from the log's
// state, so a signal before anything was logged reads it empty rather than building the sinks.
class Tail
{
  public:
	void Append(std::string_view text) noexcept
	{
		std::uint64_t written = m_written.load(std::memory_order_relaxed);
		m_reserved.store(written + text.size(), std::memory_order_relaxed);
		std::atomic_thread_fence(std::memory_order_release);
		for (const char byte : text)
			m_bytes[written++ % kLogTailBytes].store(byte, std::memory_order_relaxed);
		m_written.store(written, std::memory_order_release);
	}


	// The whole lines the ring held as this began and still holds, oldest first, copied into the
	// scratch, which the view is of. Takes no lock and allocates nothing.
	std::string_view Read(std::span<char, kLogTailBytes> scratch) const noexcept
	{
		const std::uint64_t written = m_written.load(std::memory_order_acquire);
		const std::uint64_t begin = written > kLogTailBytes ? written - kLogTailBytes : 0;
		for (std::uint64_t at = begin; at < written; ++at)
			scratch[at - begin] = m_bytes[at % kLogTailBytes].load(std::memory_order_relaxed);
		std::atomic_thread_fence(std::memory_order_acquire);

		// What a writer has reserved since is gone, and the copy begins at the next whole line.
		const std::uint64_t reserved = m_reserved.load(std::memory_order_relaxed);
		const std::uint64_t kept = reserved > kLogTailBytes ? reserved - kLogTailBytes : 0;
		std::uint64_t first = std::min(std::max(begin, kept), written);
		if (first != 0)
		{
			while (first < written && scratch[first - begin] != '\n')
				++first;
			first += first < written ? 1 : 0;
		}
		return {scratch.data() + (first - begin), static_cast<std::size_t>(written - first)};
	}

  private:
	std::array<std::atomic<char>, kLogTailBytes> m_bytes{};
	std::atomic<std::uint64_t> m_reserved{0};
	std::atomic<std::uint64_t> m_written{0};
};

constinit Tail gTail;

struct Callback
{
	LogCallbackId id;
	LogCallback function;
};

// The sinks and callbacks, behind one lock. Messages are dispatched to spdlog's sinks directly
// rather than through an spdlog::logger, because the category is per message: a logger has one
// name, and a logger per category would be a registry lookup on every call.
struct State
{
	std::mutex mutex;
	std::atomic<Severity> minimum{kDefaultMinimum};
	std::vector<std::shared_ptr<spdlog::sinks::sink>> sinks{MakeStderrSink()};
	std::vector<Callback> callbacks;
	LogCallbackId nextCallbackId{1};
	std::unique_ptr<spdlog::formatter> tailFormatter{MakeFormatter(std::string{kFilePattern})};
};


State &GetState()
{
	static State state;
	return state;
}
} // namespace


namespace
{
constexpr Category kLog{"log"};


// Hands the message to the tail, which cannot fail and is what a crash report carries, then each sink
// and each callback, one that throws costing the others nothing. A file that fails is dropped, since it
// would fail at every line after: what it said, for the caller to report. The log's lock is held.
std::optional<std::string> Deliver(
    State &state, Severity severity, const Category &category, std::string_view message,
    const std::source_location &location)
{
	const spdlog::details::log_msg record{
	    spdlog::source_loc{
	        location.file_name(), static_cast<int>(location.line()), location.function_name()},
	    category.name, ToSpdlog(severity), message};
	spdlog::memory_buf_t line;
	state.tailFormatter->format(record, line);
	gTail.Append({line.data(), line.size()});

	std::optional<std::string> failure;
	std::erase_if(
	    state.sinks,
	    [&](const std::shared_ptr<spdlog::sinks::sink> &sink)
	    {
		    try
		    {
			    sink->log(record);
			    if (severity >= Severity::Error)
				    sink->flush();
			    return false;
		    }
		    catch (const std::exception &error)
		    {
			    failure = error.what();

			    // stderr's, always first, stays.
			    return sink != state.sinks.front();
		    }
	    });
	for (const auto &callback : state.callbacks)
	{
		try
		{
			callback.function(LogRecord{severity, category.name, message, location});
		}
		catch (...) // NOLINT(bugprone-empty-catch): reporting it would call it again.
		{
		}
	}
	return failure;
}
} // namespace


bool IsLogEnabled(Severity severity) noexcept
{
	return severity >= GetState().minimum.load(std::memory_order_relaxed);
}


void LogMessage(
    Severity severity, const Category &category, std::string_view message,
    const std::source_location &location) noexcept
{
	State &state = GetState();
	if (severity < state.minimum.load(std::memory_order_relaxed))
		return;

	const std::scoped_lock lock{state.mutex};
	try
	{
		if (const std::optional<std::string> failure =
		        Deliver(state, severity, category, message, location))
			(void)Deliver(
			    state, Severity::Warning, kLog, "the log file stopped taking writes: " + *failure,
			    std::source_location::current());
	}
	catch (...) // NOLINT(bugprone-empty-catch): out of memory for the line, so it is lost.
	{
	}
}


void InitLogging(Severity minimum, const std::filesystem::path &file)
{
	// Built before the lock is taken, so a file that cannot be opened throws with the old sinks
	// still in place and still reporting.
	std::vector<std::shared_ptr<spdlog::sinks::sink>> sinks{MakeStderrSink()};
	if (!file.empty())
		sinks.push_back(MakeFileSink(file));

	State &state = GetState();
	const std::scoped_lock lock{state.mutex};
	for (const auto &sink : state.sinks)
		sink->flush();
	state.sinks = std::move(sinks);
	state.minimum.store(minimum, std::memory_order_relaxed);
}


void ShutdownLogging() noexcept
{
	State &state = GetState();
	const std::scoped_lock lock{state.mutex};
	try
	{
		for (const auto &sink : state.sinks)
			sink->flush();
		state.sinks.resize(1); // The stderr sink is always first.
	}
	catch (...) // NOLINT(bugprone-empty-catch): teardown has nowhere left to report to.
	{
	}
	state.minimum.store(kDefaultMinimum, std::memory_order_relaxed);
}


void FlushLogging() noexcept
{
	State &state = GetState();
	const std::scoped_lock lock{state.mutex};
	try
	{
		for (const auto &sink : state.sinks)
			sink->flush();
	}
	catch (...) // NOLINT(bugprone-empty-catch): a flush that fails has nowhere to report to.
	{
	}
}


std::string LogTail()
{
	std::string scratch(kLogTailBytes, '\0');
	return std::string{gTail.Read(std::span<char, kLogTailBytes>{scratch.data(), kLogTailBytes})};
}


void WriteLogTail(int fileDescriptor) noexcept
{
	// Static, as a crash handler's stack may be too small for it: one report at a time.
	static std::array<char, kLogTailBytes> scratch;
	const std::string_view tail = gTail.Read(scratch);
	WriteAll(fileDescriptor, tail.data(), tail.size());
}


LogCallbackId AddLogCallback(LogCallback callback)
{
	State &state = GetState();
	const std::scoped_lock lock{state.mutex};
	const LogCallbackId id = state.nextCallbackId++;
	state.callbacks.push_back(Callback{id, std::move(callback)});
	return id;
}


void RemoveLogCallback(LogCallbackId id)
{
	State &state = GetState();
	const std::scoped_lock lock{state.mutex};
	std::erase_if(state.callbacks, [id](const Callback &callback) { return callback.id == id; });
}
} // namespace Jettison::Core
