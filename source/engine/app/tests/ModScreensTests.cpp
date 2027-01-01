#include "GlfwInput.h"
#include "HudPanels.h"
#include "ModScreens.h"

#include <jettison/core/Config.h>
#include <jettison/script/ScriptDefinition.h>
#include <jettison/script/ScriptHost.h>
#include <jettison/sim/DefinitionRegistry.h>
#include <jettison/sim/Events.h>
#include <jettison/test/Checks.h>
#include <jettison/test/LogCapture.h>
#include <jettison/test/Scratch.h>
#include <jettison/vfs/FileSystem.h>

#include "TestTypes.h"

#include <GLFW/glfw3.h>
#include <doctest/doctest.h>

#include <array>
#include <filesystem>
#include <format>
#include <fstream>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

using namespace Jettison;

namespace
{
constexpr std::string_view kWindow = "ui/loot/loot.rml";
constexpr const char *kShown = "@loot/ui/loot/loot.rml";
constexpr std::array<const char *, 2> kLanguages{"c", "rs"};
constexpr bool kAsked = true;
constexpr double kFrame = 1.0 / 60.0;

using Names = std::vector<std::string>;

// The test mod beside another, on a UI and with the scripts of both, and no world.
struct Fixture
{
	Test::Scratch scratch{"mod-screens-tests"};
	Vfs::FileSystem files;
	Test::LogCapture log;
	std::optional<Ui::UiSystem> ui;
	std::optional<Script::ScriptHost> scripts;
	Core::Config settings;
	std::optional<App::HudPanels> panels;
	std::optional<App::ModScreens> screens;
	App::UiKeys keys;
	double seconds{0.0};


	explicit Fixture(const char *language)
	{
		ScriptTest::RegisterTypes();
		std::filesystem::copy(
		    std::filesystem::path{JETTISON_TEST_MODS_DIR} / "loot", scratch.Path("loot"),
		    std::filesystem::copy_options::recursive);
		std::filesystem::create_directories(scratch.Path("loot/scripts"));
		std::filesystem::copy_file(
		    std::filesystem::path{JETTISON_TEST_MOD_SCRIPTS} / std::format("loot-{}.wasm", language),
		    scratch.Path("loot/scripts/loot.wasm"));

		// With an event of the suite's own, as a game has them, which the mod has a handler for.
		std::ofstream{scratch.Path("loot/defs/scripts/loot.yaml"), std::ios::app}
		    << "  - {event: Test.Ping, function: on_called}\n";
		scratch.Put("other/ui/other.rml", "<rml><head/><body/></rml>");
		scratch.Put("base/ui/game.rml", "<rml><head/><body/></rml>");
		scratch.Put("user/ui/own.rml", "<rml><head/><body/></rml>");
		files.AddMount({"engine", JETTISON_ASSET_SOURCE_DIR, false});
		files.AddMount({"base", scratch.Path("base"), false});
		files.AddMount({"mod:loot", scratch.Path("loot"), false});
		files.AddMount({"mod:other", scratch.Path("other"), false});
		files.AddMount({"user", scratch.Path("user"), true});
		ui.emplace(files, 1280, 720);
		ui->LoadFont("fonts/Roboto-Medium.ttf");
		ui->SetLanguage("en");
		scripts.emplace(files);
		Sim::DefinitionRegistry definitions{files};
		Script::LoadDefinitions(definitions);
		REQUIRE(scripts->LoadAll(definitions) == 1);
		App::RegisterArrangeScreenTypes();
		panels.emplace(*ui, settings, [] {});
		screens.emplace(*ui, files, *scripts, *panels);
		Frame();
	}


	// A frame of the shell's: what waits for the scripts, and the UI laid out.
	void Frame()
	{
		screens->Deliver(seconds += kFrame);
		ui->Update(seconds);
	}


	// A key's event as the window has it, repeated while it is held, and its character after it.
	void Key(int key, char character = '\0')
	{
		App::WindowEvent event;
		event.code = key;
		event.pressed = true;
		Feed(event);
		if (character == '\0')
			return;
		App::WindowEvent text;
		text.kind = App::WindowEvent::Kind::Text;
		text.character = static_cast<char32_t>(character);
		Feed(text);
	}


	void Release(int key)
	{
		App::WindowEvent event;
		event.code = key;
		Feed(event);
	}


	void Feed(const App::WindowEvent &event)
	{
		if (std::exchange(m_passes, ui->KeyboardPasses()) != ui->KeyboardPasses())
			keys.Withhold();
		if (App::GivenToUi(event, false, keys))
			App::FeedRml(*ui, event, glm::dvec2{1.0});
	}


	// The goods in the window's rows, as they are drawn.
	Names Goods() const
	{
		Names goods;
		for (const Ui::ElementInfo &element : ui->Elements(kShown))
			if (element.name.starts_with("good-"))
				goods.push_back(element.text);
		return goods;
	}


	std::string Value(std::string_view element) const
	{
		for (const Ui::ElementInfo &each : ui->Elements(kShown))
			if (each.name == element)
				return each.value.value_or(each.text);
		return "none";
	}


	void Called(bool asked)
	{
		screens->Dispatch(Sim::SimEvent{1, entt::meta_any{ScriptTest::Ping{}}}, asked);
	}

  private:
	std::uint64_t m_passes{0};
};

const Script::ScreenOwner kLoot{"loot", "mod:loot"};
} // namespace


TEST_CASE(
    "Mod screens: a window opened by a press is typed in at once, with W held, and its rows follow")
{
	for (const char *language : kLanguages)
	{
		CAPTURE(language);
		Fixture fixture{language};
		fixture.Key(GLFW_KEY_W, 'w');
		fixture.screens->Press("loot", "open", {});
		fixture.Frame();
		REQUIRE(fixture.ui->ShownDocuments() == Names{kShown});
		CHECK(fixture.ui->ModHasKeyboard());
		CHECK(fixture.ui->WantsKeyboard());
		CHECK(fixture.Goods().size() == 6);

		// W's repeats are not typed, and another key is while it is down.
		fixture.Key(GLFW_KEY_W, 'w');
		fixture.Key(GLFW_KEY_W, 'w');
		CHECK(fixture.Value("filter").empty());
		const std::array<std::pair<char, Names>, 3> typed{
		    {{'c', {"copper wire", "copper sheet", "cobalt", "sailcloth"}},
		     {'o', {"copper wire", "copper sheet", "cobalt"}},
		     {'p', {"copper wire", "copper sheet"}}}};
		for (const auto &[letter, rows] : typed)
		{
			fixture.Key(letter - 'a' + GLFW_KEY_A, letter);
			fixture.Frame();
			CHECK(fixture.Goods() == rows);
			CHECK(fixture.ui->WantsKeyboard());
		}
		CHECK(fixture.Value("filter") == "cop");
		fixture.Release(GLFW_KEY_W);
		fixture.Key(GLFW_KEY_W, 'w');
		CHECK(fixture.Value("filter") == "copw");
		CHECK(fixture.scripts->Scripts().front().traps == 0);
	}
}


TEST_CASE(
    "Mod screens: a window opened at an event has the keyboard if the player asked, and else waits")
{
	for (const char *language : kLanguages)
	{
		CAPTURE(language);
		Fixture asked{language};
		asked.Called(kAsked);
		CHECK(asked.ui->ModHasKeyboard());
		asked.Key(GLFW_KEY_T, 't');
		asked.Frame();
		CHECK(asked.Goods() == Names{"copper sheet", "cobalt", "sailcloth", "tin sheet"});
	}
	Fixture fixture{"c"};
	fixture.Called(!kAsked);
	fixture.Frame();
	CHECK_FALSE(fixture.ui->ModHasKeyboard());
	fixture.Key(GLFW_KEY_W, 'w');
	fixture.Frame();
	CHECK(fixture.Value("filter").empty());

	// The sign says that it waits, and goes once it has the keyboard.
	CHECK(fixture.ui->ShownDocuments() == Names{kShown, "ui/window-waits.rml"});
	CHECK(
	    fixture.screens->Describe() ==
	    Names{"loot: ui/loot/loot.rml of the mod loot, over the game, waiting for the keyboard"});
	CHECK(fixture.ui->TakeKeyboard());
	fixture.Key(GLFW_KEY_W, 'w');
	fixture.Key(GLFW_KEY_B, 'b');
	fixture.Frame();
	CHECK(fixture.Value("filter") == "b");
	CHECK(fixture.ui->ShownDocuments() == Names{kShown});
	CHECK(
	    fixture.screens->Describe() ==
	    Names{"loot: ui/loot/loot.rml of the mod loot, over the game, with the keyboard"});

	// Open already, it is given the keyboard as the player asks for it again.
	fixture.ui->ReturnKeyboard();
	fixture.Called(!kAsked);
	CHECK_FALSE(fixture.ui->ModHasKeyboard());
	fixture.Called(kAsked);
	CHECK(fixture.ui->ModHasKeyboard());
}


TEST_CASE("Mod screens: a window opened by itself has the keyboard where the player lets that mod's")
{
	Fixture fixture{"c"};
	fixture.screens->LetKeyboard({"mod:another"});
	fixture.Called(!kAsked);
	CHECK_FALSE(fixture.ui->ModHasKeyboard());
	fixture.screens->LetKeyboard({"mod:loot"});
	fixture.Called(!kAsked);
	CHECK(fixture.ui->ModHasKeyboard());
}


TEST_CASE(
    "Mod screens: the test mod shows a list, hears a press and a typed word, and closes its window")
{
	for (const char *language : kLanguages)
	{
		CAPTURE(language);
		Fixture fixture{language};
		fixture.screens->Press("loot", "open", {});
		fixture.Frame();
		CHECK(fixture.Value("offer-2") == "0");
		fixture.ui->Press(kShown, "choose-2");
		fixture.Frame();
		CHECK(fixture.Value("chosen") == "cobalt");

		// Tab from the filter goes through the rows' buttons to the offer.
		for (int field = 0; field < 7; ++field)
			fixture.ui->Key(Rml::Input::KI_TAB, true, 0);
		fixture.Key(GLFW_KEY_BACKSPACE);
		fixture.Release(GLFW_KEY_BACKSPACE);
		fixture.Key(GLFW_KEY_1, '1');
		fixture.Key(GLFW_KEY_2, '2');
		fixture.Frame();
		CHECK(fixture.Value("offer").starts_with("12"));
		fixture.ui->Press(kShown, "bid");
		fixture.Frame();
		CHECK(fixture.Value("offer-2").starts_with("12"));

		// And its panel has the offer, with the window's keyboard where it was.
		CHECK(fixture.ui->ShownDocuments() == Names{kShown, "@loot/ui/loot/offers.rml"});
		const std::vector<Ui::ElementInfo> offers = fixture.ui->Elements("@loot/ui/loot/offers.rml");
		const auto name = std::ranges::find(offers, "name-0", &Ui::ElementInfo::name);
		REQUIRE(name != offers.end());
		CHECK(name->text == "cobalt");
		CHECK(fixture.ui->ModHasKeyboard());
		CHECK(
		    fixture.screens->Describe() ==
		    Names{
		        "loot: ui/loot/loot.rml of the mod loot, over the game, with the keyboard",
		        "loot: ui/loot/offers.rml of the mod loot, a panel of the HUD"});

		// The window closes, and the panel is no window.
		fixture.ui->Press(kShown, "close");
		fixture.Frame();
		CHECK(fixture.ui->ShownDocuments() == Names{"@loot/ui/loot/offers.rml"});
		CHECK_FALSE(fixture.ui->ModHasKeyboard());
		CHECK_FALSE(fixture.screens->CloseFront());
		CHECK(fixture.scripts->Scripts().front().traps == 0);
	}
}


TEST_CASE("Mod screens: a mod is refused the game's document, another mod's and the player's, by name")
{
	Fixture fixture{"c"};
	const auto refused = [&](std::string_view document)
	{
		return Test::Refusal<std::invalid_argument>([&]
		                                            { fixture.screens->Open(kLoot, document, ""); });
	};
	CHECK(
	    refused("ui/saves.rml") ==
	    "'ui/saves.rml' is not a document of the mod 'loot': it is of 'engine'");
	CHECK(
	    refused("ui/game.rml") == "'ui/game.rml' is not a document of the mod 'loot': it is of 'base'");
	CHECK(
	    refused("ui/other.rml") ==
	    "'ui/other.rml' is not a document of the mod 'loot': it is of 'other'");
	CHECK(refused("ui/own.rml") == "'ui/own.rml' is not a document of the mod 'loot': it is of 'user'");
	CHECK(
	    refused("ui/none.rml") ==
	    "'ui/none.rml' is not a document of the mod 'loot': there is no such file");
	for (const char *document :
	     {"", "../other/ui/other.rml", "@other/ui/other.rml", "/ui/loot/loot.rml", "ui/loot/loot.rcss",
	      "mod.yaml"})
	{
		CAPTURE(document);
		CHECK(refused(document) != "");
	}
	CHECK(fixture.ui->OpenDocuments() == 0);

	// A mount the shell has not, as none is.
	CHECK_THROWS_AS(fixture.screens->Open({"loot", "mod:none"}, kWindow, ""), std::invalid_argument);
}


TEST_CASE(
    "Mod screens: the player closes the front window, and its mod opens none by itself for a moment")
{
	Fixture fixture{"rs"};
	CHECK_FALSE(fixture.screens->CloseFront());
	fixture.Called(!kAsked);
	CHECK(fixture.screens->CloseFront());
	fixture.Frame();
	CHECK(fixture.ui->ShownDocuments().empty());

	fixture.Called(!kAsked);
	CHECK(fixture.ui->OpenDocuments() == 0);
	CHECK(fixture.log.Contains(
	    "Script 'loot' does not open 'ui/loot/loot.rml': the player has just closed one of its mod's"));

	// As they ask for it, at once; and by itself, later.
	fixture.Called(kAsked);
	CHECK(fixture.ui->ShownDocuments() == Names{kShown});
	CHECK(fixture.screens->CloseFront());
	fixture.seconds += App::kReopenSeconds;
	fixture.Frame();
	fixture.Called(!kAsked);
	CHECK(fixture.ui->ShownDocuments() == Names{kShown});
}


TEST_CASE("Mod screens: a script's windows close as it is unloaded, and stay as it is loaded again")
{
	Fixture fixture{"c"};
	fixture.screens->Press("loot", "open", {});
	fixture.Frame();
	Script::ScriptDefinition definition;
	definition.module = "scripts/loot.wasm";
	definition.capabilities = {"ui"};
	definition.events = {{"Screen.Ready", "on_ready"}, {"Screen.Pressed", "on_pressed"}};
	fixture.scripts->Load("loot", definition);
	fixture.Frame();
	CHECK(fixture.ui->ShownDocuments() == Names{kShown});
	CHECK(fixture.ui->ModHasKeyboard());

	fixture.screens->Press("loot", "open", {});
	fixture.scripts->Unload("loot");
	CHECK(fixture.screens->Describe().empty());
	fixture.Frame();
	CHECK(fixture.ui->ShownDocuments().empty());
	CHECK_FALSE(fixture.ui->ModHasKeyboard());
	CHECK_THROWS_WITH_AS(
	    fixture.screens->Press("loot", "open", {}), "there is no script 'loot'", std::invalid_argument);
}


TEST_CASE("Mod screens: a document in a place the game gives, and what a script goes on without")
{
	Fixture fixture{"c"};
	fixture.scratch.Put("loot/ui/a.rml", "<rml><head/><body/></rml>");
	fixture.scratch.Put("loot/ui/b.rml", "<rml><head/><body/></rml>");
	fixture.scratch.Put("loot/ui/c.rml", "<rml><head/><body/></rml>");
	fixture.scratch.Put("loot/ui/d.rml", "<rml><head/><body/></rml>");
	App::ModScreens &screens = *fixture.screens;
	CHECK_FALSE(screens.Open(kLoot, "ui/a.rml", "console"));
	CHECK(fixture.log.Contains(
	    "Script 'loot' does not open 'ui/a.rml': the game gives no place 'console'"));

	const Scene::ScreenHandle screen = fixture.ui->CreateScreen(200, 100);
	screens.GivePlace("console", screen);
	CHECK(screens.Open(kLoot, "ui/a.rml", "console"));
	CHECK(screens.Open(kLoot, "ui/a.rml", "console"));
	CHECK(screens.Describe() == Names{"loot: ui/a.rml of the mod loot, in 'console'"});
	CHECK(
	    Test::Refusal([&] { screens.GivePlace("panel", screen); }) ==
	    "the place 'panel' is the HUD's panels'");
	CHECK_FALSE(screens.Open({"other", "mod:other"}, "ui/other.rml", "console"));
	CHECK(fixture.log.Contains(
	    "Script 'other' does not open 'ui/other.rml': 'loot' has the place 'console'"));

	// Not the player's to close: it lies over nothing.
	CHECK_FALSE(screens.CloseFront());

	for (const char *document : {"ui/b.rml", "ui/c.rml", "ui/d.rml"})
		CHECK(screens.Open(kLoot, document, ""));
	CHECK_FALSE(screens.Open(kLoot, kWindow, ""));
	CHECK(fixture.log.Contains("it has 4 open, the most it may"));

	// Gone with its screen, and there is room for another.
	screens.GivePlace("console", {});
	fixture.ui->DestroyScreen(screen);
	fixture.Frame();
	CHECK(screens.Describe().size() == 3);
	CHECK(screens.Open(kLoot, kWindow, ""));
	screens.Close(kLoot, kWindow);
	screens.Close(kLoot, "ui/a.rml");
	CHECK(screens.Describe().size() == 3);
}
