#include <jettison/core/Log.h>

#include <spdlog/details/log_msg.h>
#include <spdlog/pattern_formatter.h>
#include <spdlog/sinks/basic_file_sink.h>
#include <spdlog/sinks/stdout_color_sinks.h>

#include <unistd.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <ctime>
#include <exception>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include <jettison/core/Descriptor.h>
#include <jettison/core/Text.h>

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
	// The lowest of the general minimum and the categories', read without the lock.
	std::atomic<Severity> lowest{kDefaultMinimum};
	Severity general{kDefaultMinimum};
	std::vector<std::pair<std::string, Severity>> categories;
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


// The log's lock is held, here and in UpdateLowest.
Severity MinimumOf(const State &state, std::string_view category) noexcept
{
	for (const auto &[name, minimum] : state.categories)
		if (name == category)
			return minimum;
	return state.general;
}


void UpdateLowest(State &state) noexcept
{
	Severity lowest = state.general;
	for (const auto &[name, minimum] : state.categories)
		lowest = std::min(lowest, minimum);
	state.lowest.store(lowest, std::memory_order_relaxed);
}


// Calls use on each sink, one that throws costing the others nothing. A file that fails is dropped,
// since it would fail at every line after, and stderr's, always first, stays: what it said, for the
// caller to Report. The log's lock is held.
template <typename Use> std::optional<std::string> UseSinks(State &state, Use use)
{
	std::optional<std::string> failure;
	std::erase_if(
	    state.sinks,
	    [&](const std::shared_ptr<spdlog::sinks::sink> &sink)
	    {
		    try
		    {
			    use(*sink);
			    return false;
		    }
		    catch (const std::exception &error)
		    {
			    failure = error.what();
			    return sink != state.sinks.front();
		    }
	    });
	return failure;
}


// Hands the message to the tail, which cannot fail and is what a crash report carries, then each sink
// and each callback, one that throws costing the others nothing. What a file that failed said, for the
// caller to Report. The log's lock is held.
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

	const std::optional<std::string> failure = UseSinks(
	    state,
	    [&](spdlog::sinks::sink &sink)
	    {
		    sink.log(record);

		    // Each line, so that a process that is killed has left them all in the file.
		    sink.flush();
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


// Says on stderr, allocating nothing, that a line could not be logged: memory ran out for it, or a
// sink threw what is not a std::exception.
void ReportLostLine() noexcept
{
	constexpr std::string_view kLost = "[log] a line could not be logged\n";

	// There is nowhere else to say that stderr failed.
	(void)WriteAll(STDERR_FILENO, kLost.data(), kLost.size());
}


// Says once, to the tail, stderr and the callbacks, that a file sink failed and was dropped. The
// log's lock is held.
void Report(State &state, const std::optional<std::string> &failure) noexcept
{
	if (!failure)
		return;
	try
	{
		(void)Deliver(
		    state, Severity::Warning, kLog, "the log file stopped taking writes: " + *failure,
		    std::source_location::current());
	}
	catch (...)
	{
		ReportLostLine();
	}
}


std::optional<std::string> Flush(State &state) noexcept
{
	try
	{
		return UseSinks(state, [](spdlog::sinks::sink &sink) { sink.flush(); });
	}
	catch (...)
	{
		ReportLostLine();
		return std::nullopt;
	}
}
} // namespace


bool IsLogEnabled(Severity severity, const Category &category) noexcept
{
	State &state = GetState();
	if (severity < state.lowest.load(std::memory_order_relaxed))
		return false;
	const std::scoped_lock lock{state.mutex};
	return severity >= MinimumOf(state, category.name);
}


void SetLogLevel(std::string_view category, Severity minimum)
{
	State &state = GetState();
	const std::scoped_lock lock{state.mutex};
	const auto found =
	    std::ranges::find(state.categories, category, &std::pair<std::string, Severity>::first);
	if (category.empty())
		state.general = minimum;
	else if (found != state.categories.end())
		found->second = minimum;
	else
		state.categories.emplace_back(category, minimum);
	UpdateLowest(state);
}


void ResetLogLevel(std::string_view category) noexcept
{
	State &state = GetState();
	const std::scoped_lock lock{state.mutex};
	std::erase_if(state.categories, [category](const auto &level) { return level.first == category; });
	UpdateLowest(state);
}


std::vector<LogLevel> ParseLogLevels(std::string_view text)
{
	constexpr std::string_view kSpace = " \t";
	std::vector<LogLevel> levels;
	while (!text.empty())
	{
		const std::size_t comma = text.find(',');
		const std::string_view item = Trim(text.substr(0, comma), kSpace);
		text.remove_prefix(comma == std::string_view::npos ? text.size() : comma + 1);
		if (item.empty())
			continue;
		const std::size_t equals = item.find('=');
		const bool named = equals != std::string_view::npos;
		const std::string_view category = named ? Trim(item.substr(0, equals), kSpace) : "";
		const std::string_view name = named ? Trim(item.substr(equals + 1), kSpace) : item;
		Severity minimum = Severity::Trace;
		while (minimum != Severity::Fatal && SeverityName(ToSpdlog(minimum)) != name)
			minimum = static_cast<Severity>(static_cast<int>(minimum) + 1);
		if (SeverityName(ToSpdlog(minimum)) != name || (named && category.empty()))
			throw std::invalid_argument{std::format(
			    "'{}' is not a log level: a severity ({}), or category=severity", item,
			    kSeverityNames)};
		levels.push_back({std::string{category}, minimum});
	}
	return levels;
}


std::string DescribeLogLevels()
{
	State &state = GetState();
	const std::scoped_lock lock{state.mutex};
	std::string text{SeverityName(ToSpdlog(state.general))};
	for (const auto &[category, minimum] : state.categories)
		text += std::format(", {}={}", category, SeverityName(ToSpdlog(minimum)));
	return text;
}


void LogMessage(
    Severity severity, const Category &category, std::string_view message,
    const std::source_location &location) noexcept
{
	State &state = GetState();
	if (severity < state.lowest.load(std::memory_order_relaxed))
		return;

	const std::scoped_lock lock{state.mutex};
	if (severity < MinimumOf(state, category.name))
		return;
	try
	{
		Report(state, Deliver(state, severity, category, message, location));
	}
	catch (...)
	{
		ReportLostLine();
	}
}


void InitLogging(Severity minimum, const std::filesystem::path &file)
{
	State &state = GetState();
	const std::scoped_lock lock{state.mutex};

	// Flushed before the new file is opened, which empties it: it may be the one the old sink has.
	const std::optional<std::string> failure = Flush(state);
	std::vector<std::shared_ptr<spdlog::sinks::sink>> sinks{MakeStderrSink()};
	try
	{
		if (!file.empty())
			sinks.push_back(MakeFileSink(file));
	}
	catch (...)
	{
		// The old sinks are still in place and still reporting.
		Report(state, failure);
		throw;
	}
	state.sinks = std::move(sinks);
	state.general = minimum;
	UpdateLowest(state);
	Report(state, failure);
}


void ShutdownLogging() noexcept
{
	State &state = GetState();
	const std::scoped_lock lock{state.mutex};
	const std::optional<std::string> failure = Flush(state);
	state.sinks.resize(1); // The stderr sink is always first.
	state.general = kDefaultMinimum;
	state.categories.clear();
	UpdateLowest(state);
	Report(state, failure);
}


void FlushLogging() noexcept
{
	State &state = GetState();
	const std::scoped_lock lock{state.mutex};
	Report(state, Flush(state));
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

	// A tail cut short is the caller's to find at its own next write.
	(void)WriteAll(fileDescriptor, tail.data(), tail.size());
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
