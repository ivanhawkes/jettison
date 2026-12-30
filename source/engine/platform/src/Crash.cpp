#include <jettison/platform/Crash.h>

#include <elf.h>
#include <execinfo.h>
#include <fcntl.h>
#include <poll.h>
#include <sys/prctl.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <ucontext.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <csignal>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <exception>
#include <format>
#include <fstream>
#include <map>
#include <stdexcept>
#include <string_view>
#include <system_error>
#include <utility>

#include <jettison/core/Bytes.h>
#include <jettison/core/Descriptor.h>
#include <jettison/core/File.h>
#include <jettison/core/FileLock.h>
#include <jettison/core/Log.h>

namespace Jettison::Platform
{
namespace
{
constexpr Core::Category kCrash{"crash"};

constexpr std::array kSignals{SIGSEGV, SIGBUS, SIGFPE, SIGILL, SIGABRT};
constexpr std::size_t kMaxFrames = 64;
constexpr std::size_t kMaxModules = 16;
constexpr std::size_t kPathBytes = 1024;

// The handler's stack: its own buffers are statics, so it needs little, but the symboliser's vfork
// child borrows it until it execs.
constexpr std::size_t kStackBytes = 128 * Core::kKibibyte;
constexpr unsigned kTimeLimitSeconds = 30;

// How long stderr is waited on to take more of the report: a pipe whose reader has stopped reading
// would otherwise hold the handler until the time limit. A reader that takes nothing for a second is
// not reading, and the rest goes only to the file.
constexpr int kStderrWaitMilliseconds = 1000;

#if defined(__has_feature)
#if __has_feature(address_sanitizer) || __has_feature(thread_sanitizer)
constexpr bool kSanitised = true;
#else
constexpr bool kSanitised = false;
#endif
#elif defined(__SANITIZE_ADDRESS__) || defined(__SANITIZE_THREAD__)
constexpr bool kSanitised = true;
#else
constexpr bool kSanitised = false;
#endif

// What the handler reads, set as it is installed and before any signal can reach it. Plain arrays,
// so reading them needs nothing a handler may not call.
struct Settings
{
	std::array<char, kPathBytes> directory{};
	std::array<char, 256> build{};
	std::array<char, kPathBytes> symboliser{};
};
Settings g_settings;
bool g_installed = false;
alignas(16) std::array<std::byte, kStackBytes> g_stack{};

// The thread writing a report: a second thread's fatal signal waits for the first to end the
// process, and the same thread's, a fault inside the handler, ends it at once.
std::atomic<pid_t> g_reporting{0};

// Why the program ends itself (ReportAndAbort), at the report's head; empty for a signal's crash.
std::array<char, kWhyBytes> g_why{};

// The mark of the run that is on (RunLog), which a signal that asks it to end empties.
std::array<char, kPathBytes> g_mark{};

// The signal being reported, which the time limit ends the process with.
volatile std::sig_atomic_t g_signal = 0;

// What is called as the program is ended before its time (AtSuddenEnd).
std::array<std::atomic<void (*)() noexcept>, 4> g_last{};

// Set once stderr has taken nothing for kStderrWaitMilliseconds: what is left skips it.
bool g_stderrStalled = false;


void Copy(std::array<char, kPathBytes> &to, const std::string &from, std::string_view what)
{
	if (from.size() >= to.size())
		throw std::runtime_error(
		    std::format(
		        "Crash handler: the {} '{}' is longer than {} bytes", what, from, to.size() - 1));
	std::memcpy(to.data(), from.c_str(), from.size() + 1);
}


std::string FindOnPath(std::string_view name)
{
	const char *path = std::getenv("PATH");
	if (!path)
		return {};
	std::string_view directories{path};
	while (!directories.empty())
	{
		const std::size_t colon = directories.find(':');
		const std::string_view directory = directories.substr(0, colon);
		directories =
		    colon == std::string_view::npos ? std::string_view{} : directories.substr(colon + 1);
		if (directory.empty())
			continue;
		std::string candidate = std::string{directory} + "/" + std::string{name};
		if (::access(candidate.c_str(), X_OK) == 0)
			return candidate;
	}
	return {};
}

// --- Everything below until OnTerminate runs inside the signal handler. ---


void CallLast() noexcept
{
	for (std::atomic<void (*)() noexcept> &last : g_last)
		if (void (*const call)() noexcept = last.exchange(nullptr))
			call();
}


// Empties the mark: the run ended as asked. One that cannot be emptied costs a log kept as a crash's.
void ClearMark(const char *mark) noexcept
{
	if (*mark != '\0')
		(void)::truncate(mark, 0);
}


// Installed to be called once, with its signal let in: raised again it ends the process.
void OnEnded(int signal)
{
	CallLast();
	ClearMark(g_mark.data());
	::raise(signal);
}


std::size_t Length(const char *text) noexcept
{
	std::size_t length = 0;
	while (text[length] != '\0')
		++length;
	return length;
}


// The bytes to stderr, waiting no more than kStderrWaitMilliseconds for it to take any, so a full
// pipe whose reader is still open cannot hold the handler. Stderr is non-blocking only while this
// writes, as the file it is may be shared with the process that started this one.
void WriteStderr(const char *bytes, std::size_t count) noexcept
{
	const int flags = ::fcntl(STDERR_FILENO, F_GETFL);
	if (g_stderrStalled || flags < 0 || ::fcntl(STDERR_FILENO, F_SETFL, flags | O_NONBLOCK) < 0)
		return;
	while (count > 0)
	{
		const ssize_t wrote = ::write(STDERR_FILENO, bytes, count);
		if (wrote > 0)
		{
			bytes += wrote;
			count -= static_cast<std::size_t>(wrote);
			continue;
		}
		if (wrote < 0 && errno == EINTR)
			continue;
		pollfd ready{STDERR_FILENO, POLLOUT, 0};
		if (wrote < 0 && errno == EAGAIN && ::poll(&ready, 1, kStderrWaitMilliseconds) > 0)
			continue;
		g_stderrStalled = true;
		break;
	}

	// A failure leaves stderr non-blocking for the process that shares it, which an ending process
	// cannot mend.
	(void)::fcntl(STDERR_FILENO, F_SETFL, flags);
}


constexpr std::string_view kHexDigits = "0123456789abcdef";

// A number's digits, for an output that takes Text.
template <typename Out> class Numbers
{
  public:
	Out &Decimal(std::uint64_t value, int width = 0) noexcept
	{
		std::array<char, 20> digits{};
		int count = 0;
		do
		{
			digits[static_cast<std::size_t>(count++)] = static_cast<char>('0' + value % 10);
			value /= 10;
		} while (value != 0);
		Out &out = static_cast<Out &>(*this);
		for (int zero = count; zero < width; ++zero)
			out.Text("0");
		while (count > 0)
			out.Text(std::string_view{&digits[static_cast<std::size_t>(--count)], 1});
		return out;
	}


	Out &Hex(std::uint64_t value, int width = 1) noexcept
	{
		Out &out = static_cast<Out &>(*this);
		out.Text("0x");
		int count = 16;
		while (count > width && ((value >> ((count - 1) * 4)) & 0xF) == 0)
			--count;
		for (int digit = count - 1; digit >= 0; --digit)
			out.Text(kHexDigits.substr((value >> (digit * 4)) & 0xF, 1));
		return out;
	}

  private:
	Numbers() = default;

	friend Out;
};


void CopyToStderr(int report, off_t from, off_t to) noexcept;

// Text into a buffer, then to the report's file, with no allocation. Once the file cannot be written,
// a full disk's or one that never opened, what it took goes to stderr, and all that follows straight
// there.
class Writer : public Numbers<Writer>
{
  public:
	explicit Writer(int report) noexcept : m_report{report}, m_lost{report < 0}
	{
	}


	~Writer()
	{
		Flush();
	}


	Writer(const Writer &) = delete;


	Writer &operator=(const Writer &) = delete;


	Writer &Text(std::string_view text) noexcept
	{
		for (const char character : text)
		{
			if (m_used == m_buffer.size())
				Flush();
			m_buffer[m_used++] = character;
		}
		return *this;
	}


	Writer &Text(const char *text) noexcept
	{
		return Text(std::string_view{text, Length(text)});
	}


	void Flush() noexcept
	{
		if (!m_lost)
		{
			const off_t took = ::lseek(m_report, 0, SEEK_END);
			if (!Core::WriteAll(m_report, m_buffer.data(), m_used))
				Lose(took);
		}
		if (m_lost)
			WriteStderr(m_buffer.data(), m_used);
		m_used = 0;
	}


	// Whether the file could not be written, and stderr is all there is.
	bool Lost() const noexcept
	{
		return m_lost;
	}


	// The file is not to be relied on past the offset.
	void Lose(off_t took) noexcept
	{
		m_lost = true;
		Echo(took);
	}


	// Leaves a part of the file, the log's tail, out of what stderr is given.
	void Omit(off_t from, off_t to) noexcept
	{
		m_omitFrom = from;
		m_omitTo = to;
	}


	// The file up to the offset, less what is omitted, to stderr.
	void Echo(off_t end) const noexcept
	{
		CopyToStderr(m_report, 0, std::min(m_omitFrom, end));
		CopyToStderr(m_report, m_omitTo, end);
	}

  private:
	int m_report;
	bool m_lost;
	off_t m_omitFrom{0};
	off_t m_omitTo{0};
	std::array<char, 1024> m_buffer{};
	std::size_t m_used{0};
};

// Text into a fixed array, for a file's name and a symboliser's arguments.
class Builder : public Numbers<Builder>
{
  public:
	explicit Builder(char *pBuffer, std::size_t size) noexcept : m_pBuffer{pBuffer}, m_size{size}
	{
		m_pBuffer[0] = '\0';
	}


	Builder &Text(std::string_view text) noexcept
	{
		for (const char character : text)
			if (m_used + 1 < m_size)
				m_pBuffer[m_used++] = character;
		m_pBuffer[m_used] = '\0';
		return *this;
	}


  private:
	char *m_pBuffer;
	std::size_t m_size;
	std::size_t m_used{0};
};


const char *SignalName(int signal) noexcept
{
	switch (signal)
	{
		case SIGSEGV: return "SIGSEGV";
		case SIGBUS: return "SIGBUS";
		case SIGFPE: return "SIGFPE";
		case SIGILL: return "SIGILL";
		case SIGABRT: return "SIGABRT";
		default: return "a signal";
	}
}


// What the kernel says caused it, where the code says more than the signal.
const char *Cause(const siginfo_t &info) noexcept
{
	if (info.si_code == SI_USER || info.si_code == SI_TKILL || info.si_code == SI_QUEUE)
		return "sent by a process";
	switch (info.si_signo)
	{
		case SIGSEGV:
			return info.si_code == SEGV_MAPERR   ? "an address that is not mapped"
			       : info.si_code == SEGV_ACCERR ? "an access the mapping does not permit"
			                                     : "a fault";
		case SIGBUS:
			return info.si_code == BUS_ADRALN   ? "an unaligned address"
			       : info.si_code == BUS_ADRERR ? "an address with nothing behind it"
			                                    : "a bus error";
		case SIGFPE:
			return info.si_code == FPE_INTDIV   ? "an integer divided by zero"
			       : info.si_code == FPE_INTOVF ? "an integer overflow"
			                                    : "an arithmetic fault";
		case SIGILL: return "an illegal instruction";
		default: return "";
	}
}


bool HasAddress(int signal) noexcept
{
	return signal == SIGSEGV || signal == SIGBUS || signal == SIGFPE || signal == SIGILL;
}


// Days since 1970-01-01 to a civil date (Howard Hinnant's civil_from_days).
void CivilFromDays(std::int64_t days, std::int64_t &year, unsigned &month, unsigned &day) noexcept
{
	days += 719468;
	const std::int64_t era = (days >= 0 ? days : days - 146096) / 146097;
	const auto dayOfEra = static_cast<unsigned>(days - era * 146097);
	const unsigned yearOfEra =
	    (dayOfEra - dayOfEra / 1460 + dayOfEra / 36524 - dayOfEra / 146096) / 365;
	const unsigned dayOfYear = dayOfEra - (365 * yearOfEra + yearOfEra / 4 - yearOfEra / 100);
	const unsigned monthIndex = (5 * dayOfYear + 2) / 153;
	day = dayOfYear - (153 * monthIndex + 2) / 5 + 1;
	month = monthIndex < 10 ? monthIndex + 3 : monthIndex - 9;
	year = static_cast<std::int64_t>(yearOfEra) + era * 400 + (month <= 2 ? 1 : 0);
}


// 2026-11-13T10:22:05Z, or 20261113T102205Z for a file's name.
template <typename Out> void WriteTime(Out &writer, std::int64_t seconds, bool compact) noexcept
{
	const std::int64_t days = (seconds >= 0 ? seconds : seconds - 86399) / 86400;
	const std::int64_t inDay = seconds - days * 86400;
	std::int64_t year = 0;
	unsigned month = 0;
	unsigned day = 0;
	CivilFromDays(days, year, month, day);
	writer.Decimal(static_cast<std::uint64_t>(year), 4).Text(compact ? "" : "-");
	writer.Decimal(month, 2).Text(compact ? "" : "-").Decimal(day, 2).Text("T");
	writer.Decimal(static_cast<std::uint64_t>(inDay / 3600), 2).Text(compact ? "" : ":");
	writer.Decimal(static_cast<std::uint64_t>(inDay / 60 % 60), 2).Text(compact ? "" : ":");
	writer.Decimal(static_cast<std::uint64_t>(inDay % 60), 2).Text("Z");
}

// A build ID's bytes at most: GNU's are 20 (SHA-1), and a hash of another size is cut to this.
constexpr std::size_t kBuildIdBytes = 32;
constexpr std::uint32_t kBuildIdNote = 3; // NT_GNU_BUILD_ID
constexpr std::array<char, 4> kGnuName{'G', 'N', 'U', '\0'};

struct Module
{
	std::array<char, kPathBytes> path{};

	// Its first mapping, at its file's offset 0, where its ELF header and notes are read from.
	std::uintptr_t header{0};
	std::uintptr_t headerEnd{0};

	// What a frame's address is less to give the symboliser the address in the file: where the
	// module is loaded, or zero for an executable that is not position-independent.
	std::uintptr_t bias{0};
};

struct Frame
{
	std::uintptr_t address{0};
	int module{-1};

	// The address in the module's file, as its symbols have it.
	std::uintptr_t offset{0};
};

// The handler's working state, a static so that its size is nothing on the handler's stack.
struct Scratch
{
	std::array<void *, kMaxFrames> raw{};
	std::array<Frame, kMaxFrames> frames{};
	std::size_t frameCount{0};
	std::array<Module, kMaxModules> modules{};
	std::size_t moduleCount{0};
	std::array<char, 8192> read{};
	std::array<char, kPathBytes + 256> line{};
	std::array<char, kPathBytes> reportPath{};
	std::array<char, kMaxFrames * 20> addressText{};
	std::array<char *, kMaxFrames + 16> arguments{};
	std::array<char, 2048> command{};
};
Scratch g_scratch;


std::uintptr_t ParseHex(const char *&cursor) noexcept
{
	std::uintptr_t value = 0;
	for (;; ++cursor)
	{
		const char c = *cursor;
		if (c >= '0' && c <= '9')
			value = value * 16 + static_cast<std::uintptr_t>(c - '0');
		else if (c >= 'a' && c <= 'f')
			value = value * 16 + static_cast<std::uintptr_t>(c - 'a' + 10);
		else
			return value;
	}
}


void SkipField(const char *&cursor) noexcept
{
	while (*cursor != ' ' && *cursor != '\0')
		++cursor;
	while (*cursor == ' ')
		++cursor;
}


bool SamePath(const char *a, const char *b) noexcept
{
	return std::strcmp(a, b) == 0;
}


int FindModule(
    const char *path, std::uintptr_t bias, std::uintptr_t header, std::uintptr_t headerEnd) noexcept
{
	for (std::size_t index = 0; index < g_scratch.moduleCount; ++index)
		if (SamePath(g_scratch.modules[index].path.data(), path))
			return static_cast<int>(index);
	if (g_scratch.moduleCount == kMaxModules)
		return -1;
	Module &module = g_scratch.modules[g_scratch.moduleCount];
	Builder{module.path.data(), module.path.size()}.Text({path, Length(path)});
	module.bias = bias;
	module.header = header;
	module.headerEnd = headerEnd;
	return static_cast<int>(g_scratch.moduleCount++);
}


// Whether the ELF header, where there is one, is an executable's that is not position-independent,
// which has its symbols at its addresses. Asked only of a file a frame is in: reading any other
// mapping, a device's or a file cut short, could fault.
bool IsFixed(std::uintptr_t header) noexcept
{
	if (header == 0)
		return false;
	std::uint16_t type = 0;

	// NOLINTNEXTLINE(performance-no-int-to-ptr): the address is the mapping's, from the kernel.
	std::memcpy(&type, reinterpret_cast<const void *>(header + offsetof(Elf64_Ehdr, e_type)), 2);
	return type == ET_EXEC;
}


// One line of /proc/self/maps: "start-end perms offset device inode   path". The mappings are in
// address order, and a file's are together, the one at its offset 0 first: where it is loaded.
void ReadMapping(
    const char *text, const char *&currentPath, std::uintptr_t &currentBase,
    std::uintptr_t &currentHeader, std::uintptr_t &currentHeaderEnd) noexcept
{
	const char *cursor = text;
	const std::uintptr_t start = ParseHex(cursor);
	if (*cursor++ != '-')
		return;
	const std::uintptr_t end = ParseHex(cursor);
	SkipField(cursor);
	const bool readable = *cursor == 'r';
	SkipField(cursor);
	const std::uintptr_t offset = ParseHex(cursor);
	SkipField(cursor); // to the device
	SkipField(cursor); // to the inode
	SkipField(cursor); // to the path
	const char *path = cursor;
	if (*path != '/')
		return;
	if (offset == 0)
	{
		currentPath = path;
		currentBase = start;
		currentHeader = readable ? start : 0;
		currentHeaderEnd = readable ? end : 0;
	}
	for (std::size_t index = 0; index < g_scratch.frameCount; ++index)
	{
		Frame &frame = g_scratch.frames[index];
		if (frame.module >= 0 || frame.address < start || frame.address >= end)
			continue;
		const bool known = currentPath != nullptr && SamePath(currentPath, path);
		const std::uintptr_t base = IsFixed(currentHeader) ? 0 : currentBase;
		const std::uintptr_t bias = known ? base : start - offset;
		frame.module = FindModule(path, bias, known ? currentHeader : 0, known ? currentHeaderEnd : 0);
		if (frame.module >= 0)
			frame.offset =
			    frame.address - g_scratch.modules[static_cast<std::size_t>(frame.module)].bias;
	}
}


void FindModules() noexcept
{
	const int maps = ::open("/proc/self/maps", O_RDONLY | O_CLOEXEC);
	if (maps < 0)
		return;
	std::size_t lineLength = 0;

	// The current mapping at offset 0's path is in the line buffer only while its line is, so it is
	// kept here, apart from it.
	static std::array<char, kPathBytes> s_currentPath{};
	const char *currentPath = nullptr;
	std::uintptr_t currentBase = 0;
	std::uintptr_t currentHeader = 0;
	std::uintptr_t currentHeaderEnd = 0;
	for (;;)
	{
		const ssize_t count = ::read(maps, g_scratch.read.data(), g_scratch.read.size());
		if (count < 0 && errno == EINTR)
			continue;
		if (count <= 0)
			break;
		for (ssize_t at = 0; at < count; ++at)
		{
			const char character = g_scratch.read[static_cast<std::size_t>(at)];
			if (character != '\n')
			{
				if (lineLength + 1 < g_scratch.line.size())
					g_scratch.line[lineLength++] = character;
				continue;
			}
			g_scratch.line[lineLength] = '\0';
			const char *before = currentPath;
			ReadMapping(
			    g_scratch.line.data(), currentPath, currentBase, currentHeader, currentHeaderEnd);
			if (currentPath != before && currentPath != nullptr)
			{
				Builder{s_currentPath.data(), s_currentPath.size()}.Text(
				    {currentPath, Length(currentPath)});
				currentPath = s_currentPath.data();
			}
			lineLength = 0;
		}
	}
	::close(maps);
}


// The symboliser over a run of frames in one module, [first, end), its output into the report:
// "0x...: function at file:line", with "(inlined by)" lines for the calls inlined into it. A return
// address is the instruction after its call, so the address named is the one before it, in the call;
// the first frame is the instruction a signal stopped, but a call's too where the program ended itself.
void Symbolise(int report, std::size_t moduleIndex, std::size_t first, std::size_t end) noexcept
{
	Module &module = g_scratch.modules[moduleIndex];
	std::size_t argument = 0;
	g_scratch.arguments[argument++] = g_settings.symboliser.data();
	static std::array<char, 16> s_options{"-Cfipa"};
	static std::array<char, 4> s_file{"-e"};
	g_scratch.arguments[argument++] = s_options.data();
	g_scratch.arguments[argument++] = s_file.data();
	g_scratch.arguments[argument++] = module.path.data();
	char *pText = g_scratch.addressText.data();
	for (std::size_t index = first; index < end; ++index)
	{
		const Frame &frame = g_scratch.frames[index];
		const std::uintptr_t address = index == 0 && g_why[0] == '\0' ? frame.offset : frame.offset - 1;
		Builder{pText, 20}.Hex(address);
		g_scratch.arguments[argument++] = pText;
		pText += 20;
	}
	g_scratch.arguments[argument] = nullptr;

	// vfork, not fork: fork runs the process's fork handlers, malloc's among them, which take the
	// locks a crash may be holding. The child only moves its descriptors and execs.
	// NOLINTNEXTLINE(bugprone-unsafe-functions, clang-analyzer-security.insecureAPI.vfork)
	const pid_t child = ::vfork();
	if (child == 0)
	{
		// What it says of the debug information it reads is not the report's.
		const int quiet = ::open("/dev/null", O_WRONLY);
		::dup2(report, STDOUT_FILENO);
		::dup2(quiet >= 0 ? quiet : report, STDERR_FILENO);
		::execv(g_settings.symboliser.data(), g_scratch.arguments.data());
		::_exit(127);
	}
	if (child < 0)
		return;
	int status = 0;
	while (::waitpid(child, &status, 0) < 0 && errno == EINTR) {}
}


// Whether [address, address + size) lies within the module's first mapping, so it can be read.
bool InHeader(const Module &module, std::uintptr_t address, std::size_t size) noexcept
{
	return module.header != 0 && address >= module.header && address <= module.headerEnd &&
	       size <= module.headerEnd - address;
}


// The module's GNU build ID from the notes its loaded program headers point to, in its first
// mapping, as hex: none when it has none there, or its header is not mapped.
void WriteBuildId(Writer &writer, const Module &module) noexcept
{
	Elf64_Ehdr header{};
	if (!InHeader(module, module.header, sizeof header))
		return;

	// NOLINTNEXTLINE(performance-no-int-to-ptr): the addresses are the mapping's, from the kernel.
	std::memcpy(&header, reinterpret_cast<const void *>(module.header), sizeof header);
	for (std::size_t index = 0; index < header.e_phnum; ++index)
	{
		Elf64_Phdr program{};
		const std::uintptr_t at = module.header + header.e_phoff + index * sizeof(Elf64_Phdr);
		if (!InHeader(module, at, sizeof program))
			return;

		// NOLINTNEXTLINE(performance-no-int-to-ptr)
		std::memcpy(&program, reinterpret_cast<const void *>(at), sizeof program);
		if (program.p_type != PT_NOTE)
			continue;
		std::uintptr_t note = module.bias + program.p_vaddr;
		const std::uintptr_t notesEnd = note + program.p_memsz;
		while (note + sizeof(Elf64_Nhdr) <= notesEnd && InHeader(module, note, sizeof(Elf64_Nhdr)))
		{
			Elf64_Nhdr head{};

			// NOLINTNEXTLINE(performance-no-int-to-ptr)
			std::memcpy(&head, reinterpret_cast<const void *>(note), sizeof head);
			const std::uintptr_t name = note + sizeof head;
			const std::uintptr_t description = name + ((head.n_namesz + 3U) & ~std::uintptr_t{3});
			note = description + ((head.n_descsz + 3U) & ~std::uintptr_t{3});
			if (head.n_type != kBuildIdNote || head.n_namesz != kGnuName.size() ||
			    !InHeader(module, name, kGnuName.size()) ||
			    // NOLINTNEXTLINE(performance-no-int-to-ptr)
			    std::memcmp(reinterpret_cast<const void *>(name), kGnuName.data(), kGnuName.size()) !=
			        0)
				continue;
			const std::size_t bytes = head.n_descsz < kBuildIdBytes ? head.n_descsz : kBuildIdBytes;
			if (!InHeader(module, description, bytes))
				return;
			writer.Text(" build-id ");
			for (std::size_t offset = 0; offset < bytes; ++offset)
			{
				// NOLINTNEXTLINE(performance-no-int-to-ptr)
				const auto byte = *reinterpret_cast<const std::uint8_t *>(description + offset);
				writer.Text(kHexDigits.substr(byte >> 4U, 1)).Text(kHexDigits.substr(byte & 0xFU, 1));
			}
			return;
		}
	}
}


// The report's bytes from the offset up to the end one.
void CopyToStderr(int report, off_t from, off_t to) noexcept
{
	while (from < to)
	{
		const auto want = std::min(g_scratch.read.size(), static_cast<std::size_t>(to - from));
		const ssize_t count = ::pread(report, g_scratch.read.data(), want, from);
		if (count < 0 && errno == EINTR)
			continue;
		if (count <= 0)
			return;
		WriteStderr(g_scratch.read.data(), static_cast<std::size_t>(count));
		from += count;
	}
}


void WriteCommandLine(Writer &writer) noexcept
{
	const int file = ::open("/proc/self/cmdline", O_RDONLY | O_CLOEXEC);
	if (file < 0)
		return;
	const ssize_t count = ::read(file, g_scratch.command.data(), g_scratch.command.size());
	::close(file);
	for (ssize_t at = 0; at < count; ++at)
	{
		const char character = g_scratch.command[static_cast<std::size_t>(at)];
		const bool last = at + 1 == count;
		if (character == '\0')
		{
			if (!last)
				writer.Text(" ");
		}
		else
			writer.Text(std::string_view{&character, 1});
	}
}


void WriteReport(int signal, const siginfo_t &info, const ucontext_t &context) noexcept
{
	const pid_t process = ::getpid();
	const auto thread = static_cast<pid_t>(::syscall(SYS_gettid));
	timespec now{};
	::clock_gettime(CLOCK_REALTIME, &now);

	// crash-20261113T102205Z-12345.txt, in the directory made as the handler was installed.
	Builder{g_scratch.reportPath.data(), g_scratch.reportPath.size()}
	    .Text({g_settings.directory.data(), Length(g_settings.directory.data())})
	    .Text("/crash-");
	{
		Builder file{
		    g_scratch.reportPath.data() + Length(g_scratch.reportPath.data()),
		    g_scratch.reportPath.size() - Length(g_scratch.reportPath.data())};
		WriteTime(file, now.tv_sec, true);
		file.Text("-").Decimal(static_cast<std::uint64_t>(process)).Text(".txt");
	}
	const int report =
	    ::open(g_scratch.reportPath.data(), O_RDWR | O_CREAT | O_TRUNC | O_CLOEXEC, S_IRUSR | S_IWUSR);

	// The file first, whole, and stderr after from it: a stderr whose reader has gone, or that is not
	// read, cannot cut the file short. With no file, or a disk too full for it, stderr is all there is.
	Writer writer{report};
	writer.Text("\nFatal signal ")
	    .Text(SignalName(signal))
	    .Text(" (")
	    .Decimal(static_cast<unsigned>(signal));
	writer.Text(")");
	if (const char *cause = Cause(info); *cause != '\0')
		writer.Text(", ").Text(cause);
	if (HasAddress(signal) && info.si_code != SI_USER && info.si_code != SI_TKILL)
		writer.Text(", at ").Hex(reinterpret_cast<std::uintptr_t>(info.si_addr));
	if (g_why[0] != '\0')
		writer.Text("\n").Text(g_why.data());
	writer.Text("\nThread ").Decimal(static_cast<std::uint64_t>(thread));
	std::array<char, 17> threadName{};
	if (::prctl(PR_GET_NAME, threadName.data(), 0, 0, 0) == 0)
		writer.Text(" '").Text(threadName.data()).Text("'");
	writer.Text(thread == process ? ", the main thread" : "").Text(", of process ");
	writer.Decimal(static_cast<std::uint64_t>(process)).Text("\nTime ");
	WriteTime(writer, now.tv_sec, false);
	writer.Text("\nBuild ").Text(g_settings.build.data()).Text("\nCommand ");
	WriteCommandLine(writer);
	const auto pc = static_cast<std::uintptr_t>(context.uc_mcontext.gregs[REG_RIP]);
	writer.Text("\nInstruction ").Hex(pc).Text("\n");

	// What cannot fail first: walking a damaged stack can fault, which ends the process here.
	writer.Flush();
	if (!writer.Lost())
	{
		// A failure here is not looked at: the frames' writes after it fail too, and are.
		constexpr std::string_view kTail = "\nThe log's tail:\n";
		const off_t head = ::lseek(report, 0, SEEK_END);
		(void)Core::WriteAll(report, kTail.data(), kTail.size());
		Core::WriteLogTail(report);
		writer.Omit(head, ::lseek(report, 0, SEEK_END));
	}

	// The frames from the handler's own up to the signal's are the handler's and the kernel's
	// trampoline: the report starts at the instruction the signal stopped, its frame 0. Where the
	// unwinder did not reach it, that instruction comes first, then every frame it found.
	const int count = ::backtrace(g_scratch.raw.data(), static_cast<int>(g_scratch.raw.size()));
	auto first = static_cast<std::size_t>(count);
	for (std::size_t index = 0; index < static_cast<std::size_t>(count); ++index)
		if (reinterpret_cast<std::uintptr_t>(g_scratch.raw[index]) == pc)
		{
			first = index;
			break;
		}
	g_scratch.frameCount = 0;
	g_scratch.moduleCount = 0;
	if (first == static_cast<std::size_t>(count))
	{
		g_scratch.frames[g_scratch.frameCount++] = Frame{pc, -1, 0};
		first = 0;
	}
	for (std::size_t index = first; index < static_cast<std::size_t>(count); ++index)
		if (g_scratch.frameCount < kMaxFrames)
			g_scratch.frames[g_scratch.frameCount++] =
			    Frame{reinterpret_cast<std::uintptr_t>(g_scratch.raw[index]), -1, 0};
	FindModules();

	writer.Text("\nFrames, as module+offset:\n");
	for (std::size_t index = 0; index < g_scratch.frameCount; ++index)
	{
		const Frame &frame = g_scratch.frames[index];
		writer.Text("  #").Decimal(index, 2).Text(" ").Hex(frame.address, 12).Text("  ");
		if (frame.module >= 0)
			writer.Text(g_scratch.modules[static_cast<std::size_t>(frame.module)].path.data())
			    .Text("+")
			    .Hex(frame.offset);
		else
			writer.Text("?");
		writer.Text("\n");
	}

	writer.Text("\nModules:\n");
	for (std::size_t module = 0; module < g_scratch.moduleCount; ++module)
	{
		writer.Text("  ").Text(g_scratch.modules[module].path.data());
		WriteBuildId(writer, g_scratch.modules[module]);
		writer.Text("\n");
	}

	writer.Flush();
	if (!writer.Lost())
	{
		writer.Text("\nThe crash report is ").Text(g_scratch.reportPath.data()).Text("\n");
		writer.Flush();
	}
	if (!writer.Lost() && ::fsync(report) != 0)
		writer.Lose(::lseek(report, 0, SEEK_END));
	if (writer.Lost())
	{
		writer.Text("\nThe crash report could not be written to ")
		    .Text(g_scratch.reportPath.data())
		    .Text("\n");
		return;
	}
	if (g_settings.symboliser[0] != '\0')
	{
		writer.Text("\nFrames, named by ").Text(g_settings.symboliser.data()).Text(":\n");
		writer.Flush();

		// A run of frames in one module at a time, in the stack's order, under its frame numbers.
		for (std::size_t run = 0; run < g_scratch.frameCount && !writer.Lost();)
		{
			const int module = g_scratch.frames[run].module;
			std::size_t end = run + 1;
			while (end < g_scratch.frameCount && g_scratch.frames[end].module == module)
				++end;
			if (module >= 0)
			{
				writer.Text("  #").Decimal(run, 2);
				if (end - run > 1)
					writer.Text(" to #").Decimal(end - 1, 2);
				writer.Text(":\n");
				writer.Flush();
				Symbolise(report, static_cast<std::size_t>(module), run, end);
			}
			run = end;
		}
	}

	// The file finished, its head and everything after the log's tail are copied to stderr.
	writer.Flush();
	if (!writer.Lost())
		writer.Echo(::lseek(report, 0, SEEK_END));
	::close(report);
}


// The time limit's: the process ends with the signal being reported, under its default action, as it
// would have without a handler. Unblocked, since a handler runs with its own signal blocked.
void OnTimeLimit(int /*alarm*/)
{
	struct sigaction fallback{};
	fallback.sa_handler = SIG_DFL;
	::sigaction(g_signal, &fallback, nullptr);
	sigset_t reported{};
	sigemptyset(&reported);
	sigaddset(&reported, g_signal);
	::raise(g_signal);
	::pthread_sigmask(SIG_UNBLOCK, &reported, nullptr);
}


void OnSignal(int signal, siginfo_t *pInfo, void *pContext)
{
	const auto thread = static_cast<pid_t>(::syscall(SYS_gettid));
	pid_t idle = 0;
	if (!g_reporting.compare_exchange_strong(idle, thread))
	{
		// A fault inside the handler ends the process as the signal would have; another thread's
		// waits for the report to end it.
		if (idle != thread)
			for (;;)
				::pause();
	}
	else
	{
		// A handler that hangs, a symboliser stuck on a lock, still lets the process end, of its
		// signal.
		g_signal = signal;
		struct sigaction alarm{};
		alarm.sa_handler = OnTimeLimit;
		sigemptyset(&alarm.sa_mask);
		::sigaction(SIGALRM, &alarm, nullptr);

		// A stderr whose reader has gone fails its writes rather than ending the process by SIGPIPE,
		// so the report is finished and the signal it is about raised.
		struct sigaction ignored{};
		ignored.sa_handler = SIG_IGN;
		::sigaction(SIGPIPE, &ignored, nullptr);
		::alarm(kTimeLimitSeconds);
		CallLast();
		WriteReport(signal, *pInfo, *static_cast<const ucontext_t *>(pContext));
	}

	// The default action, raised as the handler returns: a fault that returns runs its instruction
	// again, and an abort's raise did not return, so both end as they would have without a handler.
	struct sigaction fallback{};
	fallback.sa_handler = SIG_DFL;
	::sigaction(signal, &fallback, nullptr);
	::raise(signal);
}

// --- The signal handler ends here. ---


struct sigaction CrashAction() noexcept
{
	struct sigaction action{};
	action.sa_sigaction = OnSignal;
	action.sa_flags = SA_SIGINFO | SA_ONSTACK;
	sigemptyset(&action.sa_mask);
	return action;
}


[[noreturn]] void OnTerminate() noexcept
{
	std::string why{"std::terminate was called with no exception"};
	try
	{
		if (const std::exception_ptr exception = std::current_exception())
			std::rethrow_exception(exception);
	}
	catch (const std::exception &error)
	{
		why = std::format("An exception went uncaught: {}", error.what());
	}
	catch (...)
	{
		why = "An exception of a type that is not std::exception went uncaught";
	}
	Core::Log(Core::Severity::Fatal, kCrash, "{}", why);
	Core::FlushLogging();
	ReportAndAbort(why);
}
} // namespace


bool InstallCrashHandler(const CrashOptions &options)
{
	try
	{
		Core::CreateDirectoriesDurably(options.directory);
	}
	catch (const std::runtime_error &problem)
	{
		throw std::runtime_error(std::format("Crash handler: {}", problem.what()));
	}

	// After the directory, so a bad one is refused in a sanitised build as in any other.
	if (kSanitised)
	{
		Core::Log(
		    Core::Severity::Info, kCrash,
		    "No crash handler: the sanitiser reports fatal signals in this build");
		return false;
	}
	std::string symboliser;
	if (options.symbolise)
		symboliser = options.symboliser.empty() ? FindOnPath("addr2line") : options.symboliser.string();

	// The new settings are copied in with the signals blocked, so a crash on another thread meanwhile
	// does not read them half written.
	sigset_t all{};
	sigset_t before{};
	sigfillset(&all);
	pthread_sigmask(SIG_BLOCK, &all, &before);
	try
	{
		Copy(g_settings.directory, std::filesystem::absolute(options.directory).string(), "directory");
		Copy(g_settings.symboliser, symboliser, "symboliser");
		const std::string build = options.build.substr(0, g_settings.build.size() - 1);
		std::memcpy(g_settings.build.data(), build.c_str(), build.size() + 1);
	}
	catch (...)
	{
		pthread_sigmask(SIG_SETMASK, &before, nullptr);
		throw;
	}

	if (!g_installed)
	{
		// The first backtrace loads libgcc's unwinder, which allocates: done here, not in a handler.
		std::array<void *, 4> prime{};
		::backtrace(prime.data(), static_cast<int>(prime.size()));

		stack_t stack{};
		stack.ss_sp = g_stack.data();
		stack.ss_size = g_stack.size();
		::sigaltstack(&stack, nullptr);

		const struct sigaction action = CrashAction();
		for (const int number : kSignals)
			::sigaction(number, &action, nullptr);
		std::set_terminate(OnTerminate);
		g_installed = true;
	}
	pthread_sigmask(SIG_SETMASK, &before, nullptr);
	Core::Log(
	    Core::Severity::Debug, kCrash, "Crash reports go to {}{}", g_settings.directory.data(),
	    symboliser.empty() ? ", their frames unnamed" : ", their frames named by " + symboliser);
	return true;
}


void KeepAbortSignal() noexcept
{
	if (!g_installed)
		return;
	const struct sigaction action = CrashAction();
	::sigaction(SIGABRT, &action, nullptr);
}


// Not inlined, so the address it returns to is its caller's, where the report's frames begin.
[[gnu::noinline]] void ReportAndAbort(std::string_view why) noexcept
{
	if (g_installed)
	{
		// Another thread's crash is the one reported, and OnSignal waits for it to end the process.
		if (g_reporting == 0)
			Builder{g_why.data(), g_why.size()}.Text(why);
		ucontext_t context{};
		::getcontext(&context);
		context.uc_mcontext.gregs[REG_RIP] = reinterpret_cast<greg_t>(__builtin_return_address(0));
		siginfo_t info{};
		info.si_signo = SIGABRT;
		info.si_code = SI_KERNEL; // no process sent it
		OnSignal(SIGABRT, &info, &context);
	}

	// Where SIGABRT is blocked, or there is no handler.
	std::abort();
}


namespace
{
// Where nobody else has taken what asks the program to end.
void TakeAskedEnds() noexcept
{
	for (const int number : {SIGINT, SIGTERM, SIGHUP})
	{
		struct sigaction action{};
		::sigaction(number, nullptr, &action);
		if ((action.sa_flags & SA_SIGINFO) != 0 || action.sa_handler != SIG_DFL)
			continue;
		action.sa_handler = OnEnded;
		action.sa_flags = static_cast<int>(SA_RESETHAND | SA_NODEFER);
		::sigaction(number, &action, nullptr);
	}
}
} // namespace


void AtSuddenEnd(void (*last)() noexcept)
{
	const auto taken = std::ranges::find_if(
	    g_last,
	    [last](std::atomic<void (*)() noexcept> &slot)
	    {
		    void (*was)() noexcept = nullptr;
		    return slot.compare_exchange_strong(was, last) || was == last;
	    });
	if (taken == g_last.end())
		throw std::logic_error("Too many are to be called as the program is ended");
	TakeAskedEnds();
}


ThreadCrashStack::ThreadCrashStack()
{
	if (kSanitised)
		return;
	m_pStack = std::make_unique<std::byte[]>(kStackBytes);
	stack_t stack{};
	stack.ss_sp = m_pStack.get();
	stack.ss_size = kStackBytes;
	::sigaltstack(&stack, nullptr);
}


ThreadCrashStack::~ThreadCrashStack()
{
	if (!m_pStack)
		return;
	stack_t stack{};
	stack.ss_flags = SS_DISABLE;
	::sigaltstack(&stack, nullptr);
}


namespace
{
constexpr std::string_view kReportEnding = ".txt";
constexpr std::string_view kLogEnding = ".log";


// The crashes in the directory by name, crash-<UTC time>-<process id>, so in the order they were
// written, each with its report, or its log where it has none. A directory that is not there has none.
std::map<std::string, std::filesystem::path> CrashesIn(
    const std::filesystem::path &directory, std::error_code &error)
{
	std::map<std::string, std::filesystem::path> crashes;
	std::filesystem::directory_iterator entry{directory, error};
	if (error == std::errc::no_such_file_or_directory)
		error.clear();
	for (; !error && entry != std::filesystem::directory_iterator{}; entry.increment(error))
	{
		const std::filesystem::path &path = entry->path();
		const bool isReport = path.extension() == kReportEnding;
		if (!path.filename().string().starts_with("crash-") ||
		    (!isReport && path.extension() != kLogEnding))
			continue;
		const bool isFile = entry->is_regular_file(error);
		if (error)
			break;
		if (!isFile)
			continue;
		std::filesystem::path &named = crashes[path.stem().string()];
		if (named.empty() || isReport)
			named = path;
	}
	return crashes;
}


std::filesystem::path Beside(const std::filesystem::path &log, std::string_view ending)
{
	return log.parent_path() / (log.stem().string() + std::string{ending});
}


// Moves a crashed run's log to beside the report the run wrote, or under a name of its own where it
// wrote none, by when it was found, so it is newer than what has been named.
void KeepLog(
    const std::filesystem::path &log, const std::string &holder, const std::filesystem::path &crashes)
{
	if (!std::filesystem::exists(log))
		return;
	const std::string process = holder.substr(0, holder.find_first_not_of("0123456789"));
	std::string name = std::format(
	    "crash-{:%Y%m%dT%H%M%SZ}-{}",
	    std::chrono::floor<std::chrono::seconds>(std::chrono::system_clock::now()), process);
	std::error_code unlisted; // Then it has the name of its own.
	for (const auto &[crash, file] : CrashesIn(crashes, unlisted))
		if (crash.ends_with("-" + process) &&
		    !std::filesystem::exists(crashes / (crash + std::string{kLogEnding})))
			name = crash;
	std::filesystem::rename(log, crashes / (name + std::string{kLogEnding}));
}
} // namespace


std::vector<std::filesystem::path> TakeNewCrashReports(const std::filesystem::path &directory)
{
	std::error_code error;
	std::map<std::string, std::filesystem::path> crashes = CrashesIn(directory, error);

	// Marking what was listed as seen would pass over an older report that was not.
	if (error)
	{
		Core::Log(
		    Core::Severity::Warning, kCrash, "The crash reports in {} could not be listed: {}",
		    directory.string(), error.message());
		return {};
	}
	const std::filesystem::path mark = directory / kSeenReportsFile;
	std::string seen;
	if (std::ifstream in{mark}; in)
		std::getline(in, seen);
	seen = std::filesystem::path{seen}.stem().string();

	std::vector<std::filesystem::path> unseen;
	for (const auto &[name, file] : crashes)
		if (name > seen)
			unseen.push_back(file);
	while (crashes.size() > kKeptCrashes && crashes.begin()->first <= seen)
	{
		const std::string oldest = crashes.begin()->first;
		for (const std::string_view ending : {kReportEnding, kLogEnding})
			if (!std::filesystem::remove(directory / (oldest + std::string{ending}), error) && error)
				Core::Log(
				    Core::Severity::Warning, kCrash, "The old crash {} could not be removed: {}",
				    oldest, error.message());
		crashes.erase(crashes.begin());
	}
	if (unseen.empty())
		return unseen;
	try
	{
		const std::string newest = unseen.back().filename().string() + "\n";
		Core::WriteFileDurably(mark, newest);
	}
	catch (const std::exception &problem)
	{
		Core::Log(
		    Core::Severity::Warning, kCrash, "The crash reports are not marked seen: {}",
		    problem.what());
	}
	return unseen;
}


RunLog::RunLog(const std::filesystem::path &log, const std::filesystem::path &crashes)
{
	for (int run = 1; run <= kMostRunsAtOnce; ++run)
	{
		const std::filesystem::path path =
		    run == 1 ? log : Beside(log, std::format("-{}{}", run, log.extension().string()));
		const std::filesystem::path mark = Beside(path, ".running");
		if (m_lock && !std::filesystem::exists(mark))
			continue;

		// Read first: taking the lock writes this run's name over it.
		const std::string holder = Core::FileLock::HolderOf(mark);
		std::optional<Core::FileLock> lock = Core::FileLock::TryAcquire(mark);
		if (!lock)
			continue;
		if (!holder.empty())
			KeepLog(path, holder, crashes);
		if (m_lock)
		{
			ClearMark(mark.c_str());
			continue;
		}
		if (std::filesystem::exists(path))
			std::filesystem::rename(path, Beside(path, ".previous.log"));
		m_path = path;
		m_mark = mark;
		m_lock = std::move(lock);
	}
	if (!m_lock)
		throw std::runtime_error(
		    std::format("{} other runs have their logs beside {}", kMostRunsAtOnce, log.string()));
	Copy(g_mark, std::filesystem::absolute(m_mark).string(), "run's mark");
	TakeAskedEnds();
}


void RunLog::EndedAsAsked() const noexcept
{
	ClearMark(m_mark.c_str());
}

} // namespace Jettison::Platform
