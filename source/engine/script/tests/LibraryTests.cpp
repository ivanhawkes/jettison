// Mods that serve other mods (J233): what one offers, and others call on.
#include "../src/Bindings.h"
#include "TestTypes.h"

#include <jettison/core/File.h>
#include <jettison/script/Screens.h>
#include <jettison/script/ScriptDefinition.h>
#include <jettison/script/ScriptEvents.h>
#include <jettison/script/ScriptHost.h>
#include <jettison/sim/CommandQueue.h>
#include <jettison/sim/DefinitionRegistry.h>
#include <jettison/sim/SimWorld.h>
#include <jettison/sim/Snapshot.h>
#include <jettison/test/LogCapture.h>
#include <jettison/test/Scratch.h>
#include <jettison/vfs/FileSystem.h>

#include <doctest/doctest.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <format>
#include <fstream>
#include <functional>
#include <initializer_list>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

using namespace Jettison;

namespace
{
constexpr std::array<const char *, 2> kLanguages{"", "_rs"};
constexpr Sim::Controller kPlayer{Sim::ControllerKind::Ai, 9};

struct Said : Test::LogCapture
{
	Said() : Test::LogCapture{"script"}
	{
	}
};


Script::ScriptDefinition Library(const std::string &language = "")
{
	Script::ScriptDefinition definition;
	definition.module = "library" + language + ".wasm";
	definition.capabilities = {"send:Test.Pong", "read:Test.Hold", "call:user/back"};
	definition.events = {{"Script.Ready", "on_begun"}};
	definition.offers = {
	    {"add", "add", "Script.Values", ""},
	    {"all", "all", "", "Script.Values"},
	    {"bid", "bid", "Test.Ping", ""},
	    {"hold", "hold", "Test.Ping", "Test.Hold"},
	    {"odd", "odd", "Script.Values", "Script.Values"},
	    {"round", "come_round", "", "Script.Values"},
	    {"all@2", "some", "Script.Values", "Script.Values"}};
	definition.tells = {{"changed", "Script.Values"}};
	definition.publishes = {{"total", "Script.Values"}};
	return definition;
}


Script::ScriptDefinition Caller(const std::string &language = "", const std::string &module = "caller")
{
	Script::ScriptDefinition definition;
	definition.module = module + language + ".wasm";
	for (const Script::FunctionOffer &offer : Library().offers)
		definition.capabilities.push_back("call:tally/" + offer.name);
	if (module == "caller")
		definition.inputs = {{"asks", "asks"}};
	definition.offers = {{"back", "back", "", "Script.Values"}};
	return definition;
}


// The library's mod, its caller's, and another of the caller's module, over a world with one ship.
struct Mods
{
	Test::Scratch scratch{"script-library"};
	Vfs::FileSystem files;
	Sim::SimWorld world{1.0 / 60.0, 1};
	Sim::Snapshot snapshot;
	entt::entity ship{entt::null};


	Mods()
	{
		ScriptTest::RegisterTypes();
		const auto put = [&](const char *mod, const char *module, const char *name)
		{
			std::filesystem::create_directories(scratch.Path(mod));
			for (const char *language : kLanguages)
				std::filesystem::copy_file(
				    std::filesystem::path{JETTISON_SCRIPT_TEST_MODULES} /
				        std::format("{}{}.wasm", module, language),
				    scratch.Path(mod) / std::format("{}{}.wasm", name, language));
			files.AddMount({std::string{"mod:"} + mod, scratch.Path(mod), false});
		};
		put("tally", "library", "library");
		put("user", "caller", "caller");
		put("another", "caller", "another");
		world.RegisterCommand<ScriptTest::Pong>([](Sim::SimWorld &, const ScriptTest::Pong &) {});
		world.ShowInSnapshots<ScriptTest::Hold>();
		ship = world.Registry().create();
		world.Registry().emplace<ScriptTest::Hold>(ship, 40, "ab");
		snapshot = Sim::Capture(world);
	}


	void Serve(Script::ScriptHost &host)
	{
		host.SendCommandsTo(world, kPlayer);
		host.ReadFrom(snapshot);
	}


	std::vector<ScriptTest::Pong> Sent()
	{
		std::vector<ScriptTest::Pong> sent;
		for (const entt::meta_any &command : world.Commands().Pending())
			if (const auto *pPong = command.try_cast<ScriptTest::Pong>())
				sent.push_back(*pPong);
		return sent;
	}


	std::int32_t Ship() const
	{
		return static_cast<std::int32_t>(entt::to_integral(ship));
	}
};


std::int32_t Ask(
    Script::ScriptHost &host, std::string_view script, std::string_view function,
    std::initializer_list<std::int32_t> arguments = {})
{
	const auto result = host.Call(script, function, std::vector<std::int32_t>{arguments});
	REQUIRE(result);
	REQUIRE(result->size() == 1);
	return result->front();
}


Script::ScriptStatus StatusOf(const Script::ScriptHost &host, std::string_view name)
{
	for (const Script::ScriptStatus &status : host.Scripts())
		if (status.name == name)
			return status;
	return {};
}


// Each module of the library's against each of the caller's.
void WithEach(
    const std::function<void(Mods &, Script::ScriptHost &)> &test, Script::HostLimits limits = {})
{
	for (const char *library : kLanguages)
		for (const char *caller : kLanguages)
		{
			CAPTURE(library);
			CAPTURE(caller);
			Mods mods;
			Script::ScriptHost host{mods.files, limits};
			mods.Serve(host);
			host.Load("tally", Library(library));
			host.Load("user", Caller(caller));
			test(mods, host);
		}
}
} // namespace


TEST_CASE("Script library: the bindings checked in are the ones the suite's two mods make")
{
	ScriptTest::RegisterTypes();
	Script::RegisterTypes();
	Script::Bindings bindings;
	for (const auto &[mod, definition] : {std::pair{"tally", Library()}, std::pair{"user", Caller()}})
	{
		const auto shaped = [&](const std::string &name)
		{ return name.empty() ? nullptr : &bindings.Layout(Reflect::Resolve(name)); };
		std::vector<Script::OfferLayout> offers;
		for (const Script::FunctionOffer &offer : definition.offers)
			offers.push_back({offer.name, shaped(offer.takes), shaped(offer.answers)});
		for (const Script::NamedShape &event : definition.tells)
			offers.push_back({event.name, shaped(event.type), nullptr, Script::OfferKind::Event});
		for (const auto &[name, text] :
		     {std::pair{std::format("{}.h", mod), Script::LibraryHeader(mod, offers)},
		      std::pair{std::format("{}.rs", mod), Script::LibraryRustModule(mod, offers)}})
		{
			CAPTURE(name);
			const std::filesystem::path checked =
			    std::filesystem::path{JETTISON_SCRIPT_TEST_SOURCES} / name;
			const std::filesystem::path written =
			    std::filesystem::path{JETTISON_SCRIPT_TEST_OUTPUT} / name;
			if (!std::filesystem::exists(checked) || Core::ReadTextFile(checked) != text)
			{
				std::ofstream{written, std::ios::binary} << text;
				FAIL_CHECK(
				    "tests/scripts/", name, " is not what its mod makes; what it makes is at ",
				    written.string());
			}
		}
	}

	// And those the host writes, for the mods loaded.
	Mods mods;
	Script::ScriptHost host{mods.files};
	mods.Serve(host);
	host.Load("tally", Library());
	const std::vector<Script::LibraryBindings> written = host.WriteLibraries();
	REQUIRE(written.size() == 1);
	CHECK(written[0].mod == "tally");
	CHECK(
	    written[0].header ==
	    Core::ReadTextFile(std::filesystem::path{JETTISON_SCRIPT_TEST_SOURCES} / "tally.h"));
	CHECK(
	    written[0].rust ==
	    Core::ReadTextFile(std::filesystem::path{JETTISON_SCRIPT_TEST_SOURCES} / "tally.rs"));
}


TEST_CASE("Script library: two mods share the one list a third keeps, which is told who calls")
{
	WithEach(
	    [](Mods &, Script::ScriptHost &host)
	    {
		    host.Load("another", Caller("", "another"));
		    CHECK(Ask(host, "user", "add", {3}) == 1);
		    CHECK(Ask(host, "another", "add", {4}) == 1);
		    for (const char *script : {"user", "another"})
		    {
			    CHECK(Ask(host, script, "count") == 2);
			    CHECK(Ask(host, script, "sum") == 7);
			    CHECK(Ask(host, script, "last") == std::string_view{"another"}.size());
		    }

		    // It began before the first call, and once.
		    CHECK(Ask(host, "user", "odd", {5}) == 1);
		    host.Advance(1.0);
		    CHECK(Ask(host, "user", "odd", {5}) == 1);
		    for (const Script::ScriptStatus &status : host.Scripts())
			    CHECK(status.traps == 0);
	    });
}


TEST_CASE(
    "Script library: it acts by its own grants, and what its caller may not do it does not for it")
{
	WithEach(
	    [](Mods &mods, Script::ScriptHost &host)
	    {
		    CHECK(Ask(host, "user", "bid", {mods.Ship(), 7}) == 1);
		    REQUIRE(mods.Sent().size() == 1);
		    CHECK(mods.Sent()[0].total == 7);
		    CHECK(mods.Sent()[0].text == "user");
		    CHECK(mods.Sent()[0].sender == kPlayer);

		    // What it read itself is handed on as it is.
		    CHECK(Ask(host, "user", "hold", {mods.Ship()}) == 42);
		    CHECK(Ask(host, "user", "hold", {-1}) == -1);

		    // Lowered for the caller, and not for the library.
		    const std::vector<std::string> pong{"Test.Pong"};
		    const std::vector<std::string> hold{"Test.Hold"};
		    host.Withhold("mod:user", pong, hold);
		    CHECK(Ask(host, "user", "bid", {mods.Ship(), 8}) == 1);
		    CHECK(mods.Sent().size() == 1);
		    CHECK(Ask(host, "user", "hold", {mods.Ship()}) == -1);
		    host.Load("another", Caller("", "another"));
		    CHECK(Ask(host, "another", "bid", {mods.Ship(), 9}) == 1);
		    CHECK(mods.Sent().size() == 2);
		    CHECK(Ask(host, "another", "hold", {mods.Ship()}) == 42);

		    // For the library, whoever calls.
		    host.Withhold("mod:user", {}, {});
		    host.Withhold("mod:tally", pong, {});
		    CHECK(Ask(host, "user", "bid", {mods.Ship(), 10}) == 1);
		    CHECK(mods.Sent().size() == 2);
	    });
}


TEST_CASE("Script library: one that traps gives its caller none, and begins anew")
{
	WithEach(
	    [](Mods &, Script::ScriptHost &host)
	    {
		    const Said said;
		    CHECK(Ask(host, "user", "add", {3}) == 1);
		    CHECK(Ask(host, "user", "odd", {0}) == -1);
		    CHECK(StatusOf(host, "tally").traps == 0);

		    // A pointer past its memory, and more than may be handed: its faults, and it goes on.
		    CHECK(Ask(host, "user", "odd", {2}) == -1);
		    CHECK(said.Contains("past the end of the script's"));
		    CHECK(Ask(host, "user", "odd", {3}) == -1);
		    CHECK(said.Contains("past the 32768 one script may hand another"));
		    CHECK(StatusOf(host, "tally").traps == 2);
		    CHECK(Ask(host, "user", "count") == 1);

		    // A trap, and a call without end: what it kept in its memory went with its instance.
		    CHECK(Ask(host, "user", "odd", {1}) == -1);
		    CHECK(said.Contains("Script 'tally': odd trapped"));
		    CHECK(said.Contains(
		        "Script 'user' calls 'call:tally/odd' in vain: the script 'tally' trapped"));
		    CHECK(StatusOf(host, "tally").traps == 3);
		    CHECK(Ask(host, "user", "count") == 0);
		    CHECK(StatusOf(host, "user").traps == 0);
		    CHECK_FALSE(StatusOf(host, "tally").stopped);
	    });
}


TEST_CASE(
    "Script library: its caller pays for it, and it is not cut short for a caller with little left")
{
	WithEach(
	    [](Mods &, Script::ScriptHost &host)
	    {
		    REQUIRE(Ask(host, "user", "odd", {5}) == 1);
		    const std::uint32_t one = StatusOf(host, "tally").lastFuel;
		    REQUIRE(one > 1000);
		    CHECK(StatusOf(host, "user").lastFuel > one);
		    CHECK(StatusOf(host, "user").lastFuel < 2 * one);
		    REQUIRE(Ask(host, "user", "many", {5}) == 5);
		    CHECK(StatusOf(host, "user").lastFuel > 5 * one);

		    // More than it can pay for: it traps, and the library has lost nothing by it.
		    CHECK(Ask(host, "user", "add", {3}) == 1);
		    const std::uint64_t before = StatusOf(host, "tally").calls;
		    CHECK_FALSE(host.Call("user", "many", std::array{1'000'000}));
		    CHECK(StatusOf(host, "user").traps == 1);
		    CHECK(
		        StatusOf(host, "user").lastTrap.find("instruction limit exceeded") !=
		        std::string::npos);
		    CHECK(StatusOf(host, "tally").calls - before <= 100'000 / one + 1);
		    CHECK(StatusOf(host, "tally").traps == 0);
		    CHECK(Ask(host, "user", "count") == 1);
	    });
}


TEST_CASE("Script library: one that never ends is out of fuel, or of its caller's time and not stopped")
{
	WithEach(
	    [](Mods &, Script::ScriptHost &host)
	    {
		    CHECK(Ask(host, "user", "count") == 0);
		    CHECK_FALSE(host.Call("user", "odd", std::array{4}));
		    CHECK(StatusOf(host, "tally").traps == 1);
		    CHECK(
		        StatusOf(host, "tally").lastTrap.find("instruction limit exceeded") !=
		        std::string::npos);
	    });
	Script::HostLimits limits;
	limits.fuel = 2'000'000'000;
	limits.time = std::chrono::milliseconds{50};
	Mods mods;
	Script::ScriptHost host{mods.files, limits};
	mods.Serve(host);
	Script::ScriptDefinition library = Library();
	library.fuel = limits.fuel;
	host.Load("tally", library);
	host.Load("user", Caller());
	host.Load("another", Caller("", "another"));
	REQUIRE(Ask(host, "user", "count") == 0);
	CHECK_FALSE(host.Call("user", "odd", std::array{4}));
	CHECK(StatusOf(host, "user").stopped);
	CHECK_FALSE(StatusOf(host, "tally").stopped);
	CHECK(StatusOf(host, "tally").traps == 0);
	CHECK(Ask(host, "another", "count") == 0);
}


TEST_CASE(
    "Script library: a call that comes round to a script at work is refused, and so is one too deep")
{
	WithEach(
	    [](Mods &, Script::ScriptHost &host)
	    {
		    const Said said;
		    CHECK(Ask(host, "user", "around") == -1);
		    CHECK(said.Contains(
		        "Script 'tally' calls 'call:user/back' in vain: the script 'user' is at work"));
		    host.Load("another", Caller("", "another"));
		    CHECK(Ask(host, "another", "around") == std::string_view{"tally"}.size());
		    for (const Script::ScriptStatus &status : host.Scripts())
			    CHECK(status.traps == 0);
	    });
	Script::HostLimits limits;
	limits.calls = 1;
	WithEach(
	    [](Mods &, Script::ScriptHost &host)
	    {
		    const Said said;
		    host.Load("another", Caller("", "another"));
		    CHECK(Ask(host, "another", "around") == -1);
		    CHECK(said.Contains("calls go 1 deep at the most"));
		    CHECK(Ask(host, "another", "count") == 0);
	    },
	    limits);
}


TEST_CASE("Script library: a caller's own faults are its traps, and no input may call on a mod")
{
	WithEach(
	    [](Mods &, Script::ScriptHost &host)
	    {
		    const Said said;
		    CHECK_FALSE(host.Call("user", "much", {}));
		    CHECK(said.Contains("call:tally/add: a 'Script.Values' of"));
		    CHECK(host.Input("asks", [](std::string_view) { return 0.0; }) == 0.0);
		    CHECK(said.Contains("asks trapped: call:tally/all while answering an input"));
		    CHECK(StatusOf(host, "tally").traps == 0);
	    });
	Mods mods;
	Script::ScriptHost host{mods.files};
	mods.Serve(host);
	host.Load("tally", Library());
	host.Load("user", Caller());
	const Said said;
	CHECK_FALSE(host.Call("user", "nothing", {}));
	CHECK(said.Contains("call:tally/add: no 'Script.Values' was given"));
}


TEST_CASE(
    "Script library: a function that is not there is refused by name, and a mod that is not is waited "
    "for")
{
	Mods mods;
	Script::ScriptHost host{mods.files};
	mods.Serve(host);
	const Said said;

	// In no particular order, and with no library at all.
	host.Load("user", Caller());
	CHECK(Ask(host, "user", "count") == -1);
	CHECK(said.Contains("Script 'user' calls 'call:tally/all' in vain: no mod loaded offers it in"));
	host.Load("tally", Library());
	CHECK(Ask(host, "user", "count") == 0);

	Script::ScriptDefinition less = Library();
	less.offers.erase(less.offers.begin() + 1);
	host.Unload("user");
	host.Load("tally", less);
	try
	{
		host.Load("user", Caller());
		FAIL("it loaded");
	}
	catch (const Script::ScriptError &error)
	{
		CHECK(
		    std::string_view{error.what()} ==
		    "Script 'user': it needs 'call:tally/all', which that mod does not offer");
		CHECK(error.WhatLacks() == Script::Lack::Function);
		CHECK(error.Lacking() == "tally/all");
	}
	CHECK(StatusOf(host, "user").name.empty());

	// Of other shapes than its module was built against.
	Script::ScriptDefinition other = Library();
	other.offers[1].takes = "Script.Values";
	host.Load("tally", other);
	CHECK_THROWS_WITH_AS(
	    host.Load("user", Caller()),
	    doctest::Contains("it needs 'call:tally/all', and its module was not built against what"),
	    Script::ScriptError);

	// Nor is it answered in them, where the library changed under it.
	host.Load("tally", Library());
	host.Load("user", Caller());
	host.Load("tally", other);
	CHECK(Ask(host, "user", "count") == -1);
	host.Load("tally", Library());
	CHECK(Ask(host, "user", "count") == 0);

	// One of the world's may not lean on one of the screen's alone.
	host.Unload("tally");
	host.Load("tally", Library(), Script::Reach::Screen);
	CHECK(Ask(host, "user", "count") == -1);
	host.Unload("user");
	Script::ScriptDefinition screens = Caller();
	screens.inputs.clear();
	host.Load("user", screens, Script::Reach::Screen);
	CHECK(Ask(host, "user", "count") == 0);
}


TEST_CASE(
    "Script library: what it offers is checked as it loads, and only one script of a mod offers it")
{
	Mods mods;
	Script::ScriptHost host{mods.files};
	mods.Serve(host);
	const auto refused =
	    [&](const std::function<void(Script::ScriptDefinition &)> &change, const char *why)
	{
		Script::ScriptDefinition definition = Library();
		change(definition);
		CHECK_THROWS_WITH_AS(
		    host.Load("tally", definition), doctest::Contains(why), Script::ScriptError);
	};
	refused(
	    [](auto &each) { each.offers[0].name = "a/b"; }, "offers as 'a/b' is not a name of 1 to 64");
	refused([](auto &each) { each.offers[1].name = "add"; }, "it offers 'add' twice");
	for (const char *version : {"add@", "add@1", "add@02", "add@b", "@2", "add@2@3"})
		refused(
		    [&](auto &each) { each.offers[1].name = version; },
		    "with '@2' and on after it for a version");
	refused([](auto &each) { each.offers[1].name = "all_2"; }, "it offers 'all@2' twice");
	refused([](auto &each) { each.tells[0].type = ""; }, "it offers 'changed' with a '', a type");
	refused(
	    [](auto &each) { each.publishes[0].name = "my total"; }, "offers as 'my total' is not a name");
	refused([](auto &each) { each.tells.push_back(each.tells[0]); }, "it offers 'changed' twice");
	refused([](auto &each) { each.tells.clear(); }, "it imports 'tell', which it is not granted");
	refused(
	    [](auto &each) { each.publishes.clear(); }, "it imports 'publish', which it is not granted");
	refused(
	    [](auto &each) { each.publishes.resize(Script::HostLimits{}.values + 1, each.publishes[0]); },
	    "it publishes 65 values, more than the 64");
	for (const char *wrong : {"/changed", "tally/"})
		refused(
		    [&](auto &each) { each.events.push_back({wrong, "on_begun"}); },
		    "is not one of another mod's event: <mod>/<event>");
	refused(
	    [](auto &each) { each.events.push_back({"user/heard", "none"}); },
	    "its handler 'none' is not exported as void none(const <type> *)");
	refused(
	    [](auto &each) { each.offers[0].takes = "Test.Inner"; },
	    "it offers 'add' with a 'Test.Inner', a type this game does not give scripts");
	refused(
	    [](auto &each) { each.offers[0].function = "all"; },
	    "what it offers as 'add' is not exported as void all(const Script_Values *, const "
	    "jettison_string *)");
	refused(
	    [](auto &each) { each.offers[0].function = "gone"; },
	    "what it offers as 'add' is not exported");
	for (const char *wrong : {"call:", "call:tally", "call:/add", "call:tally/"})
		refused(
		    [&](auto &each) { each.capabilities.emplace_back(wrong); },
		    "is not the name of a function of another mod's");
	refused(
	    [](auto &each) { each.capabilities.pop_back(); },
	    "it imports 'call:user/back', which it is not");
	host.Load("tally", Library());
	CHECK_THROWS_WITH_AS(
	    host.Load("second", Library()),
	    doctest::Contains("its mod's script 'tally' offers 'add' already"), Script::ScriptError);

	const std::vector<Script::ScriptOffer> offers = host.Offers();
	REQUIRE(offers.size() == 9);
	CHECK(offers[3].mod == "tally");
	CHECK(offers[3].script == "tally");
	CHECK(offers[3].name == "hold");
	CHECK(offers[3].takes == "Test.Ping");
	CHECK(offers[3].answers == "Test.Hold");
	CHECK(offers[6].name == "all@2");
	CHECK(offers[7].name == "changed");
	CHECK(offers[7].kind == Script::OfferKind::Event);
	CHECK(offers[8].takes == "Script.Values");
	CHECK(offers[8].kind == Script::OfferKind::Value);
}


TEST_CASE("Script library: definitions load in any order, and what one left out took with it is told")
{
	Mods mods;
	const auto put = [&](const char *mod, const char *script, const std::string &text)
	{
		mods.scratch.Put(
		    std::format("{}/defs/scripts/{}.yaml", mod, script), "version: 1\nmodule: " + text);
	};
	const std::string calls =
	    "capabilities: ['call:tally/add', 'call:tally/all', 'call:tally/bid', "
	    "'call:tally/hold', 'call:tally/odd', 'call:tally/round', 'call:tally/all@2']\n";
	put("another", "a-first", "another.wasm\n" + calls);
	put("user", "user",
	    "caller.wasm\n" + calls + "offers: [{name: back, function: back, answers: Script.Values}]\n");
	const std::string library =
	    "library.wasm\ncapabilities: ['send:Test.Pong', 'read:Test.Hold', 'call:user/back']\noffers:\n"
	    "  - {name: add, function: add, takes: Script.Values}\n"
	    "  - {name: bid, function: bid, takes: Test.Ping}\n"
	    "  - {name: hold, function: hold, takes: Test.Ping, answers: Test.Hold}\n"
	    "  - {name: odd, function: odd, takes: Script.Values, answers: Script.Values}\n"
	    "  - {name: round, function: come_round, answers: Script.Values}\n"
	    "  - {name: all@2, function: some, takes: Script.Values, answers: Script.Values}\n";
	const std::string more = "tells: [{name: changed, type: Script.Values}]\n"
	                         "publishes: [{name: total, type: Script.Values}]\n";
	put("tally", "tally", library + "  - {name: all, function: all, answers: Script.Values}\n" + more);
	Script::ScriptHost host{mods.files};
	mods.Serve(host);
	Sim::DefinitionRegistry definitions{mods.files};
	Script::LoadDefinitions(definitions);
	REQUIRE(host.LoadAll(definitions) == 3);
	CHECK(host.Refused().empty());
	CHECK(Ask(host, "a-first", "add", {1}) == 1);

	// An update of the library without one of them: both that call it are left out, and it stays.
	put("tally", "tally", library + more);
	Sim::DefinitionRegistry later{mods.files};
	Script::LoadDefinitions(later);
	CHECK(host.LoadAll(later) == 1);
	const std::vector<Script::ScriptRefusal> refusals = host.Refused();
	REQUIRE(refusals.size() == 2);
	CHECK(refusals[0].script == "a-first");
	CHECK(refusals[0].mod == "mod:another");
	CHECK(refusals[0].lack == Script::Lack::Function);
	CHECK(refusals[1].lacking == "tally/all");
	CHECK(host.LoadAll(definitions) == 3);
	CHECK(host.Refused().empty());
}


namespace
{
// The caller that hears what the library tells.
Script::ScriptDefinition Hearing(const std::string &language = "", const std::string &module = "caller")
{
	Script::ScriptDefinition definition = Caller(language, module);
	definition.events = {{"tally/changed", "on_changed"}};
	return definition;
}


// What is published, by the script and the name.
struct Board final : Script::Screens
{
	std::map<std::string, entt::meta_any, std::less<>> values;


	bool Open(const Script::ScreenOwner &, std::string_view, std::string_view) override
	{
		return false;
	}


	void Close(const Script::ScreenOwner &, std::string_view) override
	{
	}


	void SetText(
	    const Script::ScreenOwner &, std::string_view, std::uint32_t, std::string_view) override
	{
	}


	void SetNumber(const Script::ScreenOwner &, std::string_view, std::uint32_t, double) override
	{
	}


	void SetFlag(const Script::ScreenOwner &, std::string_view, std::uint32_t, bool) override
	{
	}


	void SetRows(const Script::ScreenOwner &, std::string_view, std::uint32_t) override
	{
	}


	void Publish(
	    const Script::ScreenOwner &owner, std::string_view name, const entt::meta_any &value) override
	{
		values.insert_or_assign(std::format("{}.{}", owner.mount, name), value);
	}


	void Forget(std::string_view script) override
	{
		std::erase_if(
		    values,
		    [&](const auto &each) { return each.first.starts_with(std::format("mod:{}.", script)); });
	}
};
} // namespace


TEST_CASE("Script library: what it tells is heard by each that asks, after the frame's other events")
{
	for (const char *language : kLanguages)
	{
		CAPTURE(language);
		Mods mods;
		Script::ScriptHost host{mods.files};
		mods.Serve(host);

		// In no particular order, and by one that was there before the library.
		host.Load("another", Hearing(language, "another"));
		host.Load("tally", Library(language));
		host.Load("user", Hearing(language));
		host.Advance(0.0);
		REQUIRE(Ask(host, "user", "add", {7}) == 1);
		REQUIRE(Ask(host, "user", "add", {8}) == 1);
		CHECK(Ask(host, "user", "heard") == 0);
		host.Advance(1.0);
		CHECK(Ask(host, "user", "heard") == 208);
		CHECK(Ask(host, "another", "heard") == 208);
		host.Advance(2.0);
		CHECK(Ask(host, "user", "heard") == 208);

		// An answer to it that tells another waits a frame, so no two can hold one up.
		REQUIRE(Ask(host, "another", "echo", {2}) == 2);
		REQUIRE(Ask(host, "user", "add", {1}) == 1);
		for (const std::int32_t heard : {301, 402, 503, 503})
		{
			host.Advance(3.0);
			CHECK(Ask(host, "user", "heard") == heard);
		}

		// One that is off hears none of it, and a library that is off tells nothing.
		REQUIRE(Ask(host, "user", "add", {1}) == 1);
		host.Unload("another");
		host.Advance(4.0);
		CHECK(Ask(host, "user", "heard") == 601);
		REQUIRE(Ask(host, "user", "add", {1}) == 1);
		host.Unload("tally");
		host.Advance(5.0);
		CHECK(Ask(host, "user", "heard") == 601);

		// Nor is anything told of a game that was left for another.
		host.Load("tally", Library(language));
		REQUIRE(Ask(host, "user", "add", {1}) == 1);
		host.SetStore({});
		host.Advance(6.0);
		CHECK(Ask(host, "user", "heard") == 0);
	}
}


TEST_CASE("Script library: who an event of its own is from is never the game's to be fooled about")
{
	// A game that gives each event's commands a sender by what the event is of.
	Mods mods;
	Script::ScriptHost host{mods.files};
	bool named = false;
	host.SendCommandsTo(
	    mods.world,
	    [&](const Sim::SimEvent &event) -> std::optional<Sim::Controller>
	    {
		    named =
		        named || (event.event && event.event.type() == entt::resolve<Script::ScriptValues>());
		    return std::nullopt;
	    });
	host.ReadFrom(mods.snapshot);
	host.Load("tally", Library());
	host.Load("user", Hearing());
	REQUIRE(Ask(host, "user", "add", {7}) == 1);
	host.Advance(0.0);
	CHECK(Ask(host, "user", "heard") == 107);
	CHECK_FALSE(named);

	// A type the player keeps from the hearer is not heard of by this way either.
	const std::vector<std::string> values{"Script.Values"};
	host.Withhold("mod:user", {}, values);
	REQUIRE(Ask(host, "user", "add", {8}) == 1);
	host.Advance(1.0);
	CHECK(Ask(host, "user", "heard") == 107);
}


TEST_CASE("Script library: it tells and publishes what its definition lists, so much and no more")
{
	for (const char *language : kLanguages)
	{
		CAPTURE(language);
		Mods mods;
		Script::ScriptHost host{mods.files};
		mods.Serve(host);
		host.Load("tally", Library(language));
		host.Load("user", Hearing(language));
		const Said said;
		CHECK(Ask(host, "user", "odd", {7}) == -1);
		CHECK(said.Contains("its definition does not list 'gone' among what it tells"));
		CHECK(Ask(host, "user", "odd", {8}) == -1);
		CHECK(said.Contains("its definition does not list 'gone' among what it publishes"));
		CHECK(Ask(host, "user", "odd", {6}) == -1);
		CHECK(said.Contains("it told more than the 64 events a script may in a frame"));
		host.Advance(0.0);
		CHECK(Ask(host, "user", "heard") == 6406);
	}
}


TEST_CASE("Script library: an event that is not there is refused by name")
{
	Mods mods;
	Script::ScriptHost host{mods.files};
	mods.Serve(host);
	Script::ScriptDefinition silent = Library();
	silent.tells[0].name = "altered";
	host.Load("tally", silent);
	try
	{
		host.Load("user", Hearing());
		FAIL("it loaded");
	}
	catch (const Script::ScriptError &error)
	{
		CHECK(
		    std::string_view{error.what()} ==
		    "Script 'user': it needs 'hear:tally/changed', which that mod does not offer");
		CHECK(error.Lacking() == "tally/changed");
	}
	Script::ScriptDefinition other = Library();
	other.tells[0].type = "Test.Ping";
	host.Load("tally", other);
	CHECK_THROWS_WITH_AS(
	    host.Load("user", Hearing()),
	    doctest::Contains("it needs 'hear:tally/changed', and its module was not built against what"),
	    Script::ScriptError);
}


TEST_CASE("Script library: a value it publishes is shown by its mod and name, and goes with it")
{
	for (const char *language : kLanguages)
	{
		CAPTURE(language);
		Mods mods;
		Script::ScriptHost host{mods.files};
		mods.Serve(host);
		host.Load("tally", Library(language));
		host.Load("user", Caller(language));

		// A server has nothing to show it on.
		REQUIRE(Ask(host, "user", "add", {3}) == 1);
		Board board;
		host.ShowOn(&board);
		REQUIRE(Ask(host, "user", "add", {4}) == 1);
		REQUIRE(board.values.size() == 1);
		const auto *pTotal = board.values.at("mod:tally.total").try_cast<const Script::ScriptValues>();
		REQUIRE(pTotal != nullptr);
		CHECK(*pTotal == Script::ScriptValues{{{"", 7.0}}});
		CHECK(Ask(host, "user", "odd", {1}) == -1);
		CHECK(board.values.empty());
		REQUIRE(Ask(host, "user", "add", {4}) == 1);
		CHECK(board.values.size() == 1);
		host.Unload("tally");
		CHECK(board.values.empty());
		host.ShowOn(nullptr);
	}
}


TEST_CASE(
    "Script library: two versions of a function are offered at once, and a caller has the one it asks "
    "for")
{
	WithEach(
	    [](Mods &, Script::ScriptHost &host)
	    {
		    for (const std::int32_t number : {1, 2, 3})
			    REQUIRE(Ask(host, "user", "add", {number}) == 1);
		    CHECK(Ask(host, "user", "count") == 3);
		    CHECK(Ask(host, "user", "some", {2}) == 2);
		    CHECK(Ask(host, "user", "some", {9}) == 3);
	    });

	// One that is offered no more is refused by its own name.
	Mods mods;
	Script::ScriptHost host{mods.files};
	mods.Serve(host);
	Script::ScriptDefinition old = Library();
	old.offers.pop_back();
	host.Load("tally", old);
	CHECK_THROWS_WITH_AS(
	    host.Load("user", Caller()),
	    "Script 'user': it needs 'call:tally/all@2', which that mod does not offer",
	    Script::ScriptError);
}


TEST_CASE(
    "Script library: turned off and on while its callers run, they go without and are told it is back")
{
	for (const char *library : kLanguages)
		for (const char *caller : kLanguages)
		{
			CAPTURE(library);
			CAPTURE(caller);
			Mods mods;
			Script::ScriptHost host{mods.files};
			mods.Serve(host);
			const auto asks = [&](const char *module)
			{
				Script::ScriptDefinition definition = Caller(caller, module);
				definition.events = {{"Mod.Ready", "on_ready"}, {"tally/changed", "on_changed"}};
				return definition;
			};
			const auto missing = [&](const char *script) { return StatusOf(host, script).missing; };
			using Names = std::vector<std::string>;

			// Told once both have begun, in whatever order they loaded; and not before there is one.
			host.Load("another", asks("another"));
			host.Advance(0.0);
			CHECK(Ask(host, "another", "ready") == 0);
			CHECK(missing("another") == Names{"tally"});
			host.Load("tally", Library(library));
			host.Load("user", asks("caller"));
			host.Advance(1.0);
			host.Advance(2.0);
			CHECK(Ask(host, "another", "ready") == 100);
			CHECK(Ask(host, "user", "ready") == 100);
			CHECK(missing("user").empty());
			REQUIRE(Ask(host, "user", "add", {5}) == 1);

			host.Unload("tally");
			CHECK(Ask(host, "user", "add", {6}) == 0);
			CHECK(Ask(host, "another", "count") == -1);
			CHECK(missing("user") == Names{"tally"});
			host.Advance(3.0);
			CHECK(StatusOf(host, "user").traps == 0);

			// A new instance: what it kept in its memory is gone, and both are told of it.
			host.Load("tally", Library(library));
			host.Advance(4.0);
			CHECK(Ask(host, "user", "ready") == 200);
			CHECK(Ask(host, "another", "ready") == 200);
			CHECK(missing("another").empty());
			CHECK(Ask(host, "another", "add", {7}) == 1);
			CHECK(Ask(host, "user", "sum") == 7);

			// One that trapped is not told of again, or two that lean on it would have it trap for
			// ever.
			CHECK(Ask(host, "user", "odd", {1}) == -1);
			host.Advance(5.0);
			CHECK(Ask(host, "user", "ready") == 200);

			// A loaded save makes all of them anew.
			host.SetStore({});
			host.Advance(6.0);
			CHECK(Ask(host, "user", "ready") == 100);
		}
}
