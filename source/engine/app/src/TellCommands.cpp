#include "TellCommands.h"

#include <format>
#include <optional>
#include <span>
#include <stdexcept>
#include <utility>

#include <jettison/console/Console.h>
#include <jettison/core/Log.h>
#include <jettison/core/Text.h>
#include <jettison/reflect/Reflect.h>
#include <jettison/serialise/Json.h>
#include <jettison/ui/UiSystem.h>

namespace Jettison::App
{
namespace
{
// What ui.elements tells.
struct ToldDocument
{
	std::string document;
	std::vector<Ui::ElementInfo> elements;
};

struct ToldLine
{
	std::uint64_t number{0};
	Core::Severity severity{Core::Severity::Info};
	std::string category;
	std::string text;
};

// What console.log tells.
struct ToldLog
{
	// What to ask for the next time.
	std::uint64_t next{0};

	// The console's lines, of every kind, that were asked for and are kept no more.
	std::uint64_t dropped{0};
	std::vector<ToldLine> lines;
};


void RegisterToldTypes()
{
	static const bool registered = []
	{
		using Core::Severity;
		Reflect::RegisterEnum<Severity>("Core.Severity")
		    .Value<Severity::Trace>("trace")
		    .Value<Severity::Debug>("debug")
		    .Value<Severity::Info>("info")
		    .Value<Severity::Warning>("warning")
		    .Value<Severity::Error>("error")
		    .Value<Severity::Fatal>("fatal");
		Reflect::RegisterType<Now>("Shell.Now")
		    .Field<&Now::scene>("scene")
		    .Field<&Now::step>("step")
		    .Field<&Now::paused>("paused")
		    .Field<&Now::documents>("documents");
		Reflect::RegisterType<Ui::ElementInfo>("Ui.ElementInfo")
		    .Field<&Ui::ElementInfo::name>("name")
		    .Field<&Ui::ElementInfo::kind>("kind")
		    .Field<&Ui::ElementInfo::text>("text")
		    .Field<&Ui::ElementInfo::value>("value")
		    .Field<&Ui::ElementInfo::enabled>("enabled")
		    .Field<&Ui::ElementInfo::chosen>("chosen");
		Reflect::RegisterType<ToldDocument>("Shell.ToldDocument")
		    .Field<&ToldDocument::document>("document")
		    .Field<&ToldDocument::elements>("elements");
		Reflect::RegisterType<ToldLine>("Shell.ToldLine")
		    .Field<&ToldLine::number>("number")
		    .Field<&ToldLine::severity>("severity")
		    .Field<&ToldLine::category>("category")
		    .Field<&ToldLine::text>("text");
		Reflect::RegisterType<ToldLog>("Shell.ToldLog")
		    .Field<&ToldLog::next>("next")
		    .Field<&ToldLog::dropped>("dropped")
		    .Field<&ToldLog::lines>("lines");
		return true;
	}();
	(void)registered;
}


ToldLog LogFrom(const Console::Console &console, std::uint64_t number)
{
	Console::NumberedLines from = console.LinesFrom(number);
	if (from.first < number)
		throw std::invalid_argument{
		    std::format("there is no line {} yet: the next is {}", number, from.first)};
	ToldLog told{.next = from.first, .dropped = from.first - number, .lines = {}};
	for (Console::ConsoleLine &line : from.lines)
	{
		// The log alone: what a command printed was its asker's, and an answer of this one's would be
		// told again, whole, in the next.
		if (line.kind == Console::ConsoleLine::Kind::Log)
			told.lines.push_back(
			    {told.next, line.severity, std::move(line.category), std::move(line.text)});
		++told.next;
	}
	return told;
}
} // namespace


void AddTellCommands(
    Console::Console &console, std::function<Now()> now, std::function<Ui::UiSystem *()> ui)
{
	RegisterToldTypes();
	const auto needed = [ui = std::move(ui)]() -> Ui::UiSystem &
	{
		Ui::UiSystem *const pUi = ui();
		if (pUi == nullptr)
			throw std::runtime_error{"this run has no UI"};
		return *pUi;
	};
	console.RegisterCommand(
	    "app.now",
	    "Tells the scene, the world's step, whether it is paused and the UI documents shown, as JSON",
	    [now = std::move(now)](Console::Console &to, std::span<const std::string>)
	    { to.Print(Serialise::ToJson(now())); });
	console.RegisterCommand(
	    "ui.elements",
	    "Tells what there is to read and to use in a UI document that is shown, as JSON: ui.elements "
	    "<document>",
	    [needed](Console::Console &to, std::span<const std::string> arguments)
	    {
		    if (arguments.size() != 1)
			    throw std::invalid_argument{"takes a document that app.now tells of"};
		    to.Print(Serialise::ToJson(ToldDocument{arguments[0], needed().Elements(arguments[0])}));
	    });
	console.RegisterCommand(
	    "ui.press",
	    "Clicks an element of a UI document, by the names ui.elements tells, which does all that it "
	    "does for the player, and tells what was pressed: ui.press <document> <element>",
	    [needed](Console::Console &to, std::span<const std::string> arguments)
	    {
		    if (arguments.size() != 2)
			    throw std::invalid_argument{
			        "takes a document, and an element that ui.elements tells of"};
		    to.Print(Serialise::ToJson(needed().Press(arguments[0], arguments[1])));
	    });
	console.RegisterCommand(
	    "console.log",
	    "Tells the log from a line on, or all that is kept of it, as JSON, with the number to ask for "
	    "next: console.log [number]",
	    [](Console::Console &to, std::span<const std::string> arguments)
	    {
		    const std::optional<std::uint64_t> number =
		        arguments.empty() ? 0 : Core::ParseNumber<std::uint64_t>(arguments[0]);
		    if (arguments.size() > 1 || !number)
			    throw std::invalid_argument{"takes the number of a line"};
		    to.Print(Serialise::ToJson(LogFrom(to, *number)));
	    });
}
} // namespace Jettison::App
