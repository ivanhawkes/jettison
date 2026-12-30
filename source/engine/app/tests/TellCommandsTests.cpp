#include "TellCommands.h"

#include <jettison/console/Console.h>
#include <jettison/core/Log.h>
#include <jettison/test/Scratch.h>
#include <jettison/ui/UiSystem.h>
#include <jettison/vfs/FileSystem.h>

#include <doctest/doctest.h>

#include <filesystem>
#include <string>
#include <string_view>

using namespace Jettison;
using namespace Jettison::App;

namespace
{
constexpr Core::Category kTest{"tell_test"};


// What the console says to the line, its one line.
std::string Asked(Console::Console &console, std::string_view line)
{
	const std::vector<Console::ConsoleLine> lines = console.Ask(line);
	REQUIRE(lines.size() == 1);
	return lines.front().text;
}
} // namespace


TEST_CASE("Tell commands: where the game is and what its panels have, each as JSON on one line")
{
	Test::Scratch scratch{"tell-tests"};
	scratch.Put(
	    "base/ui/note.rml",
	    "<rml><head><style>body { font-family: Droid Sans; }</style></head>"
	    "<body><p>Dock\n at \"Ostra\"</p><button id=\"go\" class=\"chosen\">Go</button></body></rml>");
	Vfs::FileSystem files;
	files.AddMount({"assets", JETTISON_ASSET_SOURCE_DIR, false});
	files.AddMount({"base", scratch.Path("base"), false});
	Ui::UiSystem ui{files, 640, 480};
	ui.LoadFont("fonts/DroidSans.ttf");
	ui.Show(ui.LoadDocument("ui/note.rml"));
	ui.Update(0.0);
	Console::Console console;
	AddTellCommands(
	    console, [&ui] { return Now{"scene.yaml", 42, true, ui.ShownDocuments()}; },
	    [&ui] { return &ui; });

	CHECK(
	    Asked(console, "app.now") ==
	    R"({"scene": "scene.yaml", "step": 42, "paused": true, "documents": ["ui/note.rml"]})");
	CHECK(
	    Asked(console, "ui.elements ui/note.rml") ==
	    R"({"document": "ui/note.rml", "elements": [{"name": "body/p[1]", "kind": "p", )"
	    R"("text": "Dock at \"Ostra\""}, )"
	    R"({"name": "go", "kind": "button", "text": "Go", "enabled": true, "chosen": true}]})");
	CHECK(
	    Asked(console, "ui.press ui/note.rml go") ==
	    R"({"name": "go", "kind": "button", "text": "Go", "enabled": true, "chosen": true})");
	CHECK(
	    Asked(console, "ui.press ui/note.rml stay").ends_with("'stay' is no element of the document"));
	CHECK(Asked(console, "ui.elements").ends_with("takes a document that app.now tells of"));
}


TEST_CASE("Tell commands: a panel is refused in words by a run with no UI")
{
	Console::Console console;
	AddTellCommands(console, [] { return Now{}; }, [] { return nullptr; });
	CHECK(Asked(console, "ui.elements ui/note.rml") == "ui.elements: this run has no UI");
	CHECK(Asked(console, "ui.press ui/note.rml go") == "ui.press: this run has no UI");
}


TEST_CASE("Tell commands: the log is told from a line on, with the next to ask for and what is gone")
{
	Console::Console console{4};
	console.CaptureLog();
	AddTellCommands(console, [] { return Now{}; }, [] { return nullptr; });
	Core::Log(Core::Severity::Warning, kTest, "one");

	// The line asked by is itself one of the console's, and the answer another, but neither is the log.
	CHECK(
	    Asked(console, "console.log") ==
	    R"({"next": 2, "dropped": 0, "lines": [{"number": 0, "severity": "warning", )"
	    R"("category": "tell_test", "text": "one"}]})");
	CHECK(Asked(console, "console.log 2") == R"({"next": 4, "dropped": 0, "lines": []})");

	for (const char *text : {"two", "three", "four", "five"})
		Core::Log(Core::Severity::Info, kTest, "{}", text);
	CHECK(
	    Asked(console, "console.log 4") ==
	    R"({"next": 10, "dropped": 2, "lines": [)"
	    R"({"number": 6, "severity": "info", "category": "tell_test", "text": "three"}, )"
	    R"({"number": 7, "severity": "info", "category": "tell_test", "text": "four"}, )"
	    R"({"number": 8, "severity": "info", "category": "tell_test", "text": "five"}]})");

	CHECK(Asked(console, "console.log 99") == "console.log: there is no line 99 yet: the next is 12");
	CHECK(Asked(console, "console.log x") == "console.log: takes the number of a line");
}
