#pragma once

#include <entt/entt.hpp>

#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <map>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include <jettison/core/Log.h>

namespace Jettison::Console
{
// One line of the console's view: a log message, a command echoed, or a command's output.
struct ConsoleLine
{
	enum class Kind : std::uint8_t
	{
		Log,
		Input,
		Output,
		Error,
	};

	Kind kind{Kind::Output};
	Core::Severity severity{Core::Severity::Info};
	std::string category;
	std::string text;
};

// Lines in the order they were added, each numbered from 0 as it was.
struct NumberedLines
{
	// The first's number, or the next to be added's where there are none.
	std::uint64_t first{0};
	std::vector<ConsoleLine> lines;
};

// Where Up and Down have got to in a console's history.
struct HistoryWalk
{
	// Counted back from the newest line; -1 is the line being typed.
	int index{-1};

	// The line being typed when the walk left it, given back when it returns.
	std::string typed;
};

// The developer console: the log, commands, console variables bound through reflection, history
// and completion. It draws nothing, so the CPU engine has it too; the dev tools put it on screen
// with ImGui (devtools/Views.h), and the tests drive it as text.
//
// A line is a command or a variable followed by arguments, separated by spaces; an argument in
// double quotes may hold spaces, and \" and \\ inside quotes are a quote and a backslash. A
// variable alone prints its value; a variable and one argument sets it. A command that throws
// prints the error: the console is a tool, and a mistyped command does not end the run.
//
// Main thread only, apart from the log capture, which takes messages from any thread.
class Console
{
  public:
	using Command = std::function<void(Console &, std::span<const std::string> arguments)>;

	// Keeps the most recent `capacity` lines. Registers help, clear and vars.
	explicit Console(std::size_t capacity = 2000);

	~Console();

	Console(const Console &) = delete;

	Console &operator=(const Console &) = delete;

	// From now on, every log message at or above the log's minimum is a line too.
	void CaptureLog();

	// Names are letters, digits, underscores and dots. Throws std::logic_error for a name that is
	// not valid or is taken by a command or a variable.
	void RegisterCommand(std::string name, std::string help, Command run);

	// Every field of the object registered with Reflect that carries Attribute::Console, as the
	// variable "<prefix>.<field>". The console refers to the object, which outlives it. A field
	// is a bool, an integer, a float, a double, a std::string or an enumeration registered with
	// Reflect; another type throws std::logic_error, as a name already taken does.
	template <typename T> void BindVariables(std::string_view prefix, T &object)
	{
		BindReference(prefix, entt::forward_as_meta(object));
	}

	void Execute(std::string_view line);

	// Executes the line and gives what it added after its echo: what it printed, and the log meanwhile.
	std::vector<ConsoleLine> Ask(std::string_view line);

	void Print(std::string text);

	void PrintError(std::string text);

	void Clear();

	// A copy, since the log capture may be adding to them.
	std::vector<ConsoleLine> Lines() const;

	// The lines from that number on. They begin at a greater one where some were dropped or cleared,
	// and at a lesser only where that line is yet to come.
	NumberedLines LinesFrom(std::uint64_t number) const;

	// Every error printed, those since dropped or cleared included, and the newest one's text: what
	// a line printed is told by these, however many lines it printed after its error.
	std::uint64_t ErrorsPrinted() const;

	std::string LastError() const;

	// Lines executed, oldest first, without a repeat of the line before.
	const std::vector<std::string> &History() const
	{
		return m_history;
	}

	// The commands and variables whose names start with the prefix, sorted.
	std::vector<std::string> Complete(std::string_view prefix) const;

	// The line with its first word extended as far as every candidate agrees, and a space after
	// it if only one candidate is left. Arguments are not completed.
	std::string CompleteLine(std::string_view line) const;

	// The Tab key on the line being typed: the line completed (CompleteLine), or where that adds
	// nothing, the line as it was, with the candidates printed when there is more than one.
	std::string Tab(std::string_view line);

	// The arrow keys over the history: the walk moved by the step (1 is Up, an older line, and -1 is
	// Down), and the line it shows; nothing when it cannot move, so what is typed stays. Leaving the
	// line being typed, current, keeps it in the walk, and Down past the newest line gives it back.
	std::optional<std::string> Recall(HistoryWalk &walk, int step, std::string_view current) const;

	// A variable's value as text, or nothing for a name that is not a variable.
	std::optional<std::string> Value(std::string_view variable) const;

  private:
	struct Variable
	{
		entt::meta_any object;
		entt::meta_data field;
	};
	struct Registered
	{
		std::string help;
		Command run;
	};

	void BindReference(std::string_view prefix, entt::meta_any object);

	void CheckName(std::string_view name) const;

	void Add(ConsoleLine line);

	void RunVariable(
	    const std::string &name, Variable &variable, std::span<const std::string> arguments);

	std::size_t m_capacity;
	mutable std::mutex m_linesMutex;
	std::deque<ConsoleLine> m_lines;

	// Every line added, those since dropped or cleared included.
	std::uint64_t m_linesAdded{};
	std::uint64_t m_errorsPrinted{};
	std::string m_lastError;
	std::optional<Core::LogCallbackId> m_logCallback;

	// Ordered, for help, vars and completion in name order.
	std::map<std::string, Registered, std::less<>> m_commands;
	std::map<std::string, Variable, std::less<>> m_variables;
	std::vector<std::string> m_history;
};

// The words of a line, as Execute splits it; nothing for an unterminated quote.
std::optional<std::vector<std::string>> SplitLine(std::string_view line);
} // namespace Jettison::Console
