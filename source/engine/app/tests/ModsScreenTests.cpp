#include "HudPanels.h"
#include "ModActions.h"
#include "ModScreens.h"
#include "ModsScreen.h"
#include "Settings.h"

#include <jettison/app/Mounts.h>
#include <jettison/console/Console.h>
#include <jettison/core/Config.h>
#include <jettison/core/File.h>
#include <jettison/host/Session.h>
#include <jettison/input/ShellActions.h>
#include <jettison/script/ScriptDefinition.h>
#include <jettison/script/ScriptHost.h>
#include <jettison/sim/DefinitionRegistry.h>
#include <jettison/test/LogCapture.h>
#include <jettison/test/Scratch.h>
#include <jettison/ui/UiSystem.h>
#include <jettison/vfs/FileSystem.h>

#include <doctest/doctest.h>

#include <algorithm>
#include <filesystem>
#include <format>
#include <fstream>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

using namespace Jettison;
using namespace Rml::Input;

namespace
{
using Names = std::vector<std::string>;


struct Player
{
	Test::Scratch scratch{"mods-screen-tests"};


	void Put(const std::string &mod, std::string_view description = {}) const
	{
		scratch.Put("user/mods/" + mod + "/mod.yaml", std::format("version: 1\n{}", description));
	}


	// One that shows a panel of its own.
	void PutPanel(const std::string &mod, std::string_view description = {}) const
	{
		Put(mod, std::format("side: client\n{}", description));
		scratch.Put(
		    std::format("user/mods/{0}/ui/panels/{0}.yaml", mod),
		    std::format("version: 1\ndocument: ui/{}.rml\n", mod));
		scratch.Put(
		    std::format("user/mods/{0}/ui/{0}.rml", mod),
		    std::format(
		        "<rml><head><title>{}</title><link type=\"text/rcss\" href=\"/ui/base.rcss\"/></head>"
		        "<body class=\"panel\"><p>here</p></body></rml>",
		        mod));
	}
};


// A run of a program with the player's mods, and no world: what the shell has of them, by the keys
// alone.
struct Run
{
	Vfs::FileSystem files;
	App::Mods mods;
	std::optional<Host::Session> session;
	Input::InputSystem input;
	Console::Console console;
	App::Settings settings;
	Core::Config panelSettings;
	std::optional<Ui::UiSystem> ui;
	std::optional<App::HudPanels> panels;
	std::optional<App::ModScreens> screens;
	std::optional<App::ModActions> actions;
	std::optional<App::ModsScreen> screen;
	double seconds{0.0};
	std::vector<App::Area> areas{{"trade", {"Trade.Bid", "Trade.Sold"}}, {"flight", {"Flight.Turn"}}};


	explicit Run(const Player &player, std::string_view language = "en")
	    : settings{player.scratch.Path("config/settings.yaml")}
	{
		App::RegisterArrangeScreenTypes();
		App::RegisterModsScreenTypes();
		App::RegisterPanelTypes();
		App::MountAssets(
		    files, JETTISON_ASSET_SOURCE_DIR, {}, player.scratch.Path("user"),
		    player.scratch.Path("config/mods.yaml"), &mods);
		Host::Options options{App::SessionMounts(files), 1.0, 0};
		options.scripts = Script::HostLimits{};
		session.emplace(std::move(options), std::make_unique<Host::Game>());
		Input::DefineShellActions(input);
		input.PushContext(Input::kModContext);
		settings.Load(input);
		ui.emplace(files, 1280, 720);
		ui->LoadFont("fonts/Roboto-Medium.ttf");
		ui->LoadFont("fonts/Hack-Regular.ttf");
		ui->SetLanguage(language);
		ui->SetInput(input);
		panels.emplace(*ui, panelSettings, [] {});
		screens.emplace(*ui, files, session->Scripts(), *panels);
		actions.emplace(
		    input, settings, console, session->Scripts().Actions(),
		    [this](std::string_view script, Script::ActionPressed pressed)
		    { screens->Act(script, std::move(pressed)); });
		screen.emplace(
		    *ui, mods, files, input,
		    App::ModWays{
		        [this]
		        {
			        App::FollowMods(
			            App::ShowLiveMods(mods, files), files, *session, *actions, &*screens, &*ui);
		        },
		        [this]
		        { return App::DescribeMods(mods, files, &session->Scripts(), &*screens, areas); },
		        areas});
		screens->ReadPanels();
		screen->Show(true);
		Frames();
	}


	void Frames()
	{
		constexpr int kSettled = 6;
		for (int frame = 0; frame < kSettled; ++frame)
		{
			screen->Update();
			screens->Deliver(seconds += 1.0 / 60.0);
			panels->Update();
			ui->Update(seconds);
		}
	}


	// As the keyboard has it, and as the gamepad's buttons are given to a window.
	void Press(KeyIdentifier key, int modifiers = 0)
	{
		ui->Key(key, true, modifiers);
		ui->Key(key, false, modifiers);
		Frames();
	}


	void Type(std::string_view text)
	{
		for (const char letter : text)
			ui->Text(static_cast<char32_t>(letter));
		Frames();
	}


	std::string Shown(std::string_view element) const
	{
		for (const Ui::ElementInfo &each : ui->Elements("ui/mods.rml"))
			if (each.name == element)
				return each.text;
		return "none";
	}


	// The rows as read: "<name>: <state>".
	Names Rows() const
	{
		Names rows;
		for (int row = 0; Shown(std::format("name-{}", row)) != "none"; ++row)
			rows.push_back(
			    Shown(std::format("name-{}", row)) + ": " + Shown(std::format("state-{}", row)));
		return rows;
	}


	bool HasPanel(std::string_view mod) const
	{
		const Names open = ui->ShownDocuments();
		return std::ranges::find(open, std::format("@{0}/ui/{0}.rml", mod)) != open.end();
	}


	// Any shown element with the text in it.
	bool Says(std::string_view text) const
	{
		return std::ranges::any_of(
		    ui->Elements("ui/mods.rml"),
		    [&](const Ui::ElementInfo &each) { return each.text.find(text) != std::string::npos; });
	}
};
} // namespace


TEST_CASE("Mods screen: a player turns a mod off and sees it go, on and sees it come, by keys alone")
{
	const Player player;
	player.PutPanel("clock", "name: Clock\nrelease: 1.0.0\nauthor: Ann\nabout: The time.\n");
	player.Put("goods", "name: Goods\n");
	player.scratch.Put("user/mods/goods/defs/goods/beer.yaml", "version: 1\n");
	player.Put("stranger", "name: Stranger\nrequires: [nowhere]\n");
	const Test::LogCapture log{{}, Core::Severity::Warning};
	{
		Run run{player};
		CHECK(run.Rows() == Names{"Clock: Loaded", "Goods: Loaded", "Stranger: Not loaded"});
		CHECK(run.Shown("name") == "Clock");
		CHECK(run.Shown("byline") == "clock 1.0.0, by Ann");
		CHECK(run.HasPanel("clock"));

		run.Press(KI_RETURN);
		CHECK(run.Rows()[0] == "Clock: Off");
		CHECK_FALSE(run.HasPanel("clock"));
		run.Press(KI_RETURN);
		CHECK(run.Rows()[0] == "Clock: Loaded");
		CHECK(run.HasPanel("clock"));

		// A content mod waits.
		run.Press(KI_DOWN);
		CHECK(run.Shown("name") == "Goods");
		run.Press(KI_RETURN);
		CHECK(run.Rows()[1] == "Goods: At the next start");
		CHECK(run.Shown("why") == "It stays until the next start.");

		// Why the third is not loaded.
		run.Press(KI_DOWN);
		CHECK(run.Shown("name") == "Stranger");
		CHECK(run.Shown("why") == "It needs nowhere, which is not here.");
	}
	CHECK(Run{player}.Rows() == Names{"Clock: Loaded", "Goods: Off", "Stranger: Not loaded"});
}


TEST_CASE(
    "Mods screen: a set-up is copied as a text, and one pasted is shown with what it asks for first")
{
	const Player maker;
	maker.PutPanel("clock", "name: Clock\nauthor: Ann\nabout: The time.\n");
	maker.scratch.Put("user/mods/clock/ui/panels/clock.yaml", "version: 1\ndocument: ui/clock.rml\n");
	maker.Put("goods");
	maker.scratch.Put("user/mods/goods/defs/goods/beer.yaml", "version: 1\n");
	std::string text;
	{
		Run run{maker};
		run.ui->Press("ui/mods.rml", "copy");
		run.Frames();
		text = run.ui->ClipboardText();
		CHECK(text.starts_with("jettison-hud:clock:"));
		CHECK(run.Shown("done") == "Clock is on the clipboard, as a text to send or to post.");

		// What changes the world is not one.
		run.Press(KI_DOWN);
		CHECK(run.Shown("name") == "goods");
		CHECK(run.Shown("copy") == "none");
		CHECK(run.screen->Copy("goods").starts_with("It holds defs/goods/beer.yaml"));
	}

	// A player with no mods at all: no first, then yes.
	const Player player;
	{
		Run run{player};
		run.ui->SetClipboardText("something else");
		run.ui->Press("ui/mods.rml", "paste");
		run.Frames();
		CHECK(run.Shown("message") == "The clipboard holds no set-up: one begins with jettison-hud:");
		run.ui->SetClipboardText(text);
		for (const bool yes : {false, true})
		{
			run.ui->Press("ui/mods.rml", "paste");
			run.Frames();
			for (const char *line :
			     {"Put in Clock?", "by Ann", "The time.", "It shows panels on the screen",
			      "It holds no script. It is 3 files, 1 kB.", "It is there at the next start."})
				CHECK(run.Says(line));
			CHECK(run.Rows().empty());
			if (!yes)
				run.Press(KI_RIGHT);
			run.Press(KI_RETURN);
			CHECK_FALSE(run.Says("Put in Clock?"));
			CHECK(std::filesystem::exists(player.scratch.Path("user/mods/clock.pack")) == yes);
		}
		CHECK(run.Rows() == Names{"Clock: At the next start"});
		CHECK(run.Shown("done") == "Clock is put in. It is there at the next start.");
		CHECK_FALSE(run.HasPanel("clock"));
	}
	Run next{player};
	CHECK(next.Rows() == Names{"Clock: Loaded"});
	CHECK(next.HasPanel("clock"));
}


TEST_CASE("Mods screen: what a mod needs is turned on with one yes, and who goes with one is asked")
{
	const Player player;
	player.PutPanel("dials", "name: Dials\nrequires: [frame]\n");
	player.PutPanel("frame", "name: Frame\nrequires: [glass]\n");
	player.PutPanel("glass", "name: Glass\n");
	player.scratch.Put(
	    "config/mods.yaml",
	    "version: 1\nmods: [{mod: dials, enabled: false}, {mod: frame, enabled: false}, {mod: glass, "
	    "enabled: false}]\n");
	Run run{player};
	run.Press(KI_RETURN);
	CHECK(run.Says("Turn on Dials?"));
	CHECK(run.Says("It needs these, which are off: Glass, Frame"));
	CHECK(run.Says("These go before it in the order: "));
	CHECK_FALSE(run.HasPanel("dials"));

	// No, and the keys are back on its row; then yes.
	run.Press(KI_RIGHT);
	run.Press(KI_RETURN);
	CHECK_FALSE(run.Says("Turn on Dials?"));
	CHECK_FALSE(run.HasPanel("dials"));
	run.Press(KI_RETURN);
	run.Press(KI_RETURN);
	CHECK(run.Rows() == Names{"Glass: Loaded", "Frame: Loaded", "Dials: Loaded"});
	for (const char *mod : {"dials", "frame", "glass"})
		CHECK(run.HasPanel(mod));
	CHECK(run.Shown("name") == "Dials");

	// The one they all need, off: both others go with it, and say what they need.
	run.Press(KI_UP);
	run.Press(KI_UP);
	CHECK(run.Shown("name") == "Glass");
	run.Press(KI_RETURN);
	CHECK(run.Says("These need it, and go with it: Frame, Dials"));
	run.Press(KI_RETURN);
	CHECK(run.Rows() == Names{"Glass: Off", "Frame: Not loaded", "Dials: Not loaded"});
	run.Press(KI_DOWN);
	CHECK(run.Shown("why") == "It needs Glass, which is off.");

	// Which is put right from there.
	CHECK(run.ui->Click(run.ui->LoadDocument("ui/mods.rml"), "nothing-there") == false);
	run.ui->Press("ui/mods.rml", "put-right");
	run.Frames();
	run.Press(KI_RETURN);
	CHECK(run.Rows() == Names{"Glass: Loaded", "Frame: Loaded", "Dials: Loaded"});
}


TEST_CASE("Mods screen: one is found by typing, moved, and all are turned off at once and back on")
{
	const Player player;
	for (const char *mod : {"apple", "apricot", "banana"})
		player.PutPanel(mod);
	Run run{player};
	run.ui->Press("ui/mods.rml", "later");
	run.Frames();
	CHECK(run.Rows() == Names{"apricot: Loaded", "apple: Loaded", "banana: Loaded"});
	CHECK(run.Shown("name") == "apple");
	CHECK(run.Says("The new order takes hold at the next start."));

	// Back from the row chosen: the one over it, close, all off, paste, and the field.
	run.screen->Show(true);
	run.Frames();
	for (int back = 0; back < 5; ++back)
		run.Press(KI_TAB, KM_SHIFT);
	CHECK(run.ui->WantsKeyboard());
	run.Type("AP");
	CHECK(run.Rows().size() == 2);
	run.Type("r");
	CHECK(run.Rows() == Names{"apricot: Loaded"});
	CHECK(run.Shown("name") == "apricot");
	run.Type("zz");
	CHECK(run.Rows().empty());
	CHECK(run.Says("No mod has that in its name."));
	for (int letter = 0; letter < 5; ++letter)
		run.Press(KI_BACK);
	CHECK(run.Rows().size() == 3);

	CHECK(run.Shown("all-back") == "none");
	run.ui->Press("ui/mods.rml", "all-off");
	run.Frames();
	CHECK(run.Rows() == Names{"apricot: Off", "apple: Off", "banana: Off"});
	CHECK(run.ui->ShownDocuments() == Names{"ui/mods.rml"});
	run.ui->Press("ui/mods.rml", "all-back");
	run.Frames();
	CHECK(run.Rows() == Names{"apricot: Loaded", "apple: Loaded", "banana: Loaded"});
	CHECK(run.ui->ShownDocuments().size() == 4);
}


TEST_CASE("Mods screen: the keys stay on the row chosen as the language changes")
{
	const Player player;
	player.PutPanel("calm");
	player.PutPanel("wild");
	Run run{player};
	run.Press(KI_DOWN);
	run.ui->SetLanguage("de");
	run.Frames();
	run.Press(KI_RETURN);
	CHECK(run.Rows() == Names{"calm: Geladen", "wild: Aus"});
}


TEST_CASE("Mods screen: a step back says no to a question, and then closes the screen")
{
	const Player player;
	player.PutPanel("map");
	player.PutPanel("routes", "requires: [map]\n");
	player.scratch.Put(
	    "config/mods.yaml",
	    "version: 1\nmods: [{mod: map, enabled: false}, {mod: routes, enabled: false}]\n");
	Run run{player};
	run.Press(KI_DOWN);
	run.Press(KI_RETURN);
	CHECK(run.Says("Turn on routes?"));
	run.screen->Back();
	run.Frames();
	CHECK(run.screen->Shown());
	CHECK_FALSE(run.Says("Turn on routes?"));
	CHECK(run.Rows() == Names{"map: Off", "routes: Off"});
	run.screen->Back();
	CHECK_FALSE(run.screen->Shown());
}


TEST_CASE("Mods screen: two that need each other are refused naming both, in the player's language")
{
	const Player player;
	player.Put("chicken", "name: Huhn\nrequires: [egg]\n");
	player.Put("egg", "name: Ei\nrequires: [chicken]\n");
	player.scratch.Put(
	    "config/mods.yaml",
	    "version: 1\nmods: [{mod: chicken, enabled: false}, {mod: egg, enabled: false}]\n");
	Run run{player, "de"};
	run.Press(KI_RETURN);
	CHECK(run.Shown("message") == "Huhn: Huhn und Ei brauchen einander, also lädt keine von beiden.");
	CHECK(run.Rows() == Names{"Huhn: Aus", "Ei: Aus"});
}


TEST_CASE("Mods screen: what the server asks for is said, and a maker's markup is text")
{
	const Player player;
	player.Put("goods", "name: \"<b>Goods</b> [[mods.why.off]] {{i}}\"\n");
	const Test::LogCapture log{{}, Core::Severity::Warning};
	Run run{player};
	CHECK(run.Shown("name") == "<b>Goods</b> [mods.why.off]] {{i}}");
	CHECK_FALSE(run.Says("This server"));
	run.screen->SetServerMods(Names{"goods", "ores"});
	run.Frames();
	CHECK(run.Says("This server asks for: "));
	CHECK(run.Says("ores"));
	CHECK(run.Says("Your own mods that are only screens stay as you have them."));
	CHECK(run.Says("The server asks for it"));
	run.screen->SetServerMods(Names{});
	run.Frames();
	CHECK(run.Says("This server asks for no mods."));
	run.screen->SetServerMods(std::nullopt);
	run.Frames();
	CHECK_FALSE(run.Says("This server"));
	CHECK_FALSE(log.Contains(""));
}


TEST_CASE("Mods screen: a list that does not read is left as it is, and the player told")
{
	const Player player;
	player.PutPanel("clock", "name: Clock\n");
	Run run{player};
	player.scratch.Put("config/mods.yaml", "version: 1\nmods: [{mod");
	run.Press(KI_RETURN);
	CHECK(run.Shown("message").starts_with("Nothing was changed: "));
	CHECK(run.Rows() == Names{"Clock: Loaded"});
	CHECK(run.HasPanel("clock"));
}


TEST_CASE("Mods screen: the player says how far a mod may go, and has seen what one newly asks for")
{
	const Player player;
	player.Put("bids", "name: Bids\nside: client\n");
	player.scratch.Put(
	    "user/mods/bids/ui/scripts/bids.yaml",
	    "version: 1\nmodule: ui/scripts/bids.wasm\ncapabilities: [ui, \"send:Trade.Bid\"]\n");
	{
		Run run{player};
		CHECK(run.Rows() == Names{"Bids: Loaded in part"});
		CHECK(run.Says("gives the game commands: Trade.Bid"));
		CHECK(run.Says("it needs the command Trade.Bid, which is not in this game"));
		CHECK(run.Shown("area-0-look") == "Look");
		CHECK(run.Shown("area-1-look") == "none");
		run.ui->Press("ui/mods.rml", "area-0-look");
		run.ui->Press("ui/mods.rml", "keyboard");
		run.Frames();
		CHECK(run.Shown("keyboard") == "Yes");
		CHECK(run.mods.List().mods[0].keyboard);
		CHECK(
		    run.mods.List().mods[0].areas ==
		    std::vector<App::AreaAllowance>{{"trade", App::Allowance::Look}});
	}
	player.scratch.Put(
	    "user/mods/bids/ui/scripts/bids.yaml",
	    "version: 1\nmodule: ui/scripts/bids.wasm\ncapabilities: [ui, store, \"send:Trade.Bid\"]\n");
	Run run{player};
	CHECK(run.Rows() == Names{"Bids: Asks for more"});
	CHECK(run.Says("New since you turned it on:"));
	run.ui->Press("ui/mods.rml", "seen");
	run.Frames();
	CHECK(run.Rows() == Names{"Bids: Loaded in part"});
	CHECK_FALSE(run.Says("New since you turned it on:"));

	// And raised again as far as the game lets a mod go.
	run.ui->Press("ui/mods.rml", "area-0-act");
	run.Frames();
	CHECK(run.mods.List().mods[0].areas.at(0).allow == App::Allowance::Act);
}


TEST_CASE("Mods screen: a save's mods that are here are offered once, with what they need")
{
	const Player player;
	player.PutPanel("dials", "name: Dials\nrequires: [frame]\n");
	player.PutPanel("frame", "name: Frame\n");
	player.PutPanel("clock", "name: Clock\n");
	player.Put("future", "name: Future\nengine: 99.0.0\n");
	player.scratch.Put(
	    "config/mods.yaml",
	    "version: 1\nmods: [{mod: frame, enabled: false}, {mod: dials, enabled: false}, {mod: clock}, "
	    "{mod: future}]\n");
	Run run{player};
	run.screen->Show(false);
	const auto offer = [&](const Names &mods)
	{
		std::vector<Sim::ModVersion> saved;
		for (const std::string &mod : mods)
			saved.push_back({mod, {}});
		run.screen->OfferSave(saved);
		run.Frames();
		return run.screen->Shown();
	};
	CHECK_FALSE(offer({"clock", "gone", "future"}));
	CHECK(offer({"clock", "dials", "gone", "future"}));
	CHECK(run.Says("This save was made with mods that are not loaded"));
	CHECK(run.Says("These are here, and can be turned on: Frame, Dials"));
	CHECK(run.Says("These are not here: gone"));
	CHECK(run.Says("Future: It needs version 99.0.0 of the engine"));
	run.Press(KI_RETURN);
	CHECK(run.HasPanel("dials"));
	CHECK(run.HasPanel("frame"));

	// Off again by the player, it is not offered at each load.
	run.screen->Show(false);
	run.mods.Carry(App::ModDeed::Off, "dials", run.mods.Plan(App::ModDeed::Off, "dials"));
	CHECK_FALSE(offer({"dials"}));
}


TEST_CASE("Mods screen: a mod that a start did not finish with is left off, or tried again")
{
	const Player player;
	player.PutPanel("steady", "name: Steady\n");
	player.PutPanel("wild", "name: Wild\n");
	player.scratch.Put(
	    "config/mods.yaml", "version: 1\nmods: [{mod: steady}, {mod: wild, doubted: true}]\n");
	Run run{player};
	CHECK(run.Shown("name") == "Wild");
	CHECK(run.Shown("why") == "It is left out: the last start, the first with it on, did not finish.");
	CHECK_FALSE(run.HasPanel("wild"));
	run.ui->Press("ui/mods.rml", "try-again");
	run.Frames();
	CHECK(run.HasPanel("wild"));
	CHECK(run.mods.List().mods[1].fresh);
	run.ui->Press("ui/mods.rml", "on-1");
	run.Frames();
	CHECK(run.Rows()[1] == "Wild: Off");
	CHECK_FALSE(run.HasPanel("wild"));
}


namespace
{
// The test content's library and the two mods that use it, as built.
void PutLarder(const Player &player)
{
	for (const std::string mod : {"larder", "basket", "pantry"})
	{
		const std::filesystem::path to = player.scratch.Path("user/mods/" + mod);
		std::filesystem::create_directories(to.parent_path());
		std::filesystem::copy(
		    std::filesystem::path{JETTISON_TEST_MODS_DIR} / mod, to,
		    std::filesystem::copy_options::recursive);
		std::filesystem::copy_file(
		    std::filesystem::path{JETTISON_TEST_MOD_SCRIPTS} / (mod + ".wasm"),
		    to / "ui/scripts" / (mod + ".wasm"));
	}
}


// The lines of a mod's panel: "<what> <how many>".
Names Lines(const Run &run, std::string_view mod)
{
	Names what;
	Names many;
	for (const Ui::ElementInfo &each : run.ui->Elements(std::format("@{0}/ui/{0}/{0}.rml", mod)))
		if (each.name.starts_with("what-"))
			what.push_back(each.text);
		else if (each.name.starts_with("many-"))
			many.push_back(each.text);
		else if (each.name == "without")
			what.push_back(each.text);
	for (std::size_t line = 0; line < std::min(what.size(), many.size()); ++line)
		what[line] += " " + many[line];
	return what;
}
} // namespace


TEST_CASE(
    "Library mods: the bindings beside the two that use the larder are those its definition makes")
{
	Vfs::FileSystem files;
	const Test::Scratch scratch{"larder-bindings"};
	std::filesystem::copy(
	    std::filesystem::path{JETTISON_TEST_MODS_DIR} / "larder", scratch.Path("larder"),
	    std::filesystem::copy_options::recursive);
	std::filesystem::copy_file(
	    std::filesystem::path{JETTISON_TEST_MOD_SCRIPTS} / "larder.wasm",
	    scratch.Path("larder/ui/scripts/larder.wasm"));
	files.AddMount({"mod:larder", scratch.Path("larder"), false});
	Script::ScriptHost scripts{files};
	Sim::DefinitionRegistry definitions{files};
	Script::LoadDefinitions(definitions, Script::kScreenScriptDirectory);
	REQUIRE(scripts.LoadAll(definitions, {}, Script::Reach::Screen) == 1);
	const std::vector<Script::LibraryBindings> written = scripts.WriteLibraries();
	REQUIRE(written.size() == 1);
	for (const auto &[file, text] :
	     {std::pair{"basket/src/larder.h", written[0].header},
	      std::pair{"pantry/src/larder.rs", written[0].rust}})
	{
		const std::filesystem::path checked = std::filesystem::path{JETTISON_TEST_MODS_DIR} / file;
		if (std::filesystem::exists(checked) && Core::ReadTextFile(checked) == text)
			continue;
		const std::filesystem::path made =
		    std::filesystem::path{JETTISON_TEST_MOD_SCRIPTS} / checked.filename();
		std::ofstream{made, std::ios::binary} << text;
		FAIL_CHECK(
		    std::string{file}, " is not what the larder makes; what it makes is at ", made.string());
	}
}


TEST_CASE(
    "Library mods: two keep one list by a third, in C and in Rust, which is turned off and on "
    "meanwhile")
{
	const Player player;
	PutLarder(player);
	const Test::LogCapture log{{}, Core::Severity::Warning};
	Run run{player};
	CHECK(run.Rows() == Names{"Basket: Loaded", "Larder: Loaded", "Pantry: Loaded"});

	// Each sees what the other added.
	run.console.Execute("basket add pears 3");
	run.Frames();
	run.console.Execute("pantry add");
	run.Frames();
	run.console.Execute("basket add pears 2");
	run.Frames();
	const Names both{"pears, for basket 5", "flour, for pantry 1"};
	CHECK(Lines(run, "basket") == both);
	CHECK(Lines(run, "pantry") == Names{both[0], both[1]});
	CHECK_FALSE(log.Contains(""));

	// Off by the player's keys: both run on without, and the screen says so.
	run.Press(KI_DOWN);
	run.Press(KI_RETURN);
	CHECK(run.Rows() == Names{"Basket: Loaded in part", "Larder: Off", "Pantry: Loaded in part"});
	run.Press(KI_UP);
	CHECK(run.Says("Its script basket goes without larder, which is off, was stopped or is not here."));
	run.seconds += 1.0;
	run.Frames();
	CHECK(Lines(run, "basket") == Names{"The larder is off."});
	CHECK(Lines(run, "pantry") == Names{"The larder is off."});
	run.console.Execute("pantry add");
	run.Frames();
	CHECK(Lines(run, "pantry") == Names{"The larder is off."});

	// And on: the list is there, as it is the player's, and both are told of it.
	run.Press(KI_DOWN);
	run.Press(KI_RETURN);
	CHECK(run.Rows() == Names{"Basket: Loaded", "Larder: Loaded", "Pantry: Loaded"});
	CHECK(Lines(run, "basket") == both);
	CHECK(Lines(run, "pantry") == both);
	run.console.Execute("pantry add flour 2");
	run.Frames();
	CHECK(Lines(run, "basket") == Names{"pears, for basket 5", "flour, for pantry 3"});
	for (const Script::ScriptStatus &script : run.session->Scripts().Scripts())
		CHECK(script.traps == 0);
}


TEST_CASE("Library mods: one that asks for what the library has not got is left out, by its name")
{
	const Player player;
	PutLarder(player);
	const std::filesystem::path basket = player.scratch.Path("user/mods/basket/ui/scripts/basket.yaml");
	std::string definition = Core::ReadTextFile(basket);
	const std::string_view after = "\"call:larder/all\"";
	definition.replace(
	    definition.find(after), after.size(), "\"call:larder/all\", \"call:larder/remove\"");
	std::ofstream{basket, std::ios::binary} << definition;
	Run run{player};
	CHECK(run.Rows() == Names{"Basket: Loaded in part", "Larder: Loaded", "Pantry: Loaded"});
	CHECK(run.Says(
	    "Its script basket is left out: it needs larder/remove, which that mod does not offer."));
}


TEST_CASE("Library mods: what one may have others do is on the screen, and the player may lower it")
{
	const Player player;
	const auto put = [&](const std::string &mod, std::string_view asks)
	{
		player.Put(mod, std::format("name: {}\nside: client\n", mod));
		player.scratch.Put(
		    std::format("user/mods/{0}/ui/scripts/{0}.yaml", mod),
		    std::format("version: 1\nmodule: ui/scripts/{}.wasm\n{}", mod, asks));
	};

	// By another that leans on a third, and that on the first again.
	put("Asker",
	    "capabilities: [log, \"call:Broker/bid\"]\nevents: [{event: Mod.Ready, function: f}]\n");
	put("Broker", "capabilities: [ui, store, \"send:Trade.Bid\", \"call:Clerk/file\"]\n");
	put("Clerk", "capabilities: [\"read:Flight.Turn\"]\nevents: [{event: Asker/asked, function: f}]\n");
	put("Plain", "capabilities: [ui]\n");
	Run run{player};
	CHECK(run.mods.Find("Asker")->asks == Names{"call:Broker/bid"});
	CHECK(run.Says("calls on other mods for Broker/bid"));
	CHECK(
	    run.Shown("through-0") ==
	    "Through Broker: gives the game commands: Trade.Bid; keeps things in your saved games");
	CHECK(run.Shown("through-1") == "Through Clerk: reads Flight.Turn");
	CHECK(run.Shown("area-0-act") == "Act");
	CHECK(run.Shown("area-1-act") == "Act");
	run.ui->Press("ui/mods.rml", "area-0-look");
	run.Frames();
	CHECK(
	    run.mods.List().mods[0].areas ==
	    std::vector<App::AreaAllowance>{{"trade", App::Allowance::Look}});
	const std::vector<App::ModStatus> mods =
	    App::DescribeMods(run.mods, run.files, nullptr, nullptr, run.areas);
	CHECK(mods[1].through.size() == 1);
	CHECK(mods[3].through.empty());
	CHECK(mods[3].areas.empty());
	CHECK(App::ModLines(mods[0], nullptr).at(1) == "  Through Broker: send:Trade.Bid, store");
}
