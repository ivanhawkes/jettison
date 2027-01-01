#include "../src/ModActions.h"
#include "../src/Settings.h"

#include <jettison/console/Console.h>
#include <jettison/input/ShellActions.h>
#include <jettison/script/ScriptHost.h>
#include <jettison/test/LogCapture.h>
#include <jettison/test/Scratch.h>

#include <doctest/doctest.h>

#include <algorithm>
#include <filesystem>
#include <format>
#include <initializer_list>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

using namespace Jettison;
using Input::Keys::Character;

namespace
{
using Lines = std::vector<std::string>;

// A run of the shell's input, console and settings, a game's key on J, and the mods given.
struct Run
{
	Input::InputSystem input;
	Console::Console console;
	App::Settings settings;
	Input::ActionId jump{};
	std::optional<App::ModActions> mods;

	// What the scripts were told: "<script> <action> <values...>".
	Lines told;


	Run(const std::filesystem::path &file, const std::vector<Script::ScriptAction> &actions)
	    : settings{file}
	{
		Input::DefineShellActions(input);
		input.PushContext(Input::kModContext);
		input.PushContext("shell");
		input.DefineContext("walk");
		jump = input.DefineAction("jump", Input::ActionType::Button);
		input.Bind("walk", jump, {Character('j')});
		input.PushContext("walk");
		console.RegisterCommand("save", "", [](Console::Console &, std::span<const std::string>) {});
		settings.Load(input);
		mods.emplace(
		    input, settings, console, actions,
		    [this](std::string_view script, const Script::ActionPressed &pressed)
		    {
			    std::string line = std::format("{} {}", script, pressed.name);
			    for (const Script::ScreenArgument &value : pressed.arguments)
				    line += std::format(" {}={}", value.text, value.number);
			    told.push_back(std::move(line));
		    });
	}


	std::string Bind(std::initializer_list<const char *> words)
	{
		const Lines arguments{words.begin(), words.end()};
		const App::BindResult result = App::Bind(input, arguments);
		settings.Save(input);
		return result.message;
	}


	void Press(Input::InputCode key)
	{
		// The poll after a context is pushed gives no press edge.
		input.Poll();
		for (const bool down : {true, false})
		{
			input.SetButton(key, down);
			input.Poll();
			mods->Poll();
		}
	}


	Lines Ask(std::string_view line)
	{
		Lines lines;
		for (const Console::ConsoleLine &each : console.Ask(line))
			lines.push_back(each.text);
		return lines;
	}
};

const std::vector<Script::ScriptAction> kMeter{
    {"mod:meter", "meter", "toggle"}, {"mod:meter", "meter", "colour"}};
} // namespace


TEST_CASE(
    "Mod actions: a key the player gives a mod's action is heard by its script, and is there again")
{
	const Test::Scratch scratch{"mod-actions-tests"};
	const std::filesystem::path file = scratch.Path("settings.yaml");
	{
		Run run{file, kMeter};
		run.Press(Character('m'));
		CHECK(run.told.empty());
		CHECK(run.Bind({"mods", "meter.toggle"}) == "mods.meter.toggle is on nothing");
		CHECK(run.Bind({"mods", "meter.toggle", "Key.M"}) == "mods.meter.toggle is Key.M");
		run.Press(Character('m'));
		CHECK(run.told == Lines{"meter toggle"});
	}

	// A run without the mod, in which the player changes something else.
	{
		Run run{file, {}};
		CHECK(run.Bind({"walk", "jump", "Key.K"}) == "walk.jump is Key.K");
	}
	Run run{file, kMeter};
	run.Press(Character('m'));
	CHECK(run.told == Lines{"meter toggle"});
}


TEST_CASE(
    "Mod actions: a binding refused says what has the key, and one the game takes says whose it was")
{
	const Test::Scratch scratch{"mod-actions-tests"};
	const std::filesystem::path file = scratch.Path("settings.yaml");
	{
		Run run{file, kMeter};
		CHECK_THROWS_WITH_AS(
		    run.Bind({"mods", "meter.toggle", "Key.J"}), doctest::Contains("which walk.jump has"),
		    std::runtime_error);
		CHECK_THROWS_WITH_AS(
		    run.Bind({"mods", "meter.toggle", "Key.F1"}),
		    doctest::Contains("which shell.toggle_ui has"), std::runtime_error);
		CHECK(run.Bind({"mods", "meter.toggle"}) == "mods.meter.toggle is on nothing");
		run.Bind({"mods", "meter.toggle", "Key.M"});
		CHECK(
		    run.Bind({"walk", "jump", "Key.M"}) ==
		    "walk.jump is Key.M; mods.meter.toggle is Key.M, and gives Key.M up to walk.jump");
		run.Press(Character('m'));
		CHECK(run.told.empty());
	}

	// Kept so, it is said as the next run starts, and is the mod's again once the game gives it back.
	const Test::LogCapture said{"mods"};
	Run run{file, kMeter};
	CHECK(said.Contains("mods.meter.toggle is Key.M, and gives Key.M up to walk.jump"));
	App::Unbind(run.input, Lines{"walk", "jump"});
	run.Press(Character('m'));
	CHECK(run.told == Lines{"meter toggle"});
}


TEST_CASE(
    "Mod actions: the console lists them with the game's, and does by the mod's name what its keys do")
{
	const Test::Scratch scratch{"mod-actions-tests"};
	std::vector<Script::ScriptAction> actions = kMeter;
	actions.push_back({"mod:meter", "second", "toggle"});
	actions.push_back({"mod:save", "save", "now"});
	actions.push_back({"mod:trade-ledger", "ledger", "open"});
	const Test::LogCapture said{"mods"};
	Run run{scratch.Path("settings.yaml"), actions};
	run.Bind({"mods", "meter.toggle", "Key.M"});
	CHECK(run.Ask("meter") == Lines{"mods.meter.toggle is Key.M", "mods.meter.colour is on nothing"});
	run.Ask("meter toggle");
	run.Ask("meter colour 2 \"dark red\"");
	run.Ask("trade_ledger open");
	CHECK(
	    run.told ==
	    Lines{"meter toggle", "second toggle", "meter colour 2=2 dark red=0", "ledger open"});
	CHECK(
	    run.Ask("meter fly").back().find("the mod 'meter' has no action 'fly': toggle, colour") !=
	    std::string::npos);
	CHECK(
	    run.Ask("meter toggle 1 2 3 4 5 6 7 8 9").back().find("8 values at most") != std::string::npos);

	// A mod by the name of a command of the program's does not take it, and keeps its keys.
	CHECK(said.Contains(
	    "The mod 'save' goes without a console command: Console: 'save' is already taken"));
	run.Bind({"mods", "save.now", "Key.N"});
	run.Press(Character('n'));
	CHECK(run.told.back() == "save now");

	// The mods' are after the game's, and a context's are listed alone.
	const Lines all = App::ListBindings(run.input);
	CHECK(all.back() == "mods.trade_ledger.open is on nothing");
	CHECK(
	    std::ranges::find(all, "walk.jump is Key.J") <
	    std::ranges::find(all, "mods.meter.toggle is Key.M"));
	CHECK(App::ListBindings(run.input, "walk") == Lines{"walk.jump is Key.J"});
	CHECK_THROWS_WITH_AS(
	    App::ListBindings(run.input, "sail"), doctest::Contains("there is no context 'sail'"),
	    std::runtime_error);
}


TEST_CASE(
    "Mod actions: a mod whose name is as another's in the settings goes without the action, and says "
    "so")
{
	const Test::Scratch scratch{"mod-actions-tests"};
	scratch.Put("settings.yaml", "input:\n  mods:\n    meter:\n      toggle: Key.Banana\n");
	const Test::LogCapture said;
	Run run{
	    scratch.Path("settings.yaml"),
	    {{"mod:meter", "meter", "toggle"}, {"mod:a-b", "one", "open"}, {"mod:a_b", "two", "open"}}};
	CHECK(said.Contains("The mod 'a_b' goes without its action 'open'"));

	// A binding that is none leaves the mods' on nothing and the game's as they were, and is kept
	// aside.
	CHECK(said.Contains("The mods' actions are on nothing"));
	CHECK(run.Bind({"mods", "meter.toggle", "Key.M"}) == "mods.meter.toggle is Key.M");
	CHECK(std::filesystem::exists(scratch.Path("settings.yaml.unread")));
}


TEST_CASE(
    "Mod actions: a mod that goes while the game runs keeps its keys, which do nothing until it is "
    "back")
{
	const Test::Scratch scratch{"mod-actions-tests"};
	Run run{scratch.Path("settings.yaml"), {}};
	run.mods->Take(kMeter);
	CHECK(run.Bind({"mods", "meter.toggle", "Key.M"}) == "mods.meter.toggle is Key.M");
	run.Press(Character('m'));
	CHECK(run.told == Lines{"meter toggle"});
	CHECK(run.Ask("meter").size() == 2);

	run.mods->Take({});
	run.Press(Character('m'));
	CHECK(run.told.size() == 1);
	const Lines off = run.Ask("meter");
	REQUIRE(off.size() == 1);
	CHECK(off[0].find("the mod 'meter' is off") != std::string::npos);

	run.mods->Take(kMeter);
	run.Press(Character('m'));
	run.Ask("meter toggle");
	CHECK(run.told == Lines{"meter toggle", "meter toggle", "meter toggle"});
}
