// Mods that serve other mods (J233): what one offers, and others call on.
#include "../src/Bindings.h"
#include "TestTypes.h"

#include <jettison/core/File.h>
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
	    {"round", "come_round", "", "Script.Values"}};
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
	REQUIRE(offers.size() == 6);
	CHECK(offers[3].mod == "tally");
	CHECK(offers[3].script == "tally");
	CHECK(offers[3].name == "hold");
	CHECK(offers[3].takes == "Test.Ping");
	CHECK(offers[3].answers == "Test.Hold");
}


TEST_CASE("Script library: definitions load in any order, and what one left out took with it is told")
{
	Mods mods;
	const auto put = [&](const char *mod, const char *script, const std::string &text)
	{
		mods.scratch.Put(
		    std::format("{}/defs/scripts/{}.yaml", mod, script), "version: 1\nmodule: " + text);
	};
	const std::string calls = "capabilities: ['call:tally/add', 'call:tally/all', 'call:tally/bid', "
	                          "'call:tally/hold', 'call:tally/odd', 'call:tally/round']\n";
	put("another", "a-first", "another.wasm\n" + calls);
	put("user", "user",
	    "caller.wasm\n" + calls + "offers: [{name: back, function: back, answers: Script.Values}]\n");
	const std::string library =
	    "library.wasm\ncapabilities: ['send:Test.Pong', 'read:Test.Hold', 'call:user/back']\noffers:\n"
	    "  - {name: add, function: add, takes: Script.Values}\n"
	    "  - {name: bid, function: bid, takes: Test.Ping}\n"
	    "  - {name: hold, function: hold, takes: Test.Ping, answers: Test.Hold}\n"
	    "  - {name: odd, function: odd, takes: Script.Values, answers: Script.Values}\n"
	    "  - {name: round, function: come_round, answers: Script.Values}\n";
	put("tally", "tally", library + "  - {name: all, function: all, answers: Script.Values}\n");
	Script::ScriptHost host{mods.files};
	mods.Serve(host);
	Sim::DefinitionRegistry definitions{mods.files};
	Script::LoadDefinitions(definitions);
	REQUIRE(host.LoadAll(definitions) == 3);
	CHECK(host.Refused().empty());
	CHECK(Ask(host, "a-first", "add", {1}) == 1);

	// An update of the library without one of them: both that call it are left out, and it stays.
	put("tally", "tally", library);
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
