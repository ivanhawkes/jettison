#include "Mods.h"

#include <doctest/doctest.h>

#include <algorithm>
#include <filesystem>
#include <format>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <jettison/app/Mounts.h>
#include <jettison/core/File.h>
#include <jettison/host/Session.h>
#include <jettison/script/ScriptHost.h>
#include <jettison/test/LogCapture.h>
#include <jettison/test/Scratch.h>
#include <jettison/ui/StringTable.h>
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
	isWhy("one", ModWhy::NeedsEachOther, {"two"});
	isWhy("three", ModWhy::NeedsEachOther, {"one"});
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
	CHECK(line.author == "[[mods.why.off]]");
}
