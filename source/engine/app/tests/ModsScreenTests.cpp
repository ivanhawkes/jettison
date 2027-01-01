#include "HudPanels.h"
#include "ModActions.h"
#include "ModScreens.h"
#include "ModsScreen.h"
#include "Settings.h"

#include <jettison/app/Mounts.h>
#include <jettison/console/Console.h>
#include <jettison/core/Config.h>
#include <jettison/host/Session.h>
#include <jettison/input/ShellActions.h>
#include <jettison/script/ScriptHost.h>
#include <jettison/test/LogCapture.h>
#include <jettison/test/Scratch.h>
#include <jettison/ui/UiSystem.h>
#include <jettison/vfs/FileSystem.h>

#include <doctest/doctest.h>

#include <algorithm>
#include <filesystem>
#include <format>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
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

	// Back from the row chosen: the one over it, close, all off, and the field.
	run.screen->Show(true);
	run.Frames();
	for (int back = 0; back < 4; ++back)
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
