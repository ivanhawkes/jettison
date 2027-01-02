#include "Description.h"
#include "HudPanels.h"
#include "ModActions.h"
#include "ModScreens.h"
#include "Mods.h"
#include "Settings.h"
#include "TestTypes.h"

#include <doctest/doctest.h>

#include <algorithm>
#include <filesystem>
#include <format>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <jettison/app/Mounts.h>
#include <jettison/console/Console.h>
#include <jettison/core/File.h>
#include <jettison/host/Session.h>
#include <jettison/input/ShellActions.h>
#include <jettison/script/ScriptDefinition.h>
#include <jettison/script/ScriptHost.h>
#include <jettison/sim/DefinitionRegistry.h>
#include <jettison/sim/SimWorld.h>
#include <jettison/sim/Snapshot.h>
#include <jettison/test/LogCapture.h>
#include <jettison/test/Scratch.h>
#include <jettison/ui/StringTable.h>
#include <jettison/ui/UiSystem.h>
#include <jettison/vfs/FileSystem.h>
#include <jettison/vfs/Pack.h>

using namespace Jettison;
using App::ModWhy;

namespace
{
using Names = std::vector<std::string>;


// A player's mods directory and list, over the engine's own assets.
struct Player
{
	Test::Scratch scratch{"mods-tests"};
	std::filesystem::path list{scratch.Path("config/mods.yaml")};


	void Put(const std::string &mod, std::string_view description = {}) const
	{
		scratch.Put("user/mods/" + mod + "/mod.yaml", std::format("version: 1\n{}", description));
	}


	// A script of a client's mod, whose module is not there but for one named.
	void PutScript(const std::string &mod, const std::string &script, std::string_view asks) const
	{
		scratch.Put(
		    std::format("user/mods/{}/ui/scripts/{}.yaml", mod, script),
		    std::format("version: 1\nmodule: ui/scripts/{}.wasm\n{}", script, asks));
	}
};


// One start of the program.
struct Start
{
	Vfs::FileSystem files;
	App::Mods mods;
	std::vector<Sim::ModVersion> loaded;


	explicit Start(const Player &player)
	    : loaded{App::MountAssets(
	          files, JETTISON_ASSET_SOURCE_DIR, {}, player.scratch.Path("user"), player.list, &mods)}
	{
	}


	App::ModStatus Line(std::string_view mod, const Script::ScriptHost *pScripts = nullptr) const
	{
		const std::vector<App::ModStatus> lines = App::DescribeMods(mods, files, pScripts, nullptr);
		const auto line = std::ranges::find(lines, mod, &App::ModStatus::mod);
		REQUIRE(line != lines.end());
		return *line;
	}


	std::optional<ModWhy> Why(std::string_view mod) const
	{
		const App::ModStatus line = Line(mod);
		return line.why ? std::optional{line.why->why} : std::nullopt;
	}
};
} // namespace


TEST_CASE("Mods: one with a link out of its directory is refused for a player, and loads for its maker")
{
	const Player player;
	player.Put("fine");
	player.Put("leaky");
	player.scratch.Put("private.txt", "private");
	std::filesystem::create_symlink(
	    player.scratch.Path("private.txt"), player.scratch.Path("user/mods/leaky/notes.txt"));
	const Start start{player};
	CHECK(start.Line("fine").loaded);
	const App::ModStatus leaky = start.Line("leaky");
	CHECK(leaky.loaded == !Host::kModsConfined);
	if (Host::kModsConfined)
	{
		REQUIRE(leaky.why.has_value());
		CHECK(leaky.why->why == ModWhy::Unreadable);
		CHECK(leaky.why->told.find("leads out of") != std::string::npos);
	}
}


TEST_CASE("Mods: why each is not loaded is told by its kind, naming what is lacking")
{
	const Player player;
	player.Put("fine", "name: Fine\nrelease: 1.2.0\nauthor: Ann\nabout: What it is\n");
	player.Put("future", "engine: 99.0.0\n");
	player.Put("sneaky", "side: client\n");
	player.scratch.Put("user/mods/sneaky/defs/goods/beer.yaml", "version: 1\n");
	player.Put("misspelt", "relase: 1.0.0\n");
	player.Put("turned-off");
	player.Put("needs-gone", "requires: [nowhere]\n");
	player.Put("needs-off", "requires: [turned-off]\n");
	player.Put("needs-later", "requires: [zz-later]\n");
	player.Put("needs-failed", "requires: [fine, future]\n");
	player.Put("one", "requires: [two]\n");
	player.Put("two", "requires: [three]\n");
	player.Put("three", "requires: [one]\n");
	player.Put("zz-later", "requires: [engine, fine]\n");
	player.Put("user");
	player.scratch.Put(
	    "config/mods.yaml", "version: 1\nmods: [{mod: turned-off, enabled: false}, {mod: gone}]\n");
	const Start start{player};
	const auto isWhy = [&](std::string_view mod, ModWhy why, const Names &names = {})
	{
		CAPTURE(mod);
		const App::ModStatus line = start.Line(mod);
		CHECK_FALSE(line.loaded);
		REQUIRE(line.why.has_value());
		CHECK(line.why->why == why);
		CHECK(line.why->names == names);
	};
	isWhy("future", ModWhy::NewerEngine, {"99.0.0", "0.1.0"});
	isWhy("sneaky", ModWhy::ClientWorld);
	isWhy("turned-off", ModWhy::Off);
	isWhy("gone", ModWhy::Missing);
	isWhy("user", ModWhy::ReservedName, {"user"});
	isWhy("needs-gone", ModWhy::NeedsAbsent, {"nowhere"});
	isWhy("needs-off", ModWhy::NeedsOff, {"turned-off"});
	isWhy("needs-later", ModWhy::NeedsAfter, {"zz-later"});
	isWhy("needs-failed", ModWhy::NeedsFailed, {"future"});
	isWhy("one", ModWhy::NeedsEachOther, {"one", "two"});
	isWhy("three", ModWhy::NeedsEachOther, {"three", "one"});
	CHECK(start.Why("misspelt") == ModWhy::Unreadable);

	const App::ModStatus fine = start.Line("fine");
	CHECK(fine.loaded);
	CHECK(fine.enabled);
	CHECK_FALSE(fine.why);
	CHECK(
	    Names{fine.name, fine.release, fine.author, fine.about} ==
	    Names{"Fine", "1.2.0", "Ann", "What it is"});
	CHECK(start.Why("zz-later") == std::nullopt);
	CHECK(start.loaded == std::vector<Sim::ModVersion>{{"fine", "1.2.0"}, {"zz-later", ""}});
}


TEST_CASE(
    "Mods: one that requires a release of another has that or a later one, and is told of an older")
{
	const Player player;
	player.Put("tally", "release: 1.10.0\n");
	player.Put("unsaid");
	player.Put("uses-old", "requires: [tally>=1.2]\n");
	player.Put("uses-same", "requires: [tally>=1.10.0, tally]\n");
	player.Put("uses-new", "requires: [tally>=1.11]\n");
	player.Put("uses-unsaid", "requires: [unsaid>=0.0.1]\n");
	player.Put("wrong", "requires: [tally>=new]\n");
	player.Put("wrong-engine", "requires: [engine>=0.1.0]\n");
	const Start start{player};
	CHECK(start.Line("uses-old").loaded);
	CHECK(start.Line("uses-same").loaded);
	CHECK(start.Why("uses-new") == ModWhy::NeedsNewer);
	CHECK(start.Line("uses-new").why->names == Names{"tally", "1.11", "1.10.0"});
	CHECK(
	    start.Line("uses-new").why->told ==
	    "it requires the package 'tally' at 1.11 or later, and it is 1.10.0");
	CHECK(start.Why("uses-unsaid") == ModWhy::NeedsNewer);
	CHECK(start.Why("wrong") == ModWhy::Unreadable);
	CHECK(start.Why("wrong-engine") == ModWhy::Unreadable);
	CHECK(start.Line("uses-old").required == Names{"tally"});

	// Nor can it be turned on.
	const App::ModPlan plan = start.mods.Plan(App::ModDeed::On, "uses-new");
	REQUIRE(plan.refused);
	CHECK(plan.refused->reason.why == ModWhy::NeedsNewer);
}


TEST_CASE("Mods: every reason and every kind of asking has its words in each language of the engine's")
{
	Vfs::FileSystem assets;
	assets.AddMount({"engine", JETTISON_ASSET_SOURCE_DIR, false});
	const std::map<std::string, std::string, std::less<>> base = Ui::StringTable::Entries(assets, "en");
	const Names languages = Ui::StringTable::Languages(assets);
	CHECK(languages.size() == 4);
	for (const std::string &language : languages)
	{
		CAPTURE(language);
		const auto entries = Ui::StringTable::Entries(assets, language);
		for (const std::string_view key : App::kModWhyKeys)
		{
			CAPTURE(key);
			CHECK(entries.contains(std::format("mods.why.{}", key)));
		}
		for (const auto &[key, text] : base)
			if (key.starts_with("mods."))
			{
				CAPTURE(key);
				CHECK(entries.contains(key));
			}
		Ui::StringTable strings;
		strings.Load(assets, language);
		const std::string words =
		    App::Worded({ModWhy::NeedsCommand, {"bids", "Trade.Bid"}, {}}, strings);
		CHECK(words.find("bids") != std::string::npos);
		CHECK(words.find("Trade.Bid") != std::string::npos);
		const Names asks{"hear:Dock.Landed", "send:Trade.Ask", "send:Trade.Bid", "ui"};
		const Names worded = App::AsksWorded(asks, strings);
		REQUIRE(worded.size() == 3);
		CHECK(worded[1].find("Trade.Ask, Trade.Bid") != std::string::npos);
		CHECK(strings.Problems() == 0);
	}
}


TEST_CASE("Mods: what one asks for, and whether it comes and goes at once, is found from its files")
{
	const Player player;
	player.Put("meter", "side: client\n");
	player.PutScript(
	    "meter", "meter",
	    "capabilities: [log, ui, time, actions, \"send:Trade.Bid\"]\nactions: [toggle]\n"
	    "events: [{event: Dock.Landed, function: on_landed}, {event: Screen.Ready, function: "
	    "on_ready}]\n");
	player.scratch.Put("user/mods/meter/ui/meter/meter.rml", "<rml/>");
	player.scratch.Put("user/mods/meter/ui/meter/icon.png", "x");
	player.scratch.Put("user/mods/meter/strings/en/meter.yaml", "version: 1\n");
	player.scratch.Put("user/mods/meter/README.md", "x");
	player.Put("restyle", "side: client\n");
	player.scratch.Put("user/mods/restyle/ui/base.patch.rcss", "body { color: #fff; }");
	player.Put("gauge", "side: client\n");
	player.scratch.Put("user/mods/gauge/ui/panels/speed.yaml", "version: 1\ndocument: ui/speed.rml\n");
	player.Put("same-picture", "side: client\n");
	player.scratch.Put("user/mods/same-picture/ui/meter/icon.png", "y");
	player.Put("goods");
	player.scratch.Put("user/mods/goods/defs/goods/beer.yaml", "version: 1\n");
	player.Put("broken", "side: client\n");
	player.scratch.Put("user/mods/broken/ui/scripts/b.yaml", "version: 1\nmodul: x\n");
	const Start start{player};
	const auto asks = [&](std::string_view mod) { return start.mods.Find(mod)->asks; };
	const auto live = [&](std::string_view mod) { return start.mods.Find(mod)->live; };
	CHECK(asks("meter") == Names{"actions", "hear:Dock.Landed", "send:Trade.Bid", "ui"});
	CHECK(asks("restyle") == Names{"looks"});
	CHECK(asks("gauge") == Names{"panel"});
	CHECK(asks("goods") == Names{"content"});
	CHECK(live("restyle"));
	CHECK(live("gauge"));
	CHECK_FALSE(live("goods"));

	// One picture is read once, whoever has it, so neither comes nor goes while the game runs.
	CHECK_FALSE(live("meter"));
	CHECK_FALSE(live("same-picture"));
	std::filesystem::remove_all(player.scratch.Path("user/mods/same-picture"));
	CHECK(Start{player}.mods.Find("meter")->live);

	const App::ModStatus broken = start.Line("broken");
	CHECK(broken.loaded);
	REQUIRE(broken.lacks.size() == 1);
	CHECK(broken.lacks[0].why == ModWhy::ScriptRefused);
}


TEST_CASE("Mods: one that is off and could come at once is mounted unseen, and any other is not")
{
	const Player player;
	player.Put("screens", "side: client\n");
	player.scratch.Put("user/mods/screens/ui/own.rml", "<rml/>");
	player.PutScript("screens", "own", "");
	player.Put("goods");
	player.scratch.Put("user/mods/goods/defs/goods/beer.yaml", "version: 1\n");
	player.scratch.Put(
	    "config/mods.yaml",
	    "version: 1\nmods: [{mod: screens, enabled: false}, {mod: goods, enabled: false}]\n");
	Start start{player};
	CHECK(start.loaded.empty());
	REQUIRE(start.files.Mounts().size() == 3);
	CHECK(start.files.Mounts()[1].name == "mod:screens");
	CHECK_FALSE(start.files.Exists("ui/own.rml"));
	CHECK_FALSE(start.files.Read("ui/own.rml"));
	CHECK(start.files.Enumerate("ui/scripts").empty());
	CHECK(start.files.ReadLayers("ui/own.rml").empty());
	CHECK_FALSE(start.files.ReadPatched("ui/own.rml"));
	CHECK(start.files.ReadInMount(1, "ui/own.rml"));

	// Its session neither loads it nor counts it among its packages, until it is shown there.
	Host::Options options{App::SessionMounts(start.files), 1.0, 0};
	options.scripts = Script::HostLimits{};
	Host::Session session{std::move(options), std::make_unique<Host::Game>()};
	CHECK(session.Packages().size() == 1);
	CHECK(session.Scripts().Refused().empty());
	const Names own{"mod:screens"};
	session.Show(own, {});
	REQUIRE(session.Scripts().Refused().size() == 1);
	CHECK(session.Scripts().Refused()[0].script == "own");
	CHECK(session.Scripts().Refused()[0].mod == "mod:screens");
	session.Show({}, own);
	CHECK(session.Scripts().Refused().empty());
}


TEST_CASE("Mods: one is loaded, but for a script that needs what the game has not got")
{
	const Player player;
	player.Put("bids", "side: client\n");
	player.PutScript("bids", "sends", "capabilities: [\"send:Trade.Bid\"]\n");
	player.PutScript("bids", "reads", "capabilities: [\"read:Trade.Purse\"]\n");
	player.PutScript("bids", "hears", "events: [{event: Trade.Sold, function: on_sold}]\n");
	const Start start{player};
	Host::Options options{App::SessionMounts(start.files), 1.0, 0};
	options.scripts = Script::HostLimits{};
	Host::Session session{std::move(options), std::make_unique<Host::Game>()};
	const App::ModStatus line = start.Line("bids", &session.Scripts());
	CHECK(line.loaded);
	CHECK_FALSE(line.why);
	REQUIRE(line.lacks.size() == 3);
	CHECK(line.lacks[0].why == ModWhy::NeedsEvent);
	CHECK(line.lacks[0].names == Names{"hears", "Trade.Sold"});
	CHECK(line.lacks[1].why == ModWhy::NeedsComponent);
	CHECK(line.lacks[1].names == Names{"reads", "Trade.Purse"});
	CHECK(line.lacks[2].why == ModWhy::NeedsCommand);
	CHECK(line.lacks[2].names == Names{"sends", "Trade.Bid"});
}


TEST_CASE("Mods: a script that calls for what another mod does not offer is left out, by its name")
{
	ScriptTest::RegisterTypes();
	const Player player;
	const auto module = [&](const char *mod, const char *from)
	{
		std::filesystem::copy_file(
		    std::filesystem::path{JETTISON_SCRIPT_TEST_MODULES} / std::format("{}.wasm", from),
		    player.scratch.Path(std::format("user/mods/{0}/ui/scripts/{0}.wasm", mod)));
	};
	const std::string offers =
	    "capabilities: [\"send:Test.Pong\", \"read:Test.Hold\", \"call:user/back\"]\n"
	    "offers:\n"
	    "  - {name: add, function: add, takes: Script.Values}\n"
	    "  - {name: bid, function: bid, takes: Test.Ping}\n"
	    "  - {name: hold, function: hold, takes: Test.Ping, answers: Test.Hold}\n"
	    "  - {name: round, function: come_round, answers: Script.Values}\n"
	    "  - {name: all@2, function: some, takes: Script.Values, answers: Script.Values}\n"
	    "tells: [{name: changed, type: Script.Values}]\n"
	    "publishes: [{name: total, type: Script.Values}]\n";
	player.Put("tally", "side: client\n");
	player.PutScript("tally", "tally", offers);
	module("tally", "library");
	player.Put("shopper", "side: client\n");
	player.PutScript("shopper", "shopper", "capabilities: [\"call:tally/add\", \"call:tally/all\"]\n");
	module("shopper", "caller");
	const Start start{player};
	CHECK(start.mods.Find("shopper")->asks == Names{"call:tally/add", "call:tally/all"});
	Sim::SimWorld world{1.0, 1};
	world.ShowInSnapshots<ScriptTest::Hold>();
	world.RegisterCommand<ScriptTest::Pong>([](Sim::SimWorld &, const ScriptTest::Pong &) {});
	Script::ScriptHost scripts{start.files};
	scripts.SendCommandsTo(world, Sim::Controller{});
	scripts.ReadFrom(Sim::Capture(world));
	Sim::DefinitionRegistry definitions{start.files};
	Script::LoadDefinitions(definitions, Script::kScreenScriptDirectory);
	CHECK(scripts.LoadAll(definitions, {}, Script::Reach::Screen) == 1);
	const std::vector<Script::ScriptOffer> offered = scripts.Offers();
	REQUIRE(offered.size() == 7);
	CHECK(App::DescribeOffer(offered[0]) == "call:tally/add, which takes Script.Values");
	CHECK(
	    App::DescribeOffer(offered[2]) ==
	    "call:tally/hold, which takes Test.Ping and answers Test.Hold");
	CHECK(App::DescribeOffer(offered[3]) == "call:tally/round, which answers Script.Values");
	CHECK(App::DescribeOffer(offered[5]) == "tally/changed, an event of Script.Values");
	CHECK(App::DescribeOffer(offered[6]) == "{{tally_total}}, a value of Script.Values");

	// The caller's module imports more than its definition asks for, which is another reason.
	REQUIRE(start.Line("shopper", &scripts).lacks.size() == 1);
	CHECK(start.Line("shopper", &scripts).lacks[0].why == ModWhy::ScriptRefused);
	player.PutScript(
	    "shopper", "shopper",
	    "capabilities: [\"call:tally/add\", \"call:tally/all\", \"call:tally/bid\", "
	    "\"call:tally/hold\", "
	    "\"call:tally/odd\", \"call:tally/round\", \"call:tally/all@2\"]\n");
	Sim::DefinitionRegistry later{start.files};
	Script::LoadDefinitions(later, Script::kScreenScriptDirectory);
	CHECK(scripts.LoadAll(later, {}, Script::Reach::Screen) == 1);
	const App::ModStatus line = start.Line("shopper", &scripts);
	CHECK(line.loaded);
	REQUIRE(line.lacks.size() == 1);
	CHECK(line.lacks[0].why == ModWhy::NeedsFunction);
	CHECK(line.lacks[0].names == Names{"shopper", "tally/all"});
}


TEST_CASE("Mods: a change is made to the list as its file has it now, and to none that does not read")
{
	const Player player;
	for (const char *mod : {"alpha", "beta", "gamma"})
		player.Put(mod);
	Start start{player};
	const auto turnOff = [](std::string_view mod)
	{
		return [mod](App::ModList &list)
		{ std::ranges::find(list.mods, mod, &App::ModEntry::mod)->enabled = false; };
	};
	start.mods.Change(turnOff("alpha"));
	CHECK(Start{player}.Why("alpha") == ModWhy::Off);

	// By hand meanwhile: another order, and another one off.
	player.scratch.Put(
	    "config/mods.yaml", "version: 1\nmods: [{mod: gamma}, {mod: beta, enabled: false}]\n");
	start.mods.Change(turnOff("gamma"));
	REQUIRE(start.mods.List().mods.size() == 3);
	CHECK(start.mods.List().mods[0].mod == "gamma");
	CHECK_FALSE(start.mods.List().mods[0].enabled);
	CHECK_FALSE(start.mods.List().mods[1].enabled);
	CHECK(start.mods.List().mods[2].enabled);
	CHECK(Start{player}.mods.List().mods[0].mod == "gamma");

	const std::string halfWritten = "version: 1\nmods: [{mod: gamma";
	player.scratch.Put("config/mods.yaml", halfWritten);
	CHECK_THROWS_WITH_AS(
	    start.mods.Change(turnOff("beta")), doctest::Contains("does not read, so it is not changed"),
	    std::runtime_error);
	CHECK(Core::ReadTextFile(player.list) == halfWritten);
	CHECK(start.mods.List().mods[2].enabled);
}


TEST_CASE("Mods: a maker's words are cut to a length, on one line, and markup is not read in them")
{
	const Player player;
	player.Put(
	    "loud", "name: \"" + std::string(200, 'x') +
	                "\"\nabout: \"one\\ntwo <b>three</b>\"\nauthor: \"[[mods.why.off]]\"\n");
	const App::ModStatus line = Start{player}.Line("loud");
	CHECK(line.name == std::string(48, 'x') + "…");
	CHECK(line.about == "one two <b>three</b>");
	CHECK(line.author == "[mods.why.off]]");
}


TEST_CASE("Mods: turning one on offers all it requires, all the way down, in an order that works")
{
	const Player player;
	player.Put("apple", "requires: [cheese, bread]\n");
	player.Put("bread", "requires: [cheese, engine]\n");
	player.Put("cheese");
	player.Put("one", "requires: [two]\n");
	player.Put("two", "requires: [one]\n");
	player.Put("wants-one", "requires: [one]\n");
	player.Put("wants-gone", "requires: [wants-more]\n");
	player.Put("wants-more", "requires: [gone]\n");
	player.Put("wants-future", "requires: [future]\n");
	player.Put("future", "engine: 99.0.0\n");
	Start start{player};
	App::Mods &mods = start.mods;
	mods.Carry(App::ModDeed::AllOff, {}, mods.Plan(App::ModDeed::AllOff, {}));
	CHECK(Start{player}.loaded.empty());

	const App::ModPlan plan = mods.Plan(App::ModDeed::On, "apple");
	CHECK_FALSE(plan.refused);
	CHECK(std::ranges::is_permutation(plan.others, Names{"bread", "cheese"}));
	CHECK(plan.list.mods[0].mod == "cheese");
	CHECK(plan.list.mods[1].mod == "bread");
	CHECK(plan.list.mods[2].mod == "apple");
	mods.Carry(App::ModDeed::On, "apple", plan);
	CHECK(
	    Start{player}.loaded ==
	    std::vector<Sim::ModVersion>{{"cheese", ""}, {"bread", ""}, {"apple", ""}});

	const auto refused = [&](std::string_view mod)
	{
		const App::ModPlan no = mods.Plan(App::ModDeed::On, mod);
		REQUIRE(no.refused);
		CHECK_THROWS_AS(mods.Carry(App::ModDeed::On, mod, no), std::runtime_error);
		return Names{
		    no.refused->mod,
		    std::string{App::kModWhyKeys.at(static_cast<std::size_t>(no.refused->reason.why))},
		    no.refused->reason.names.back()};
	};
	CHECK(refused("one") == Names{"one", "needs_each", "two"});
	CHECK(refused("wants-one") == Names{"one", "needs_each", "two"});
	CHECK(refused("wants-gone") == Names{"wants-more", "needs_absent", "gone"});
	CHECK(refused("wants-future") == Names{"future", "newer_engine", "0.1.0"});

	// One off takes with it what requires it, which stays on in the list and is back with it.
	const App::ModPlan off = mods.Plan(App::ModDeed::Off, "cheese");
	CHECK(off.others == Names{"bread", "apple"});
	mods.Carry(App::ModDeed::Off, "cheese", off);
	CHECK(Start{player}.loaded.empty());
	CHECK(mods.Plan(App::ModDeed::On, "cheese").others.empty());
	mods.Carry(App::ModDeed::On, "cheese", mods.Plan(App::ModDeed::On, "cheese"));
	CHECK(Start{player}.loaded.size() == 3);

	// What requires another does not go before it; anything else goes where the player has it.
	const App::ModPlan up = mods.Plan(App::ModDeed::Earlier, "bread");
	REQUIRE(up.refused);
	CHECK(up.refused->mod == "bread");
	CHECK(up.refused->reason.why == ModWhy::NeedsAfter);
	CHECK(mods.Plan(App::ModDeed::Later, "bread").refused->mod == "apple");
	const App::ModPlan later = mods.Plan(App::ModDeed::Later, "apple");
	CHECK_FALSE(later.refused);
	CHECK(later.list.mods[3].mod == "apple");
	CHECK(mods.Plan(App::ModDeed::Earlier, "cheese").list == mods.List());

	// All off, and those back that were on.
	mods.Carry(App::ModDeed::AllOff, {}, mods.Plan(App::ModDeed::AllOff, {}));
	CHECK(mods.HasBack());
	mods.Carry(App::ModDeed::AllBack, {}, mods.Plan(App::ModDeed::AllBack, {}));
	CHECK_FALSE(mods.HasBack());
	CHECK(Start{player}.loaded.size() == 3);
	CHECK_FALSE(Start{player}.mods.Find("one") == nullptr);
	CHECK(Start{player}.Why("one") == ModWhy::Off);

	// The player agreed to a plan that the file, changed by hand since, makes another.
	const App::ModPlan agreed = mods.Plan(App::ModDeed::Off, "cheese");
	player.scratch.Put(
	    "config/mods.yaml",
	    "version: 1\nmods: [{mod: cheese}, {mod: apple, enabled: false}, {mod: bread}]\n");
	CHECK_THROWS_WITH_AS(
	    mods.Carry(App::ModDeed::Off, "cheese", agreed), doctest::Contains("changed meanwhile"),
	    std::runtime_error);
	CHECK(mods.List().mods[0].enabled);
	CHECK(mods.Plan(App::ModDeed::Off, "cheese").others == Names{"bread"});
}


TEST_CASE("Mods: the console lists them, and turns one on and off, at once where it can")
{
	const Player player;
	player.Put("frame", "side: client\n");
	player.scratch.Put("user/mods/frame/ui/frame.rcss", "body {}");
	player.Put("dials", "name: Dials\nrelease: 2.0.0\nside: client\nrequires: [frame]\n");
	player.scratch.Put("user/mods/dials/ui/dials.rml", "<rml/>");
	player.Put("goods");
	player.scratch.Put("user/mods/goods/defs/goods/beer.yaml", "version: 1\n");
	player.Put("over-goods", "side: client\nrequires: [goods]\n");
	player.scratch.Put("user/mods/over-goods/ui/goods.rml", "<rml/>");
	player.scratch.Put(
	    "config/mods.yaml",
	    "version: 1\nmods: [{mod: dials, enabled: false}, {mod: frame, enabled: false}, "
	    "{mod: goods, enabled: false}, {mod: over-goods, enabled: false}]\n");
	Start start{player};
	Ui::StringTable strings;
	strings.Load(start.files, "en");
	Console::Console console;
	App::ModChange change;
	console.RegisterCommand(
	    "mods", "",
	    [&](Console::Console &into, std::span<const std::string> arguments)
	    {
		    App::RunModsCommand(
		        into, arguments, start.mods,
		        App::ModWays{
		            [&] { change = App::ShowLiveMods(start.mods, start.files); },
		            [&] { return App::DescribeMods(start.mods, start.files, nullptr, nullptr); }},
		        &strings);
	    });
	const auto say = [&](std::string_view line)
	{
		const std::size_t before = console.Lines().size();
		console.Execute(line);
		Names said;
		for (std::size_t index = before; index < console.Lines().size(); ++index)
			said.push_back(console.Lines()[index].text);
		return said;
	};
	const auto has = [](const Names &lines, std::string_view text)
	{
		return std::ranges::any_of(
		    lines, [&](const std::string &line) { return line.find(text) != std::string::npos; });
	};

	Names said = say("mods");
	CHECK(has(said, "dials: off, not loaded, Dials 2.0.0"));
	CHECK(has(say("mods on dials"), "dials needs frame, off now: 'mods on dials needs'"));
	CHECK_FALSE(start.files.Exists("ui/dials.rml"));
	said = say("mods on dials needs");
	CHECK(has(said, "dials: on, loaded"));
	CHECK(has(said, "frame: on, loaded"));
	CHECK(has(said, "Moved before what needs them: frame"));
	CHECK(start.files.Exists("ui/dials.rml"));
	CHECK(std::ranges::is_permutation(change.shown, Names{"mod:dials", "mod:frame"}));

	// The order is the mounts' from the next start on.
	CHECK(App::OrderWaits(start.mods, start.files));
	CHECK_FALSE(App::OrderWaits(Start{player}.mods, Start{player}.files));

	said = say("mods off frame");
	CHECK(has(said, "frame: off, not loaded"));
	CHECK(has(said, "dials: on, not loaded"));
	CHECK(has(said, "It needs frame, which is off."));
	CHECK_FALSE(start.files.Exists("ui/dials.rml"));

	// Content waits for the next start, and so do screens that require it.
	said = say("mods on over-goods needs");
	CHECK(has(said, "goods: on, not loaded"));
	CHECK(has(said, "It loads at the next start."));
	CHECK_FALSE(start.files.Exists("ui/goods.rml"));
	Start next{player};
	CHECK(next.files.Exists("ui/goods.rml"));
	CHECK(next.loaded.size() == 2);
	next.mods.Carry(App::ModDeed::Off, "goods", next.mods.Plan(App::ModDeed::Off, "goods"));
	CHECK(App::ShowLiveMods(next.mods, next.files).hidden == Names{"mod:over-goods"});
	CHECK(next.Why("goods") == ModWhy::GoesNextStart);

	CHECK(has(say("mods off nothing"), "there is no mod 'nothing'"));
	CHECK(has(say("mods sideways"), "takes on <name> [needs]"));
	CHECK(has(say("mods all back"), "no mods were turned off at once"));
	say("mods all off");
	CHECK(App::DescribeMods(start.mods, start.files, nullptr, nullptr)[0].enabled == false);
	CHECK(has(say("mods all back"), "goods: on"));
}


TEST_CASE("Mods: windows, panels, keys and texts come and go with a mod as the game runs")
{
	const Player player;
	const std::filesystem::path meter = player.scratch.Path("user/mods/meter");
	std::filesystem::create_directories(meter.parent_path());
	std::filesystem::copy(
	    std::filesystem::path{JETTISON_TEST_MODS_DIR} / "meter", meter,
	    std::filesystem::copy_options::recursive);
	std::filesystem::copy_file(
	    std::filesystem::path{JETTISON_TEST_MOD_SCRIPTS} / "meter-c.wasm",
	    meter / "ui/scripts/meter.wasm");
	player.Put("clock", "side: client\n");
	player.scratch.Put("user/mods/clock/ui/panels/clock.yaml", "version: 1\ndocument: ui/clock.rml\n");
	player.scratch.Put(
	    "user/mods/clock/ui/clock.rml",
	    "<rml><head><title>Clock</title><link type=\"text/rcss\" href=\"/ui/base.rcss\"/></head><body "
	    "class=\"panel\"><p id=\"now\">noon</p></body></rml>");
	player.scratch.Put("user/mods/clock/strings/en/clock.yaml", "version: 1\nclock: {now: Noon}\n");
	player.scratch.Put(
	    "config/mods.yaml", "version: 1\nmods: [{mod: meter}, {mod: clock, enabled: false}]\n");

	const Test::LogCapture log{{}, Core::Severity::Warning};
	App::RegisterArrangeScreenTypes();
	App::RegisterPanelTypes();
	Start start{player};
	CHECK(start.mods.Find("meter")->live);
	Host::Options options{App::SessionMounts(start.files), 1.0, 0};
	options.scripts = Script::HostLimits{};
	Host::Session session{std::move(options), std::make_unique<Host::Game>()};
	Input::InputSystem input;
	Input::DefineShellActions(input);
	input.PushContext(Input::kModContext);
	Console::Console console;
	App::Settings settings{player.scratch.Path("config/settings.yaml")};
	settings.Load(input);
	Ui::UiSystem ui{start.files, 1280, 720};
	ui.LoadFont("fonts/Roboto-Medium.ttf");
	ui.LoadFont("fonts/Hack-Regular.ttf");
	ui.SetLanguage("en");
	ui.SetInput(input);
	Core::Config kept;
	App::HudPanels panels{ui, kept, [] {}};
	App::ModScreens screens{ui, start.files, session.Scripts(), panels};
	App::ModActions actions{
	    input, settings, console, session.Scripts().Actions(),
	    [&](std::string_view script, Script::ActionPressed pressed)
	    { screens.Act(script, std::move(pressed)); }};
	screens.ReadPanels();
	double seconds = 0.0;
	const auto frames = [&]
	{
		constexpr int kAFew = 3;
		for (int frame = 0; frame < kAFew; ++frame)
		{
			screens.Deliver(seconds += 1.0 / 60.0);
			panels.Update();
			ui.Update(seconds);
		}
	};
	const auto turn = [&](App::ModDeed deed, std::string_view mod)
	{
		start.mods.Carry(deed, mod, start.mods.Plan(deed, mod));
		App::FollowMods(
		    App::ShowLiveMods(start.mods, start.files), start.files, session, actions, &screens, &ui);
		frames();
	};
	const Names meterAlone{"@meter/ui/meter/meter.rml"};
	frames();
	CHECK(ui.ShownDocuments() == meterAlone);

	turn(App::ModDeed::Off, "meter");
	CHECK(ui.ShownDocuments().empty());
	CHECK(session.Scripts().Scripts().empty());
	CHECK(console.Ask("meter")[0].text.find("is off") != std::string::npos);

	turn(App::ModDeed::On, "clock");
	CHECK(ui.ShownDocuments() == Names{"@clock/ui/clock.rml"});
	CHECK(ui.Strings().Find("clock.now") == "Noon");

	turn(App::ModDeed::On, "meter");
	CHECK(ui.ShownDocuments().size() == 2);
	CHECK(session.Scripts().Scripts().size() == 1);
	turn(App::ModDeed::Off, "clock");
	CHECK(ui.ShownDocuments() == meterAlone);
	CHECK_FALSE(ui.Strings().Find("clock.now"));

	// And again, as often as the player likes.
	for (int time = 0; time < 20; ++time)
	{
		turn(App::ModDeed::Off, "meter");
		turn(App::ModDeed::On, "meter");
	}
	CHECK(ui.ShownDocuments() == meterAlone);
	CHECK_FALSE(log.Contains(""));
}


TEST_CASE("Mods: one that asks for more than when it was turned on stays on, and what is new is said")
{
	const Player player;
	player.Put("bids", "side: client\n");
	player.PutScript("bids", "bids", "capabilities: [ui, \"send:Trade.Bid\"]\n");
	CHECK(Start{player}.loaded.size() == 1);
	CHECK(Start{player}.mods.List().mods[0].asked == std::optional{Names{"send:Trade.Bid", "ui"}});

	// For less, or the same, there is nothing to say.
	player.PutScript("bids", "bids", "capabilities: [ui]\n");
	CHECK(Start{player}.Line("bids").news.empty());
	player.PutScript(
	    "bids", "bids", "capabilities: [ui, actions, \"send:Trade.Bid\", \"send:Trade.Ask\"]\n");
	const Names news{"actions", "send:Trade.Ask"};
	CHECK(Start{player}.Line("bids").news == news);

	// It is loaded all the same, and is new at every start until the player has seen it.
	Start start{player};
	CHECK(start.Line("bids").loaded);
	CHECK_FALSE(start.Line("bids").why);
	CHECK(start.Line("bids").news == news);
	Ui::StringTable strings;
	strings.Load(start.files, "en");
	CHECK(
	    App::ModLines(start.Line("bids"), &strings).back() ==
	    "  It asks for more than when it was turned on: has keys of its own, which you choose; gives "
	    "the "
	    "game commands: Trade.Ask");
	start.mods.SeeAsks("bids");
	CHECK(start.Line("bids").news.empty());
	CHECK(Start{player}.Line("bids").news.empty());
}


TEST_CASE("Mods: how far one may go is the player's, in the game's areas that it asks for anything of")
{
	const Player player;
	player.Put("bids", "side: client\n");
	player.PutScript("bids", "bids", "capabilities: [ui, \"send:Trade.Bid\", \"read:Test.Hold\"]\n");
	player.Put("plain", "side: client\n");
	std::vector<App::Area> areas{{"trade", {"Trade.Bid", "Test.Hold"}}, {"flight", {"Flight.Turn"}}};
	static_assert(App::kModsBegin == App::Allowance::Act);
	Start start{player};
	Console::Console console;
	console.RegisterCommand(
	    "mods", "",
	    [&](Console::Console &into, std::span<const std::string> arguments)
	    {
		    App::RunModsCommand(
		        into, arguments, start.mods,
		        {[] {},
		         [&] { return App::DescribeMods(start.mods, start.files, nullptr, nullptr, areas); },
		         areas},
		        nullptr);
	    });
	const auto status = [&](const Start &of, std::size_t place)
	{ return App::DescribeMods(of.mods, of.files, nullptr, nullptr, areas)[place]; };

	// All that it asks for, until the player says less; and no keyboard until they say so.
	using Set = std::vector<App::AreaAllowance>;
	CHECK(status(start, 0).areas == Set{{"trade", App::Allowance::Act}});
	CHECK_FALSE(status(start, 0).keyboard);
	CHECK(status(start, 1).areas.empty());
	const auto last = [&](std::string_view line) { return console.Ask(line).back().text; };
	CHECK(last("mods allow bids trade look") == "  trade: look");
	CHECK(
	    last("mods allow bids mining look").find("has no area 'mining'; it has trade, flight") !=
	    std::string::npos);
	CHECK(last("mods allow bids trade everything").find("nothing, look or act") != std::string::npos);
	CHECK(last("mods allow nobody trade look").find("there is no mod 'nobody'") != std::string::npos);
	CHECK(last("mods keyboard bids on").find("take the keyboard") != std::string::npos);
	const Start next{player};
	CHECK(status(next, 0).areas == Set{{"trade", App::Allowance::Look}});
	CHECK(status(next, 0).keyboard);
	CHECK(next.mods.List() == start.mods.List());

	// A game may begin an area lower, and hold mods below what the player set or would set.
	areas[0].modsMost = App::Allowance::Nothing;
	CHECK(status(start, 0).areas == Set{{"trade", App::Allowance::Nothing}});
	CHECK(
	    last("mods allow bids trade look").find("lets mods do no more in 'trade' than nothing") !=
	    std::string::npos);
	areas[0].modsMost = App::Allowance::Act;
	areas[0].mods = App::Allowance::Nothing;
	CHECK(status(start, 0).areas == Set{{"trade", App::Allowance::Look}});

	// Turning it off and on leaves them.
	start.mods.Carry(App::ModDeed::Off, "bids", start.mods.Plan(App::ModDeed::Off, "bids"));
	start.mods.Carry(App::ModDeed::On, "bids", start.mods.Plan(App::ModDeed::On, "bids"));
	CHECK(status(start, 0).areas == Set{{"trade", App::Allowance::Look}});

	// A list that has nothing of it begins where the game says.
	std::filesystem::remove(player.list);
	CHECK(status(Start{player}, 0).areas == Set{{"trade", App::Allowance::Nothing}});
}


TEST_CASE(
    "Mods: one that asks for the player's instruments has an area for them, which a game may have its "
    "own of")
{
	const Player player;
	player.Put("synth", "side: client\n");
	player.PutScript(
	    "synth", "synth",
	    "capabilities: [ui, midi, files]\nevents:\n  - {event: Midi.Heard, function: on_heard}\n");
	const Start start{player};
	const auto status = [&](std::vector<App::Area> areas)
	{
		return App::DescribeMods(
		    start.mods, start.files, nullptr, nullptr, App::WithOwnAreas(std::move(areas)))[0];
	};
	using Set = std::vector<App::AreaAllowance>;
	CHECK(status({}).asks == std::vector<std::string>{"files", "midi", "ui"});
	CHECK(status({}).areas == Set{{"midi", App::Allowance::Act}});
	CHECK(
	    status({{"midi", {"midi"}, App::Allowance::Act, App::Allowance::Look}}).areas ==
	    Set{{"midi", App::Allowance::Look}});
}


TEST_CASE("Mods: one turned on before a start is counted as gone well is new to the next start still")
{
	const Player player;
	player.Put("newcomer");
	player.scratch.Put("config/mods.yaml", "version: 1\nmods: [{mod: late, enabled: false}]\n");
	player.Put("late");
	const auto start = [&](App::Mods &mods)
	{
		Vfs::FileSystem files;
		mods.GuardStart();
		App::MountAssets(
		    files, JETTISON_ASSET_SOURCE_DIR, {}, player.scratch.Path("user"), player.list, &mods);
	};
	App::Mods first;
	start(first);
	first.Carry(App::ModDeed::On, "late", first.Plan(App::ModDeed::On, "late"));
	first.FinishStart();

	// This one breaks, and the newcomer has been through a start that did not.
	App::Mods second;
	start(second);
	CHECK(second.Doubted().empty());
	App::Mods third;
	start(third);
	CHECK(third.Doubted() == Names{"late"});
}


TEST_CASE("Mods: what was turned on before a start that did not finish is left out of the next")
{
	const Player player;
	player.Put("steady");
	player.Put("needs-wild", "requires: [wild]\n");

	// A run of the program, which goes well or ends before it has.
	const auto run = [&](bool goesWell)
	{
		Vfs::FileSystem files;
		App::Mods mods;
		mods.GuardStart();
		App::MountAssets(
		    files, JETTISON_ASSET_SOURCE_DIR, {}, player.scratch.Path("user"), player.list, &mods);
		if (goesWell)
			mods.FinishStart();
		std::pair<Names, Names> ran;
		for (const Sim::ModVersion &mod : App::LoadedMods(mods, files))
			ran.first.push_back(mod.mod);
		ran.second = mods.Doubted();
		return ran;
	};
	using Ran = std::pair<Names, Names>;
	CHECK(run(true) == Ran{{"steady"}, {}});
	CHECK(run(false) == Ran{{"steady"}, {}});

	// One that was there through a start that went well is not doubted for another that breaks one.
	player.Put("wild");
	const Names all{"steady", "wild"};
	CHECK(run(false).first == all);

	// Nor is one that came after it.
	player.Put("zz-new");
	CHECK(run(true) == Ran{{"steady", "zz-new"}, {"wild"}});
	std::filesystem::remove_all(player.scratch.Path("user/mods/zz-new"));
	CHECK(run(true) == Ran{{"steady"}, {"wild"}});

	// Left out until the player says: again, which is doubted again if it breaks again, or off.
	App::Mods mods;
	Vfs::FileSystem files;
	App::MountAssets(
	    files, JETTISON_ASSET_SOURCE_DIR, {}, player.scratch.Path("user"), player.list, &mods);
	mods.Carry(App::ModDeed::On, "wild", mods.Plan(App::ModDeed::On, "wild"));
	CHECK(run(false).first == all);
	CHECK(run(true) == Ran{{"steady"}, {"wild"}});
	mods.Carry(App::ModDeed::On, "wild", mods.Plan(App::ModDeed::On, "wild"));
	CHECK(run(true).first == all);
	CHECK(run(false).first == all);
	CHECK(run(false) == Ran{all, {}});
}
