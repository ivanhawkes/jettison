#include "TestTypes.h"

#include <jettison/core/Bytes.h>
#include <jettison/core/File.h>
#include <jettison/core/Log.h>
#include <jettison/host/Session.h>
#include <jettison/host/WorldContent.h>
#include <jettison/script/Screens.h>
#include <jettison/script/ScriptHost.h>
#include <jettison/serialise/Binary.h>
#include <jettison/serialise/Migration.h>
#include <jettison/sim/DefinitionRegistry.h>
#include <jettison/sim/Events.h>
#include <jettison/sim/SimWorld.h>
#include <jettison/test/LogCapture.h>
#include <jettison/vfs/FileSystem.h>
#include <jettison/vfs/Mount.h>

#include <doctest/doctest.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <thread>
#include <vector>

using namespace Jettison;
using ScriptTest::Inner;
using ScriptTest::Mood;
using ScriptTest::Ping;
using ScriptTest::Pong;

namespace
{
// The suite's modules, built from tests/scripts, at the root of a mount.
Vfs::FileSystem Modules()
{
	Vfs::FileSystem files;
	files.AddMount({"modules", JETTISON_SCRIPT_TEST_MODULES, false});
	return files;
}

// The script category's messages while it lives.
struct Said : Test::LogCapture
{
	Said() : Test::LogCapture{"script"}
	{
	}
};


Script::ScriptDefinition Limits()
{
	Script::ScriptDefinition definition;
	definition.module = "limits.wasm";
	return definition;
}

// The host API's module, in C and in Rust: each test of it runs against both.
constexpr std::array<const char *, 2> kEventModules{"events.wasm", "events_rs.wasm"};

// Who the game has scripts command as.
constexpr Sim::Controller kScripts{Sim::ControllerKind::Ai, 9};


Script::ScriptDefinition Events(const char *module = kEventModules[0])
{
	Script::ScriptDefinition definition;
	definition.module = module;
	definition.capabilities = {"log", "send:Test.Pong"};
	definition.events = {{"Test.Ping", "on_ping"}};
	definition.inputs = {
	    {"doubled", "doubled"},
	    {"answers", "answers"},
	    {"unknown", "unknown"},
	    {"sends", "sends"},
	    {"not-a-number", "not_a_number"}};
	return definition;
}

// A world that applies the suite's command, keeping what it is sent.
struct World
{
	Sim::SimWorld world{1.0 / 60.0, 1};
	std::vector<Pong> applied;


	World()
	{
		ScriptTest::RegisterTypes();
		world.RegisterCommand<Pong>([this](Sim::SimWorld &, const Pong &pong)
		                            { applied.push_back(pong); });
		world.ShowInSnapshots<ScriptTest::Hold>();
	}
};


std::vector<Pong> Queued(Sim::SimWorld &world)
{
	std::vector<Pong> pongs;
	for (const entt::meta_any &command : world.Commands().Pending())
		if (const auto *pPong = command.try_cast<Pong>())
			pongs.push_back(*pPong);
	return pongs;
}


std::uint64_t Traps(const Script::ScriptHost &host, std::string_view name)
{
	for (const Script::ScriptStatus &status : host.Scripts())
		if (status.name == name)
			return status.traps;
	return 0;
}
} // namespace


TEST_CASE("Script: a module loads and its export is called")
{
	const Vfs::FileSystem files = Modules();
	Script::ScriptHost host{files};
	CHECK(host.LoadedModules() == 0);
	host.Load("limits", Limits());
	CHECK(host.LoadedModules() == 1);
	const std::array arguments{2, 40};
	CHECK(host.Call("limits", "add", arguments) == std::vector<std::int32_t>{42});
	CHECK_THROWS_AS(host.Call("limits", "missing", {}), std::invalid_argument);
	CHECK_THROWS_AS(host.Call("nothing", "add", arguments), std::invalid_argument);
	host.Unload("limits");
	CHECK(host.LoadedModules() == 0);
}


TEST_CASE("Script: a call out of fuel traps, and the script is called again after")
{
	const Vfs::FileSystem files = Modules();
	Script::ScriptHost host{files};
	host.Load("limits", Limits());
	const Said said;
	CHECK_FALSE(host.Call("limits", "spin", {}).has_value());
	CHECK(said.Contains("Script 'limits': spin trapped: Exception: instruction limit exceeded"));
	CHECK(Traps(host, "limits") == 1);
	const std::array arguments{1, 2};
	CHECK(host.Call("limits", "add", arguments) == std::vector<std::int32_t>{3});
}


TEST_CASE("Script: the fuel a call needs is the same on every run")
{
	const Vfs::FileSystem files = Modules();

	// The least fuel burn(1000) runs on, found by halving.
	const auto least = [&]
	{
		std::uint32_t low = 1;
		std::uint32_t high = 1'000'000;
		while (low < high)
		{
			const std::uint32_t middle = low + (high - low) / 2;
			Script::ScriptHost host{files};
			Script::ScriptDefinition definition = Limits();
			definition.fuel = middle;
			host.Load("limits", definition);
			const std::array turns{1000};
			if (host.Call("limits", "burn", turns))
				high = middle;
			else
				low = middle + 1;
		}
		return low;
	};
	const std::uint32_t first = least();
	CHECK(first > 1000);
	CHECK(first < 1'000'000);
	CHECK(least() == first);

	// What a call used is said, for the console: the least it runs on, and all of it out of fuel.
	Script::ScriptHost host{files};
	host.Load("limits", Limits());
	const std::array turns{1000};
	REQUIRE(host.Call("limits", "burn", turns));
	const auto status = [&] { return host.Scripts().front(); };
	CHECK(status().lastFuel == first);
	CHECK(status().mostFuel == first);
	const std::array fewer{10};
	REQUIRE(host.Call("limits", "burn", fewer));
	CHECK(status().lastFuel < first);
	CHECK(status().mostFuel == first);
	CHECK_FALSE(host.Call("limits", "spin", {}).has_value());
	CHECK(status().lastFuel == Limits().fuel);
	CHECK(status().mostFuel == Limits().fuel);
}


TEST_CASE("Script: a call past the time limit is stopped, and its script is not called again")
{
	const Vfs::FileSystem files = Modules();
	Script::HostLimits limits;
	limits.fuel = 2'000'000'000;
	limits.time = std::chrono::milliseconds{50};
	Script::ScriptHost host{files, limits};
	Script::ScriptDefinition definition = Limits();
	definition.fuel = limits.fuel;
	host.Load("limits", definition);
	const Said said;
	const auto start = std::chrono::steady_clock::now();
	CHECK_FALSE(host.Call("limits", "spin", {}).has_value());
	CHECK(std::chrono::steady_clock::now() - start < std::chrono::seconds{2});
	CHECK(said.Contains("spin ran past the time limit of 50 ms"));
	CHECK(host.Scripts().front().stopped);
	const std::array arguments{1, 2};
	CHECK_FALSE(host.Call("limits", "add", arguments).has_value());
}


TEST_CASE("Script: a call whose deadline passes inside a nested call is stopped before it resumes")
{
	World world;
	const Vfs::FileSystem files = Modules();
	Script::HostLimits limits;
	limits.time = std::chrono::milliseconds{30};
	Script::ScriptHost host{files, limits};
	host.SendCommandsTo(world.world, kScripts);
	Script::ScriptDefinition outer = Events(kEventModules[0]);
	outer.inputs = {{"outer", "doubled"}};
	Script::ScriptDefinition inner = Events(kEventModules[1]);
	inner.events.clear();
	inner.inputs = {{"inner", "doubled"}};
	host.Load("outer", outer);
	host.Load("inner", inner);

	// The outer's base asks the inner's, whose base takes 80 ms: past both calls' 30 ms.
	const Script::Inputs slow = [](std::string_view)
	{
		std::this_thread::sleep_for(std::chrono::milliseconds{80});
		return 1.0;
	};
	const Script::Inputs game = [&host, &slow](std::string_view)
	{
		(void)host.Input("inner", slow);
		return 7.0;
	};
	CHECK(host.Input("outer", game) == 0.0);
	for (const Script::ScriptStatus &status : host.Scripts())
	{
		CAPTURE(status.name);
		CHECK(status.stopped);
	}
}


TEST_CASE("Script: a nested call cut short by its caller's deadline is neither stopped nor a trap")
{
	World world;
	const Vfs::FileSystem files = Modules();
	Script::HostLimits limits;
	limits.time = std::chrono::milliseconds{200};
	Script::ScriptHost host{files, limits};
	host.SendCommandsTo(world.world, kScripts);
	Script::ScriptDefinition outer = Events(kEventModules[0]);
	outer.inputs = {{"outer", "doubled"}};
	Script::ScriptDefinition inner = Events(kEventModules[1]);
	inner.events.clear();
	inner.inputs = {{"inner", "doubled"}};
	host.Load("outer", outer);
	host.Load("inner", inner);

	// The outer's deadline passes while the inner runs, inside the inner's own 200 ms.
	const Script::Inputs slow = [](std::string_view)
	{
		std::this_thread::sleep_for(std::chrono::milliseconds{120});
		return 1.0;
	};
	double innerAnswer = -1.0;
	const Script::Inputs game = [&](std::string_view)
	{
		std::this_thread::sleep_for(std::chrono::milliseconds{120});
		innerAnswer = host.Input("inner", slow);
		return 7.0;
	};
	CHECK(host.Input("outer", game) == 0.0);
	CHECK(innerAnswer == 0.0);
	const auto status = [&](std::string_view name)
	{
		const std::vector<Script::ScriptStatus> scripts = host.Scripts();
		return *std::ranges::find(scripts, name, &Script::ScriptStatus::name);
	};
	CHECK(status("outer").stopped);
	CHECK_FALSE(status("inner").stopped);
	CHECK(status("inner").traps == 0);

	// What stopped the outer call is not left to end the inner's next.
	const Script::Inputs quick = [](std::string_view) { return 3.0; };
	CHECK(host.Input("inner", quick) == 6.0);
}


TEST_CASE("Script: memory grows only as far as the definition allows, and traps are survived")
{
	const Vfs::FileSystem files = Modules();
	Script::ScriptHost host{files};
	host.Load("limits", Limits());
	const std::array tooMany{1000};
	CHECK(host.Call("limits", "grow", tooMany) == std::vector<std::int32_t>{-1});
	const std::array one{1};
	const std::optional<std::vector<std::int32_t>> before = host.Call("limits", "grow", one);
	REQUIRE(before.has_value());
	CHECK(before->front() > 0);
	CHECK(before->front() < 16);

	const Said said;
	CHECK_FALSE(host.Call("limits", "wild", {}).has_value());
	CHECK(said.Contains("out of bounds memory access"));
	CHECK_FALSE(host.Call("limits", "boom", {}).has_value());
	CHECK(said.Contains("unreachable"));
	const std::array deep{1'000'000};
	CHECK_FALSE(host.Call("limits", "deep", deep).has_value());
	CHECK(Traps(host, "limits") == 3);
}


TEST_CASE("Script: the host's heap is within the pages a definition allows, to the page")
{
	const Vfs::FileSystem files = Modules();
	Script::ScriptHost host{files};
	const std::array none{0};
	const std::array one{1};
	for (const std::uint32_t pages : {2u, 3u})
	{
		CAPTURE(pages);
		Script::ScriptDefinition definition = Limits();
		definition.memoryPages = pages;
		host.Load("limits", definition);

		// Grown as far as it will go, the memory, the heap in it, is the pages allowed and no more: at
		// two, one page of a module that then cannot grow, which WAMR enlarges by the heap instead.
		for (int grown = 0; grown < 8 && host.Call("limits", "grow", one)->front() != -1; ++grown) {}
		const std::int32_t reached = host.Call("limits", "grow", none)->front();
		CHECK(reached <= static_cast<std::int32_t>(pages));
		if (pages == 3)
			CHECK(reached == 3);
	}

	Script::ScriptDefinition definition = Limits();
	definition.memoryPages = 1;
	CHECK_THROWS_WITH_AS(
	    host.Load("limits", definition), doctest::Contains("no room for the host's heap"),
	    Script::ScriptError);
}


TEST_CASE("Script: the handlers' instance keeps what it counts until a trap makes it again")
{
	const Vfs::FileSystem files = Modules();
	Script::ScriptHost host{files};
	host.Load("limits", Limits());
	CHECK(host.Call("limits", "count", {}) == std::vector<std::int32_t>{1});
	CHECK(host.Call("limits", "count", {}) == std::vector<std::int32_t>{2});
	CHECK_FALSE(host.Call("limits", "boom", {}).has_value());
	CHECK(host.Call("limits", "count", {}) == std::vector<std::int32_t>{1});
}


TEST_CASE("Script: a module is refused for what it imports and is not granted")
{
	for (const char *module : kEventModules)
	{
		CAPTURE(module);
		World world;
		const Vfs::FileSystem files = Modules();
		Script::ScriptHost host{files};
		host.SendCommandsTo(world.world, kScripts);

		SUBCASE("a command it sends")
		{
			Script::ScriptDefinition definition = Events(module);
			definition.capabilities = {"log"};
			CHECK_THROWS_WITH_AS(
			    host.Load("events", definition),
			    "Script 'events': it imports 'send:Test.Pong', which it is not granted",
			    Script::ScriptError);
		}
		SUBCASE("the log")
		{
			Script::ScriptDefinition definition = Events(module);
			definition.capabilities = {"send:Test.Pong"};
			CHECK_THROWS_WITH_AS(
			    host.Load("events", definition),
			    "Script 'events': it imports 'log', which it is not granted", Script::ScriptError);
		}
		SUBCASE("the inputs, for a script that answers none")
		{
			Script::ScriptDefinition definition = Events(module);
			definition.inputs.clear();
			CHECK_THROWS_WITH_AS(
			    host.Load("events", definition),
			    "Script 'events': it imports 'input', which it is not granted", Script::ScriptError);
		}
		SUBCASE("a function of another module")
		{
			Script::ScriptDefinition definition;
			definition.module = "rogue.wasm";
			CHECK_THROWS_WITH_AS(
			    host.Load("rogue", definition),
			    "Script 'rogue': it imports 'abort' from 'env', which the host does not offer",
			    Script::ScriptError);
		}
		CHECK(host.LoadedModules() == 0);
	}
}


TEST_CASE(
    "Script: a module built against another layout of a type it uses is refused, and one built before "
    "modules carried their layouts loads with a warning")
{
	const std::filesystem::path scratch =
	    std::filesystem::path{JETTISON_SCRIPT_TEST_OUTPUT} / "layout-scripts";
	for (const char *module : kEventModules)
	{
		CAPTURE(module);
		std::filesystem::remove_all(scratch);
		std::filesystem::create_directories(scratch);
		const std::string bytes =
		    Core::ReadTextFile(std::filesystem::path{JETTISON_SCRIPT_TEST_MODULES} / module);
		const auto put = [&](const char *name, const std::string &text)
		{ std::ofstream{scratch / name, std::ios::binary} << text; };

		// Built against another layout of the event it handles: a digit of Test.Ping's identifier
		// changed, as a field reordered would change it, with the Wasm signatures the same.
		std::string other = bytes;
		const std::size_t entry = other.find("Test.Ping ", other.find("jettison_layouts"));
		REQUIRE(entry != std::string::npos);
		char &digit = other[entry + std::string_view{"Test.Ping "}.size()];
		digit = digit == '0' ? '1' : '0';
		put("other.wasm", other);

		// Built before modules carried their layouts: the table's section under another name.
		std::string before = bytes;
		const std::size_t table = before.find("jettison_layouts");
		REQUIRE(table != std::string::npos);
		before[table + std::string_view{"jettison_layouts"}.size() - 1] = 'z';
		put("before.wasm", before);

		World world;
		Vfs::FileSystem files = Modules();
		files.AddMount({"scratch", scratch, false});
		Script::ScriptHost host{files};
		host.SendCommandsTo(world.world, kScripts);
		CHECK_THROWS_WITH_AS(
		    host.Load("events", Events("other.wasm")),
		    doctest::Contains("was built against another layout of 'Test.Ping'"), Script::ScriptError);
		CHECK(host.LoadedModules() == 0);
		const Said said;
		host.Load("events", Events("before.wasm"));
		CHECK(host.LoadedModules() == 1);
		CHECK(said.Contains("carries no layouts"));
	}
}


TEST_CASE("Script: a module whose files were built against different layouts of a type is refused")
{
	const std::filesystem::path scratch =
	    std::filesystem::path{JETTISON_SCRIPT_TEST_OUTPUT} / "mixed-layout-scripts";
	std::filesystem::remove_all(scratch);
	std::filesystem::create_directories(scratch);
	const std::string bytes =
	    Core::ReadTextFile(std::filesystem::path{JETTISON_SCRIPT_TEST_MODULES} / kEventModules[0]);
	const std::string_view name = "jettison_layouts";
	const std::size_t entry = bytes.find("Test.Ping ", bytes.find(name));
	REQUIRE(entry != std::string::npos);
	const std::string same = bytes.substr(entry, bytes.find('\n', entry) + 1 - entry);
	std::string different = same;
	char &digit = different[std::string_view{"Test.Ping "}.size()];
	digit = digit == '0' ? '1' : '0';

	// Another file's table, as a section of its own: its id, its size, its name and its line.
	const auto section = [&](const std::string &line)
	{
		return std::string{
		           '\0', static_cast<char>(1 + name.size() + line.size()),
		           static_cast<char>(name.size())} +
		       std::string{name} + line;
	};
	constexpr std::size_t kModuleHeader = 8;
	const auto loads = [&](const std::string &module)
	{
		std::ofstream{scratch / "mixed.wasm", std::ios::binary} << module;
		World world;
		Vfs::FileSystem files;
		files.AddMount({"scratch", scratch, false});
		Script::ScriptHost host{files};
		host.SendCommandsTo(world.world, kScripts);
		host.Load("events", Events("mixed.wasm"));
	};
	CHECK_NOTHROW(loads(bytes + section(same)));
	CHECK_THROWS_WITH_AS(
	    loads(bytes + section(different)),
	    doctest::Contains("was built against another layout of 'Test.Ping'"), Script::ScriptError);
	CHECK_THROWS_WITH_AS(
	    loads(std::string{bytes}.insert(kModuleHeader, section(different))),
	    doctest::Contains("was built against another layout of 'Test.Ping'"), Script::ScriptError);
}


TEST_CASE("Script: a definition is refused for what does not fit it")
{
	World world;
	const std::filesystem::path scratch =
	    std::filesystem::path{JETTISON_SCRIPT_TEST_OUTPUT} / "garbage-scripts";
	std::filesystem::create_directories(scratch);
	std::ofstream{scratch / "garbage.wasm"} << "not a module";

	// Modules that would run as they are instantiated: one function, () -> (), its body empty, made
	// the start function, or exported as one WAMR calls then.
	const auto module = [&](std::string_view name, std::string_view between)
	{
		using namespace std::string_view_literals;
		std::ofstream out{scratch / name, std::ios::binary};
		out << "\0asm\x01\0\0\0"sv << "\x01\x04\x01\x60\0\0"sv << "\x03\x02\x01\0"sv << between
		    << "\x0a\x04\x01\x02\0\x0b"sv;
	};
	module("starts.wasm", std::string_view{"\x08\x01\0", 3});
	module("initialised.wasm", std::string_view{"\x07\x16\x01\x12__post_instantiate\0\0", 24});

	// Modules whose header or sections are not the format's, refused before WAMR reads them, and one
	// whose sections are whole but hold no types, which WAMR refuses.
	const auto bytes = [&](std::string_view name, std::string_view contents)
	{ std::ofstream{scratch / name, std::ios::binary} << contents; };
	using namespace std::string_view_literals;
	bytes("version-2.wasm", "\0asm\x02\0\0\0"sv);
	bytes("past.wasm", "\0asm\x01\0\0\0\x01\x10\x01"sv);
	bytes("unknown.wasm", "\0asm\x01\0\0\0\x0d\0"sv);
	bytes("long-size.wasm", "\0asm\x01\0\0\0\x01\x80\x80\x80\x80\x80\0"sv);
	bytes(
	    "many-types.wasm",
	    "\0asm\x01\0\0\0\x01\x13\xfc\x9f\xff\x76\x9f\xfe\x81\x07\x7f\0\x01\x01\x7f\x01\x7f\0\x01\x01\x7f"sv);
	bytes("no-types.wasm", "\0asm\x01\0\0\0\x01\x02\x01\x7f"sv);
	bytes("large.wasm", std::string(std::size_t{4} * 1024 * 1024 + 1, '\0'));
	Vfs::FileSystem files = Modules();
	files.AddMount({"scratch", scratch, false});
	Script::ScriptHost host{files};
	const auto refused = [&](const Script::ScriptDefinition &definition)
	{
		try
		{
			host.Load("events", definition);
		}
		catch (const Script::ScriptError &error)
		{
			return std::string{error.what()};
		}
		return std::string{};
	};

	Script::ScriptDefinition definition = Events();
	CHECK(
	    refused(definition) ==
	    "Script 'events': it needs 'send:Test.Pong', a command nothing in this game applies");
	host.SendCommandsTo(world.world, kScripts);
	CHECK(refused(definition).empty());

	definition = Events();
	definition.capabilities.emplace_back("fly");
	CHECK(
	    refused(definition) ==
	    "Script 'events': 'fly' is not a capability: log, store, settings, time, actions, ui, midi, "
	    "files, "
	    "send:<command>, read:<component>, find:<component> or call:<mod>/<function>");
	definition = Events();
	definition.capabilities.emplace_back("send:Test.Ping");
	CHECK(
	    refused(definition) ==
	    "Script 'events': it needs 'send:Test.Ping', a command nothing in this game applies");
	definition = Events();
	definition.capabilities.emplace_back("read:Test.Pong");
	CHECK(
	    refused(definition) ==
	    "Script 'events': it needs 'read:Test.Pong', a component this game's world does not show");
	definition = Events();
	definition.capabilities.emplace_back("read:Test.Inner");
	CHECK(
	    refused(definition) ==
	    "Script 'events': it needs 'read:Test.Inner', a type this game does not give scripts");
	definition = Events();
	definition.events.push_back({"Test.Inner", "on_ping"});
	CHECK(
	    refused(definition) ==
	    "Script 'events': it needs the event 'Test.Inner', which this game does not give scripts");
	definition = Events();
	definition.events.push_back({"Test.Ping", "pings"});
	CHECK(
	    refused(definition) ==
	    "Script 'events': its handler 'pings' is not exported as void pings(const Test_Ping *)");
	definition = Events();
	definition.inputs.push_back({"handled", "on_ping"});
	CHECK(
	    refused(definition) ==
	    "Script 'events': its input 'on_ping' is not exported as double on_ping(void)");
	definition = Events();
	definition.inputs.push_back({"doubled", "answers"});
	CHECK(refused(definition) == "Script 'events': it answers input 'doubled' twice");
	definition = Events();
	definition.fuel = 20'000'000;
	CHECK(
	    refused(definition) ==
	    "Script 'events': its fuel of 20000000 is not between 1 and the host's 10000000");
	definition = Events();
	definition.memoryPages = 0;
	CHECK(
	    refused(definition) ==
	    "Script 'events': its 0 pages of memory are not between 1 and the host's 256");
	definition = Events();
	definition.module = "missing.wasm";
	CHECK(refused(definition) == "Script 'events': there is no module at 'missing.wasm'");
	definition = Events();
	definition.module = "garbage.wasm";
	CHECK(
	    refused(definition) ==
	    "Script 'events': its module 'garbage.wasm' is not a WebAssembly module of version 1");
	definition.module = "version-2.wasm";
	CHECK(
	    refused(definition) ==
	    "Script 'events': its module 'version-2.wasm' is not a WebAssembly module of version 1");
	definition.module = "past.wasm";
	CHECK(
	    refused(definition) ==
	    "Script 'events': its module 'past.wasm' has a section of 16 bytes, past its end");
	definition.module = "unknown.wasm";
	CHECK(
	    refused(definition) == "Script 'events': its module 'unknown.wasm' has a section of id 13, "
	                           "which the format has none of");
	definition.module = "long-size.wasm";
	CHECK(
	    refused(definition) ==
	    "Script 'events': its module 'long-size.wasm' has a section whose size or count is not a "
	    "32-bit number");

	// The script fuzz target's module of 29 bytes whose type section claims 249,548,796 types, for
	// which WAMR allocated 2 GiB.
	definition.module = "many-types.wasm";
	CHECK(
	    refused(definition) ==
	    "Script 'events': its module 'many-types.wasm' has a section of 249548796 entries in 15 bytes");
	definition.module = "large.wasm";
	CHECK(
	    refused(definition) == "Script 'events': its module 'large.wasm' is 4194305 bytes, more than "
	                           "the 4194304 a module may be");
	definition.module = "no-types.wasm";
	CHECK(refused(definition)
	          .starts_with("Script 'events': 'no-types.wasm' is not a module it can run: "));
	definition.module = "starts.wasm";
	CHECK(refused(definition) == "Script 'events': its module 'starts.wasm' has a start function");
	definition.module = "initialised.wasm";
	CHECK(
	    refused(definition) == "Script 'events': its module 'initialised.wasm' exports "
	                           "'__post_instantiate', which would run as it is instantiated");

	// A second script may not answer an input the first does.
	host.Load("events", Events());
	Script::ScriptDefinition other;
	other.module = "events.wasm";
	other.capabilities = {"log", "send:Test.Pong"};
	other.inputs = {{"doubled", "doubled"}};
	CHECK_THROWS_WITH_AS(
	    host.Load("other", other),
	    "Script 'other': input 'doubled' is answered by script 'events' already", Script::ScriptError);
}


TEST_CASE(
    "Script: a module cut short or with any byte changed is refused or loads, and reads nothing past "
    "it")
{
	const std::string whole =
	    Core::ReadTextFile(std::filesystem::path{JETTISON_SCRIPT_TEST_MODULES} / "limits.wasm");
	REQUIRE(whole.size() > 8);
	const std::filesystem::path scratch =
	    std::filesystem::path{JETTISON_SCRIPT_TEST_OUTPUT} / "malformed-scripts";
	std::filesystem::create_directories(scratch);
	Vfs::FileSystem files;
	files.AddMount({"scratch", scratch, false});
	Script::ScriptDefinition definition;
	definition.module = "malformed.wasm";

	// Each copy by a host of its own, as a mod's module is loaded once a session.
	std::size_t loaded = 0;
	std::size_t refused = 0;
	const auto load = [&](const std::string &bytes)
	{
		std::ofstream{scratch / definition.module, std::ios::binary | std::ios::trunc} << bytes;
		Script::ScriptHost host{files};
		try
		{
			host.Load("malformed", definition);
			++loaded;
		}
		catch (const Script::ScriptError &error)
		{
			CHECK(std::string_view{error.what()}.starts_with("Script 'malformed': "));
			++refused;
		}
	};
	for (std::size_t length = 0; length < whole.size(); ++length)
		load(whole.substr(0, length));
	for (std::size_t at = 0; at < whole.size(); ++at)
	{
		std::string changed = whole;
		changed[at] = static_cast<char>(changed[at] ^ 0xff);
		load(changed);
	}
	load(whole);
	CHECK(loaded >= 1);
	CHECK(refused >= 1);
}


TEST_CASE("Script: an event is copied in for its handler, which sends a command into the world's queue")
{
	for (const char *module : kEventModules)
	{
		CAPTURE(module);
		World world;
		const Vfs::FileSystem files = Modules();
		Script::ScriptHost host{files};
		host.SendCommandsTo(world.world, kScripts);
		host.Load("events", Events(module));

		const Said said;
		Ping ping;
		ping.ship = entt::entity{12};
		ping.count = 100;
		ping.text = "a ping";
		ping.numbers = {1, 2, 3};
		ping.inner = {Mood::Cross, 9};
		ping.where = {1.0, 2.0, 4.0};
		ping.flag = true;
		host.Dispatch(Sim::SimEvent{5, entt::meta_any{ping}});
		CHECK(said.Contains("events: a ping"));
		ping.flag = false;
		ping.text.clear();
		host.Dispatch(Sim::SimEvent{6, entt::meta_any{ping}});

		// An event no script handles goes nowhere.
		host.Dispatch(Sim::SimEvent{6, entt::meta_any{Inner{}}});

		const std::vector<Pong> sent = Queued(world.world);
		REQUIRE(sent.size() == 2);
		CHECK(sent[0].ship == entt::entity{12});
		CHECK(sent[0].total == 106 + 7);
		CHECK(sent[0].text == "a ping");
		CHECK(sent[0].items == std::vector<Inner>{{Mood::Cross, 9}, {Mood::Cross, 1}});

		// The script names players as the sender and in its orders; the host's replaces each.
		CHECK(sent[0].sender == kScripts);
		CHECK(sent[0].order == ScriptTest::Order{kScripts, 1});
		CHECK(sent[0].orders == std::vector<ScriptTest::Order>{{kScripts, 2}});

		// The script names one of its own reasons, which the host keys under the script's name.
		CHECK(
		    sent[0].why ==
		    Sim::Reason{"reason.script.events.too_far", {Sim::ReasonArgument::Integer(100)}});
		CHECK(sent[1].total == 106);
		CHECK(sent[1].text.empty());

		// The second ping is the handler's second: what it counted was kept.
		CHECK(sent[1].items[1].weight == 2);
		CHECK(host.Call("events", "pings", {}) == std::vector<std::int32_t>{2});

		// Applied as the step starts, as a player's are.
		world.world.Step();
		CHECK(world.applied.size() == 2);
	}
}


TEST_CASE("Script: an event with an array of most of the heap reaches its handler")
{
	for (const char *module : kEventModules)
	{
		CAPTURE(module);
		World world;
		const Vfs::FileSystem files = Modules();
		Script::ScriptHost host{files};
		host.SendCommandsTo(world.world, kScripts);
		host.Load("events", Events(module));
		Ping ping;
		ping.numbers.assign(9000, 1);
		host.Dispatch(Sim::SimEvent{1, entt::meta_any{ping}});
		const std::vector<Pong> sent = Queued(world.world);
		REQUIRE(sent.size() == 1);
		CHECK(sent[0].total == 9000);
	}
}


// The suite's module for reading the world, in C and in Rust.
constexpr std::array<const char *, 2> kReadModules{"reads.wasm", "reads_rs.wasm"};


TEST_CASE("Script: a handler reads an entity's component as the newest snapshot has it, as granted")
{
	for (const char *module : kReadModules)
	{
		CAPTURE(module);
		World world;
		entt::registry &registry = world.world.Registry();
		const entt::entity ship = registry.create();
		registry.emplace<ScriptTest::Hold>(ship, 40, "Ostra");
		Sim::Snapshot snapshot = Sim::Capture(world.world);

		const Vfs::FileSystem files = Modules();
		Script::ScriptHost host{files};
		host.SendCommandsTo(world.world, kScripts);
		host.ReadFrom(snapshot);
		Script::ScriptDefinition definition;
		definition.module = module;
		definition.capabilities = {"send:Test.Pong", "read:Test.Hold"};
		definition.events = {{"Test.Ping", "on_look"}};
		definition.inputs = {{"reads", "reads"}};
		host.Load("reads", definition);

		Ping ping;
		ping.ship = ship;
		host.Dispatch(Sim::SimEvent{1, entt::meta_any{ping}});

		// The snapshot, never the world: what the world changes after it is read at the next.
		registry.get<ScriptTest::Hold>(ship).cargo = 41;
		host.Dispatch(Sim::SimEvent{2, entt::meta_any{ping}});
		snapshot = Sim::Capture(world.world);
		host.Dispatch(Sim::SimEvent{3, entt::meta_any{ping}});

		// A ship with no hold reads as none.
		ping.ship = registry.create();
		host.Dispatch(Sim::SimEvent{4, entt::meta_any{ping}});

		const std::vector<Pong> sent = Queued(world.world);
		REQUIRE(sent.size() == 4);
		CHECK(sent[0].total == 40);
		CHECK(sent[0].text == "Ostra");
		CHECK(sent[1].total == 40);
		CHECK(sent[2].total == 41);
		CHECK(sent[3].total == -1);
		CHECK(Traps(host, "reads") == 0);

		// An input's answer is the option's inputs' alone, so it may not read.
		const Said said;
		CHECK(host.Input("reads", [](std::string_view) { return 0.0; }) == 0.0);
		CHECK(said.Contains("reads trapped: read a 'Test.Hold' while answering an input"));
	}
}


TEST_CASE("Script: what the player keeps from a mod is not sent, seen or told, and its scripts go on")
{
	for (const char *module : kReadModules)
	{
		CAPTURE(module);
		World world;
		const entt::entity ship = world.world.Registry().create();
		world.world.Registry().emplace<ScriptTest::Hold>(ship, 40, "Ostra");
		const Sim::Snapshot snapshot = Sim::Capture(world.world);
		const Vfs::FileSystem files = Modules();
		Script::ScriptHost host{files};
		host.SendCommandsTo(world.world, kScripts);
		host.ReadFrom(snapshot);
		Script::ScriptDefinition definition;
		definition.module = module;
		definition.capabilities = {"send:Test.Pong", "read:Test.Hold"};
		definition.events = {{"Test.Ping", "on_look"}};
		definition.inputs = {{"reads", "reads"}};
		host.Load("reads", definition);
		Ping ping;
		ping.ship = ship;
		const auto totals = [&]
		{
			host.Dispatch(Sim::SimEvent{1, entt::meta_any{ping}});
			std::vector<std::int64_t> sent;
			for (const Pong &pong : Queued(world.world))
				sent.push_back(pong.total);
			return sent;
		};
		const std::string mod = host.Scripts().at(0).mod;
		CHECK(mod == files.Mounts()[0].name);
		const std::vector<std::string> hold{"Test.Hold", "Test.NoSuchType"};
		const std::vector<std::string> pong{"Test.Pong"};
		const std::vector<std::string> event{"Test.Ping"};
		CHECK(totals() == std::vector<std::int64_t>{40});

		// The component is on nothing, another mod's limits are not this one's, and the command goes
		// nowhere.
		host.Withhold(mod, {}, hold);
		CHECK(totals() == std::vector<std::int64_t>{40, -1});
		host.Withhold(mod, {}, {});
		host.Withhold("mod:another", pong, event);
		CHECK(totals() == std::vector<std::int64_t>{40, -1, 40});
		host.Withhold(mod, pong, {});
		CHECK(totals().size() == 3);
		CHECK(host.Scripts().at(0).calls == 4);
		host.Withhold(mod, {}, event);
		CHECK(totals().size() == 3);
		CHECK(host.Scripts().at(0).calls == 4);
		host.Withhold(mod, {}, {});
		CHECK(totals().size() == 4);
		CHECK(Traps(host, "reads") == 0);
	}
}


TEST_CASE("Script: a script whose module changes is loaded again, and one that no longer loads is kept")
{
	World world;
	const std::filesystem::path scratch =
	    std::filesystem::path{JETTISON_SCRIPT_TEST_OUTPUT} / "reloaded-scripts";
	std::filesystem::remove_all(scratch);
	std::filesystem::create_directories(scratch);
	const std::filesystem::path modules{JETTISON_SCRIPT_TEST_MODULES};
	const std::filesystem::path live = scratch / "live.wasm";
	std::filesystem::copy_file(modules / kEventModules[0], live);
	Vfs::FileSystem files = Modules();
	files.AddMount({"scratch", scratch, false});
	Script::ScriptHost host{files};
	host.SendCommandsTo(world.world, kScripts);
	host.Load("events", Events("live.wasm"));
	const auto pings = [&] { return host.Call("events", "pings", {}); };

	host.Dispatch(Sim::SimEvent{1, entt::meta_any{Ping{}}});
	CHECK(pings() == std::vector<std::int32_t>{1});
	CHECK(host.ReloadChanged() == 0);
	CHECK(pings() == std::vector<std::int32_t>{1});

	// The module rebuilt, here as the same script in Rust: its handlers start again.
	Core::SetLogLevel("resource", Core::Severity::Debug);
	const Test::LogCapture reloads{"resource", Core::Severity::Debug};
	const Said said;
	std::filesystem::copy_file(
	    modules / kEventModules[1], live, std::filesystem::copy_options::overwrite_existing);
	CHECK(host.ReloadChanged() == 1);
	CHECK(reloads.Messages() == std::vector<std::string>{"'live.wasm' reloaded"});
	// And no second line, of it being loaded.
	CHECK(said.Records().empty());
	Core::ResetLogLevel("resource");
	CHECK(pings() == std::vector<std::int32_t>{0});

	// A module that no longer loads leaves the one before it running, and is not tried again until
	// it changes again.
	std::ofstream{live, std::ios::binary | std::ios::trunc} << "not a module";
	CHECK(host.ReloadChanged() == 0);
	CHECK(said.Contains("the script loaded before it is kept"));
	CHECK(pings() == std::vector<std::int32_t>{0});
	CHECK(host.Scripts().size() == 1);
	const Said again;
	CHECK(host.ReloadChanged() == 0);
	CHECK_FALSE(again.Contains("kept"));

	// A module that cannot be read at all is kept from as well, not thrown out of the reload.
	std::filesystem::copy_file(
	    modules / kEventModules[0], live, std::filesystem::copy_options::overwrite_existing);
	std::filesystem::permissions(live, std::filesystem::perms::none);
	CHECK(host.ReloadChanged() == 0);
	CHECK(again.Contains("the script loaded before it is kept"));
	CHECK(pings() == std::vector<std::int32_t>{0});
	std::filesystem::permissions(
	    live, std::filesystem::perms::owner_read | std::filesystem::perms::owner_write);

	// A module gone is told of once, not at every reload after.
	std::filesystem::remove(live);
	const Said gone;
	CHECK(host.ReloadChanged() == 0);
	CHECK(gone.Contains("the script loaded before it is kept"));
	CHECK(pings() == std::vector<std::int32_t>{0});
	const Said quiet;
	CHECK(host.ReloadChanged() == 0);
	CHECK_FALSE(quiet.Contains("kept"));
}


TEST_CASE("Script: a module finished as a reload of it fails is loaded at the next")
{
	const std::filesystem::path scratch =
	    std::filesystem::path{JETTISON_SCRIPT_TEST_OUTPUT} / "raced-scripts";
	std::filesystem::remove_all(scratch);
	std::filesystem::create_directories(scratch);
	const std::filesystem::path modules{JETTISON_SCRIPT_TEST_MODULES};
	const std::filesystem::path live = scratch / "live.wasm";
	std::filesystem::copy_file(modules / kEventModules[0], live);
	World world;
	Vfs::FileSystem files;
	files.AddMount({"scratch", scratch, false});
	Script::ScriptHost host{files};
	host.SendCommandsTo(world.world, kScripts);
	host.Load("events", Events("live.wasm"));

	// A module without its handler, nor its layouts, which the host warns of between reading it and
	// refusing it: the good one is written there.
	std::string bad = Core::ReadTextFile(live);
	for (const std::string_view name : {"jettison_layouts", "on_ping"})
		for (std::size_t at = bad.find(name); at != std::string::npos; at = bad.find(name, at))
			bad[at] = 'z';
	std::ofstream{live, std::ios::binary | std::ios::trunc} << bad;
	const Core::LogCallbackId id = Core::AddLogCallback(
	    [&](const Core::LogRecord &record)
	    {
		    if (record.message.find("carries no layouts") != std::string_view::npos)
			    std::filesystem::copy_file(
			        modules / kEventModules[1], live,
			        std::filesystem::copy_options::overwrite_existing);
	    });
	CHECK(host.ReloadChanged() == 0);
	Core::RemoveLogCallback(id);
	CHECK(host.ReloadChanged() == 1);
}


TEST_CASE("Script: a command whose memory does not read is refused, and nothing is sent")
{
	for (const char *module : kEventModules)
	{
		CAPTURE(module);
		World world;
		const Vfs::FileSystem files = Modules();
		Script::ScriptHost host{files};
		host.SendCommandsTo(world.world, kScripts);
		Script::ScriptDefinition definition = Events(module);
		definition.events = {{"Test.Ping", "bad_send"}};
		host.Load("events", definition);
		const Said said;
		host.Dispatch(Sim::SimEvent{1, entt::meta_any{Ping{}}});
		CHECK(said.Contains(
		    "bad_send trapped: Script: Test.Pong.text: 100 bytes at 2147483632 are past the end"));
		CHECK(Queued(world.world).empty());
		CHECK(Traps(host, "events") == 1);
	}
}


TEST_CASE("Script: a command giving a reason by a name not a reason's is refused, and nothing is sent")
{
	for (const char *module : kEventModules)
	{
		CAPTURE(module);
		World world;
		const Vfs::FileSystem files = Modules();
		Script::ScriptHost host{files};
		host.SendCommandsTo(world.world, kScripts);
		Script::ScriptDefinition definition = Events(module);
		definition.events = {{"Test.Ping", "bad_reason"}};
		host.Load("events", definition);
		const Said said;
		host.Dispatch(Sim::SimEvent{1, entt::meta_any{Ping{}}});

		// A key of the engine's own is not a name a script's reason may have.
		CHECK(said.Contains(
		    "bad_reason trapped: Script: a 'Test.Pong' gives the reason 'reason.dock.not_controller', "
		    "which is not a reason's name"));
		CHECK(Queued(world.world).empty());
	}
}


TEST_CASE("Script: a command naming its sender is refused where the host gives scripts no sender")
{
	for (const char *module : kEventModules)
	{
		CAPTURE(module);
		World world;
		const Vfs::FileSystem files = Modules();
		Script::ScriptHost host{files};
		host.SendCommandsTo(world.world);
		host.Load("events", Events(module));
		const Said said;
		host.Dispatch(Sim::SimEvent{1, entt::meta_any{Ping{}}});
		CHECK(said.Contains(
		    "on_ping trapped: Script: a 'Test.Pong' names its sender, and the host gives scripts "
		    "none"));
		CHECK(Queued(world.world).empty());
		CHECK(Traps(host, "events") == 1);
	}
}


TEST_CASE("Script: a handler commands as the controller the game names for its event, and no other")
{
	constexpr Sim::Controller kPlayer{Sim::ControllerKind::Player, 1};
	constexpr Sim::Controller kTrader{Sim::ControllerKind::Ai, 4};
	for (const char *module : kEventModules)
	{
		CAPTURE(module);
		World world;
		const Vfs::FileSystem files = Modules();
		Script::ScriptHost host{files};

		// The game's rule: a ping is for whoever commands its ship, and a ship no one does is no one's.
		int asked = 0;
		host.SendCommandsTo(
		    world.world,
		    [&](const Sim::SimEvent &event) -> std::optional<Sim::Controller>
		    {
			    ++asked;
			    const auto *pPing = event.event.try_cast<Ping>();
			    if (pPing && pPing->ship == entt::entity{12})
				    return kPlayer;
			    if (pPing && pPing->ship == entt::entity{13})
				    return kTrader;
			    return std::nullopt;
		    });
		host.Load("events", Events(module));
		const Said said;
		for (const auto ship : {12U, 13U, 14U})
		{
			Ping ping;
			ping.ship = entt::entity{ship};
			host.Dispatch(Sim::SimEvent{1, entt::meta_any{ping}});
		}

		// Asked once an event, and not for one no script handles.
		host.Dispatch(Sim::SimEvent{1, entt::meta_any{Inner{}}});
		CHECK(asked == 3);

		const std::vector<Pong> sent = Queued(world.world);
		REQUIRE(sent.size() == 2);
		for (const auto &[pong, sender] : {std::pair{sent[0], kPlayer}, std::pair{sent[1], kTrader}})
		{
			CHECK(pong.sender == sender);
			CHECK(pong.order.by == sender);
			REQUIRE(pong.orders.size() == 1);
			CHECK(pong.orders[0].by == sender);
		}
		CHECK(said.Contains("on_ping trapped: Script: a 'Test.Pong' names its sender"));
		CHECK(Traps(host, "events") == 1);
	}
}


TEST_CASE(
    "Script: an input is the script's, worked out from the option's other inputs, afresh each call")
{
	for (const char *module : kEventModules)
	{
		CAPTURE(module);
		World world;
		const Vfs::FileSystem files = Modules();
		Script::ScriptHost host{files};
		host.SendCommandsTo(world.world, kScripts);
		host.Load("events", Events(module));

		const Script::Inputs game = [](std::string_view input) -> double
		{
			if (input == "base")
				return 21.0;
			throw std::invalid_argument{std::format("no input '{}'", input)};
		};
		CHECK(host.Answers("doubled"));
		CHECK_FALSE(host.Answers("base"));
		CHECK(host.Input("doubled", game) == 42.0);

		// The same answer every call: nothing the last call did is seen by the next.
		CHECK(host.Input("answers", game) == 1.0);
		CHECK(host.Input("answers", game) == 1.0);
		CHECK_THROWS_AS(host.Input("base", game), std::invalid_argument);

		const Script::Inputs inputs = host.WithScripts(game);
		CHECK(inputs("doubled") == 42.0);
		CHECK(inputs("base") == 21.0);

		const Said said;
		CHECK(inputs("unknown") == 0.0);
		CHECK(said.Contains("unknown trapped: input 'nothing': no input 'nothing'"));
		CHECK(inputs("sends") == 0.0);
		CHECK(said.Contains("sends trapped: sent a 'Test.Pong' while answering an input"));
		CHECK(Queued(world.world).empty());
		CHECK(inputs("not-a-number") == 0.0);
		CHECK(said.Contains("input 'not-a-number' answered nan, read as 0"));
		CHECK(Traps(host, "events") == 3);
	}
}


TEST_CASE("Script: an answer that is no number is counted every time and logged the first ten")
{
	World world;
	const Vfs::FileSystem files = Modules();
	Script::ScriptHost host{files};
	host.SendCommandsTo(world.world, kScripts);
	host.Load("events", Events());
	const Script::Inputs game = [](std::string_view) { return 1.0; };
	const Said said;
	for (int call = 0; call < 25; ++call)
		CHECK(host.Input("not-a-number", game) == 0.0);
	CHECK(Traps(host, "events") == 25);
	std::size_t logged = 0;
	for (const std::string &message : said.Messages())
		logged += message.find("answered nan") != std::string::npos ? 1 : 0;
	CHECK(logged == 10);
	CHECK(said.Contains("its further traps are counted and not logged"));
}


TEST_CASE("Script: every script the registry defines loads, and one that does not is left out")
{
	World world;
	const std::filesystem::path scratch =
	    std::filesystem::path{JETTISON_SCRIPT_TEST_OUTPUT} / "registry-scripts";
	std::filesystem::remove_all(scratch);
	std::filesystem::create_directories(scratch / "defs/scripts");
	std::ofstream{scratch / "defs/scripts/events.yaml"}
	    << "version: 1\nmodule: events.wasm\ncapabilities: [log, send:Test.Pong]\n"
	       "events:\n  - {event: Test.Ping, function: on_ping}\n"
	       "inputs:\n  - {input: doubled, function: doubled}\n";
	std::ofstream{scratch / "defs/scripts/rogue.yaml"} << "version: 1\nmodule: rogue.wasm\n";

	Vfs::FileSystem files = Modules();
	files.AddMount({"defs", scratch, false});
	Sim::DefinitionRegistry definitions{files};
	Script::LoadDefinitions(definitions);
	Script::ScriptHost host{files};
	host.SendCommandsTo(world.world, kScripts);
	const Said said;
	CHECK(host.LoadAll(definitions) == 1);
	CHECK(said.Contains(
	    "Script 'events': events.wasm loaded, 1 handler(s), 1 input(s), granted log, "
	    "send:Test.Pong"));
	CHECK(said.Contains(
	    "Script 'rogue': it imports 'abort' from 'env', which the host does not offer; it is left "
	    "out"));
	REQUIRE(host.Scripts().size() == 1);
	CHECK(host.Scripts().front().name == "events");

	// The header is every type Reflect marks Script, and a send for each the world applies.
	const std::string header = host.WriteHeader();
	CHECK(header.find("typedef struct Test_Ping") != std::string::npos);
	CHECK(header.find("jettison_send_Test_Pong") != std::string::npos);
	CHECK(header.find("jettison_send_Test_Ping") == std::string::npos);
}

namespace
{
// What a script keeps by key, in C and in Rust.
constexpr std::array<const char *, 2> kKeyModules{"keys.wasm", "keys_rs.wasm"};


Script::ScriptDefinition Keys(const char *module)
{
	Script::ScriptDefinition definition;
	definition.module = module;
	definition.capabilities = {"store"};
	definition.inputs = {{"stores", "stores"}};
	return definition;
}


std::int32_t CallOne(Script::ScriptHost &host, std::string_view function)
{
	const std::optional<std::vector<std::int32_t>> result = host.Call("keys", function, {});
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
} // namespace


TEST_CASE("Script: a script keeps bytes by key, past its instance, its unloading and a save")
{
	const Vfs::FileSystem files = Modules();
	for (const char *module : kKeyModules)
	{
		CAPTURE(module);
		Script::ScriptHost host{files};
		host.Load("keys", Keys(module));
		CHECK(CallOne(host, "recall") == -1);
		const std::array remembered{41};
		CHECK(host.Call("keys", "remember", remembered));
		CHECK(CallOne(host, "recall") == 41);
		CHECK(StatusOf(host, "keys").storedKeys == 1);
		CHECK(StatusOf(host, "keys").storedBytes == 9);
		CHECK(host.Call("keys", "forget", {}));
		CHECK(CallOne(host, "recall") == -1);
		CHECK(host.Store().at("keys").empty());

		const std::array seven{7};
		CHECK(host.Call("keys", "remember", seven));
		CHECK(CallOne(host, "held") == 2);

		// A script unloaded keeps its keys for when it loads again.
		host.Unload("keys");
		CHECK(host.Store().at("keys").size() == 1);
		host.Load("keys", Keys(module));
		CHECK(CallOne(host, "recall") == 7);

		// Through a save's section, into another host, whose script starts its memory again.
		const std::vector<std::byte> section = Script::WriteStore(host.Store());
		CHECK(Script::WriteStore(Script::ReadStore(section)) == section);
		Script::ScriptHost other{files};
		other.Load("keys", Keys(module));
		CHECK(other.Call("keys", "remember", remembered));
		CHECK(CallOne(other, "held") == 1);
		other.SetStore(Script::ReadStore(section));
		CHECK(CallOne(other, "recall") == 7);
		CHECK(CallOne(other, "held") == 0);
	}
}


TEST_CASE("Script: a store past the script's keys or bytes traps, and what it kept stays")
{
	const Vfs::FileSystem files = Modules();
	Script::HostLimits limits;
	limits.storeKeys = 4;
	limits.storeBytes = 1024;
	for (const char *module : kKeyModules)
	{
		CAPTURE(module);
		Script::ScriptHost host{files, limits};
		host.Load("keys", Keys(module));
		const Said said;
		const std::array four{4, 10};
		CHECK(host.Call("keys", "hoard", four));
		CHECK(StatusOf(host, "keys").storedKeys == 4);
		CHECK(StatusOf(host, "keys").storedBytes == 52);
		const std::array five{5, 10};
		CHECK_FALSE(host.Call("keys", "hoard", five));
		CHECK(said.Contains("hoard trapped: store: 'k"));
		CHECK(said.Contains("would be a key past its 4"));
		CHECK(StatusOf(host, "keys").storedKeys == 4);

		// Bytes: a key's replaced bytes are not counted twice, and more than the limit is refused.
		const std::array larger{1, 900};
		CHECK(host.Call("keys", "hoard", larger));
		CHECK(StatusOf(host, "keys").storedBytes == 3 + 900 + 39);
		const std::array tooLarge{1, 1000};
		CHECK_FALSE(host.Call("keys", "hoard", tooLarge));
		CHECK(said.Contains("1000 bytes under 'k"));
		CHECK(said.Contains("past its 1024"));
		CHECK(StatusOf(host, "keys").storedBytes == 3 + 900 + 39);

		CHECK_FALSE(host.Call("keys", "long_key", {}));
		CHECK(said.Contains("store: a key of 65 bytes, past the 64 a key may be"));

		// An input reads only its inputs, so it may not store.
		CHECK(host.Input("stores", [](std::string_view) { return 0.0; }) == 0.0);
		CHECK(said.Contains("stores trapped: stored 'count' while answering an input"));
		CHECK_FALSE(host.Store().at("keys").contains("count"));
	}

	// A module that stores without the grant is refused as it loads.
	Script::ScriptHost host{files};
	Script::ScriptDefinition ungranted = Keys(kKeyModules[0]);
	ungranted.capabilities.clear();
	CHECK_THROWS_WITH_AS(
	    host.Load("keys", ungranted), doctest::Contains("it imports 'store', which it is not granted"),
	    Script::ScriptError);
}


TEST_CASE("Script: a store's section that does not fit is refused")
{
	const auto section = [](const std::string &key, std::vector<std::byte> value)
	{
		Serialise::BinaryWriter writer{Script::kStoreSection};
		writer.WriteUnsigned(1, 4);
		writer.WriteName("keys");
		writer.WriteUnsigned(1, 4);
		writer.WriteBytes(Core::AsBytes(key));
		writer.WriteBytes(value);
		return writer.Finish({Script::kStoreVersion});
	};
	const std::vector<std::byte> fits = section("count", {std::byte{1}});
	CHECK(Script::ReadStore(fits).at("keys").at("count") == std::vector<std::byte>{std::byte{1}});
	CHECK_THROWS_WITH_AS(
	    Script::ReadStore(section("", {std::byte{1}})), doctest::Contains("keeps an empty key"),
	    Serialise::FormatError);
	CHECK_THROWS_WITH_AS(
	    Script::ReadStore(section("count", {})), doctest::Contains("keeps no bytes under 'count'"),
	    Serialise::FormatError);
	CHECK_THROWS_AS(Script::ReadStore(std::span{fits}.first(fits.size() - 1)), Serialise::FormatError);

	Serialise::BinaryDocument document = Serialise::BinaryDocument::Parse(fits, Script::kStoreSection);
	document.version = Script::kStoreVersion + 1;
	CHECK_THROWS_AS(Script::ReadStore(document.Emit()), Serialise::FormatVersionError);
}


// A game whose world applies the suite's command, keeping what it is sent, and whose scripts
// command as kScripts.
class ScriptedGame final : public Host::Game
{
  public:
	explicit ScriptedGame(std::vector<Pong> &applied) : m_applied{applied}
	{
	}


	void RegisterTypes() override
	{
		ScriptTest::RegisterTypes();
	}


	void RegisterWorld(Sim::SimWorld &world, const Sim::DefinitionRegistry & /*definitions*/) override
	{
		world.RegisterCommand<Pong>([this](Sim::SimWorld &, const Pong &pong)
		                            { m_applied.push_back(pong); });
	}


	Script::ScriptHost::Sender ScriptSender() override
	{
		return [](const Sim::SimEvent &) { return std::optional{kScripts}; };
	}

  private:
	std::vector<Pong> &m_applied;
};


namespace
{
// What scripts ask of their screens, written down, refusing what it is told to.
struct Shown final : Script::Screens
{
	std::vector<std::string> asked;
	std::string refuses;
	bool opens{true};


	void Note(const Script::ScreenOwner &owner, std::string what)
	{
		if (!refuses.empty() && what.starts_with(refuses))
			throw std::invalid_argument{"not yours"};
		asked.push_back(std::format("{}: {}", owner.script, what));
	}


	bool Open(
	    const Script::ScreenOwner &owner, std::string_view document, std::string_view place) override
	{
		Note(owner, std::format("open {} in '{}' of mount {}", document, place, owner.mount));
		return opens;
	}


	void Close(const Script::ScreenOwner &owner, std::string_view document) override
	{
		Note(owner, std::format("close {}", document));
	}


	void SetText(
	    const Script::ScreenOwner &owner, std::string_view name, std::uint32_t row,
	    std::string_view text) override
	{
		Note(owner, std::format("{}[{}] = '{}'", name, row, text));
	}


	void SetNumber(
	    const Script::ScreenOwner &owner, std::string_view name, std::uint32_t row,
	    double number) override
	{
		Note(owner, std::format("{}[{}] = {}", name, row, number));
	}


	void SetFlag(
	    const Script::ScreenOwner &owner, std::string_view name, std::uint32_t row, bool flag) override
	{
		Note(owner, std::format("{}[{}] = {}", name, row, flag));
	}


	void SetRows(const Script::ScreenOwner &owner, std::string_view list, std::uint32_t count) override
	{
		Note(owner, std::format("{} rows in {}", count, list));
	}


	void Publish(
	    const Script::ScreenOwner &owner, std::string_view name, const entt::meta_any &) override
	{
		Note(owner, std::format("publishes {}", name));
	}


	void Forget(std::string_view script) override
	{
		asked.push_back(std::format("{}: forgotten", script));
	}


	std::vector<std::string> Take()
	{
		return std::exchange(asked, {});
	}
};

constexpr std::array<const char *, 2> kScreenModules{"screens.wasm", "screens_rs.wasm"};


Script::ScriptDefinition ScreensOf(const char *module)
{
	Script::ScriptDefinition definition;
	definition.module = module;
	definition.capabilities = {"log", "ui"};
	definition.events = {
	    {"Screen.Ready", "on_ready"},
	    {"Screen.Pressed", "on_pressed"},
	    {"Screen.Typed", "on_typed"},
	    {"Screen.Closed", "on_closed"}};
	return definition;
}

using Lines = std::vector<std::string>;
} // namespace


TEST_CASE("Script: a script granted ui alone, with no world, fills a screen and hears it")
{
	for (const char *module : kScreenModules)
	{
		CAPTURE(module);
		const Vfs::FileSystem files = Modules();
		Script::ScriptHost host{files};
		host.Load("bids", ScreensOf(module));
		host.Load("other", ScreensOf(module));
		host.TellReady(); // with nothing to show on, not yet
		Shown shown;
		host.ShowOn(&shown);
		host.Unload("other");
		shown.Take();
		host.TellReady();
		CHECK(
		    shown.Take() == Lines{
		                        "bids: title[0] = 'Bids'", "bids: 2 rows in bids",
		                        "bids: bids.who[1] = 'Anna'", "bids: bids.offer[1] = 12.5",
		                        "bids: open[0] = true",
		                        "bids: open ui/bids.rml in 'console' of mount modules"});

		// Once an instance.
		host.TellReady();
		CHECK(shown.Take().empty());

		host.Tell(
		    "bids", entt::meta_any{
		                Script::ScreenPressed{"ui/bids.rml", "bid", {{"7 crates", 0.0}, {"1", 1.0}}}});
		CHECK(
		    shown.Take() ==
		    Lines{"bids: pressed[0] = 'bid'", "bids: argument[0] = '7 crates'", "bids: number[0] = 0"});
		host.Tell("bids", entt::meta_any{Script::ScreenTyped{"offer", 3, "21", 21.0, true}});
		CHECK(
		    shown.Take() ==
		    Lines{"bids: typed[3] = '21'", "bids: number[0] = 21", "bids: flag[0] = true"});
		host.Tell("bids", entt::meta_any{Script::ScreenClosed{"ui/bids.rml", true}});
		CHECK(shown.Take() == Lines{"bids: by_player[0] = true", "bids: close ui/bids.rml"});

		// For a script not loaded, no one's.
		host.Tell("nobody", entt::meta_any{Script::ScreenClosed{"ui/bids.rml", true}});
		CHECK(shown.Take().empty());
		CHECK(Traps(host, "bids") == 0);
	}
}


TEST_CASE("Script: an event told to one script is heard by no other")
{
	const Vfs::FileSystem files = Modules();
	Script::ScriptHost host{files};
	host.Load("bids", ScreensOf(kScreenModules[0]));
	host.Load("rival", ScreensOf(kScreenModules[1]));
	Shown shown;
	host.ShowOn(&shown);
	host.Tell("bids", entt::meta_any{Script::ScreenPressed{"ui/bids.rml", "bid", {}}});
	CHECK(shown.Take() == Lines{"bids: pressed[0] = 'bid'"});
}


TEST_CASE("Script: with no screens a script that asks for one is told so, once, and goes on")
{
	for (const char *module : kScreenModules)
	{
		CAPTURE(module);
		const Vfs::FileSystem files = Modules();
		Script::ScriptHost host{files};
		host.Load("bids", ScreensOf(module));
		const Said said;
		host.Tell("bids", entt::meta_any{Script::ScreenReady{}});
		host.Tell("bids", entt::meta_any{Script::ScreenReady{}});
		CHECK(said.Contains("Script 'bids' asks for a screen, and there is none here"));
		CHECK(std::ranges::count(said.Messages(), "bids: goes on without") == 2);
		CHECK(
		    std::ranges::count_if(
		        said.Messages(), [](const std::string &line)
		        { return line.find("there is none here") != std::string::npos; }) == 1);
		CHECK(Traps(host, "bids") == 0);
	}
}


TEST_CASE("Script: a ui call refused traps, saying why, and the script's screens are forgotten")
{
	for (const char *module : kScreenModules)
	{
		CAPTURE(module);
		const Vfs::FileSystem files = Modules();
		Script::ScriptHost host{files};
		Script::ScriptDefinition definition = ScreensOf(module);
		definition.inputs = {{"asks", "asks"}};
		host.Load("bids", definition);
		Shown shown;
		host.ShowOn(&shown);
		const Said said;
		shown.refuses = "open ui/";
		host.TellReady();
		CHECK(said.Contains("Script 'bids': on_ready trapped: ui_open: not yours"));
		CHECK(shown.Take().back() == "bids: forgotten");

		// A trap is not made again by hearing once more that it may open.
		host.TellReady();
		CHECK(shown.Take().empty());

		CHECK_FALSE(host.Call("bids", "bad_text", {}).has_value());
		CHECK(said.Contains("bad_text trapped: ui_text: a text that is not UTF-8"));
		CHECK_FALSE(host.Call("bids", "wild_text", {}).has_value());
		CHECK(said.Contains("wild_text trapped: Exception: out of bounds memory access"));
		CHECK(shown.Take() == Lines{"bids: forgotten", "bids: forgotten"});

		const Script::Inputs none = [](std::string_view) { return 0.0; };
		CHECK(host.Input("asks", none) == 0.0);
		CHECK(said.Contains("asks trapped: ui_open while answering an input"));
		CHECK(shown.Take().empty());
		CHECK(Traps(host, "bids") == 4);
	}
}


TEST_CASE("Script: a module that imports a screen's functions is refused without the grant")
{
	const Vfs::FileSystem files = Modules();
	Script::ScriptHost host{files};
	Script::ScriptDefinition definition = ScreensOf(kScreenModules[0]);
	definition.capabilities = {"log"};
	CHECK_THROWS_WITH_AS(host.Load("bids", definition), doctest::Contains("'ui_"), Script::ScriptError);
}


TEST_CASE("Script: a script's screens go as it is unloaded or stopped, and stay as it is loaded again")
{
	const Vfs::FileSystem files = Modules();
	Script::ScriptHost host{files};
	Shown shown;
	host.ShowOn(&shown);
	host.Load("bids", ScreensOf(kScreenModules[0]));
	host.TellReady();
	shown.Take();

	// Loaded again, as a reload does: nothing is closed, and it hears that it may open again.
	host.Load("bids", ScreensOf(kScreenModules[1]));
	CHECK(shown.Take().empty());
	host.TellReady();
	CHECK(shown.Take().size() == 6);

	// A save's keys make its instance afresh, and what it showed was the game's before.
	host.SetStore({});
	CHECK(shown.Take() == Lines{"bids: forgotten"});
	host.TellReady();
	CHECK(shown.Take().size() == 6);

	// Without the grant it may show nothing more.
	Script::ScriptDefinition bare;
	bare.module = "limits.wasm";
	host.Load("bids", bare);
	CHECK(shown.Take() == Lines{"bids: forgotten"});
	host.Unload("bids");
	CHECK(shown.Take().empty());

	// Stopped, past the time limit.
	Script::HostLimits limits;
	limits.fuel = 2'000'000'000;
	limits.time = std::chrono::milliseconds{50};
	Script::ScriptHost slow{files, limits};
	slow.ShowOn(&shown);
	Script::ScriptDefinition spins;
	spins.module = "limits.wasm";
	spins.fuel = limits.fuel;
	spins.capabilities = {"ui"};
	slow.Load("spins", spins);
	CHECK_FALSE(slow.Call("spins", "spin", {}).has_value());
	CHECK(slow.Scripts().front().stopped);
	CHECK(shown.Take() == Lines{"spins: forgotten"});
	slow.ShowOn(nullptr);
	host.ShowOn(nullptr);
}


TEST_CASE("Script: a session runs a mod's scripts beside its world, a server's as a client's")
{
	// A mod for both sides: its script's definition and its module.
	const std::filesystem::path mod =
	    std::filesystem::path{JETTISON_SCRIPT_TEST_OUTPUT} / "session-mod";
	std::filesystem::remove_all(mod);
	std::filesystem::create_directories(mod / "defs/scripts");
	std::filesystem::create_directories(mod / "scripts");
	std::filesystem::copy_file(
	    std::filesystem::path{JETTISON_SCRIPT_TEST_MODULES} / kEventModules[0],
	    mod / "scripts/events.wasm");
	std::ofstream{mod / "mod.yaml"} << "version: 1\nside: both\n";
	std::ofstream{mod / "defs/scripts/events.yaml"}
	    << "version: 1\nmodule: scripts/events.wasm\ncapabilities: [log, send:Test.Pong]\n"
	       "events:\n  - {event: Test.Ping, function: on_ping}\n"
	       "inputs:\n  - {input: doubled, function: doubled}\n";

	for (const bool server : {false, true})
	{
		CAPTURE(server);
		std::vector<Pong> applied;
		Host::Options options{{Vfs::Mount{"rain", mod, false}}, 1.0 / 60.0, 1};
		options.server = server;
		options.scripts = Script::HostLimits{};
		Host::Session session{std::move(options), std::make_unique<ScriptedGame>(applied)};
		REQUIRE(session.Scripts().Scripts().size() == 1);

		// The world's events, given to the scripts as whatever drives the world takes them.
		Ping ping;
		ping.count = 3;
		session.Scripts().Dispatch(Sim::SimEvent{1, entt::meta_any{ping}});
		CHECK(applied.empty());
		session.World().Step();
		REQUIRE(applied.size() == 1);
		CHECK(applied[0].total == 3);
		CHECK(applied[0].sender == kScripts);
	}

	// A session that does not ask for scripts loads none of them.
	std::vector<Pong> applied;
	Host::Session bare{
	    Host::Options{{Vfs::Mount{"rain", mod, false}}, 1.0 / 60.0, 1},
	    std::make_unique<ScriptedGame>(applied)};
	CHECK(bare.Definitions().Find<Script::ScriptDefinition>("events") == nullptr);
}


TEST_CASE(
    "Script: a mod for the client alone has scripts of the screen's, which no server loads or compares")
{
	const std::filesystem::path root =
	    std::filesystem::path{JETTISON_SCRIPT_TEST_OUTPUT} / "screen-script-mods";
	std::filesystem::remove_all(root);
	const auto put = [&](const char *mod, const char *file, std::string_view text)
	{
		std::filesystem::create_directories((root / mod / file).parent_path());
		std::ofstream{root / mod / file} << text;
	};
	put("world", "defs/scripts/taken.yaml", "version: 1\nmodule: scripts/limits.wasm\n");
	put("world", "mod.yaml", "version: 1\nside: both\n");
	put("meter", "mod.yaml", "version: 1\nside: client\n");
	put("meter", "ui/scripts/meter.yaml",
	    "version: 1\nmodule: ui/scripts/time.wasm\ncapabilities: [time]\n"
	    "events:\n  - {event: Script.Ready, function: on_begun}\n");
	put("meter", "ui/scripts/taken.yaml", "version: 1\nmodule: ui/scripts/time.wasm\n");
	put("meter", "ui/scripts/misspelt.yaml", "version: 1\nmodul: ui/scripts/time.wasm\n");
	std::filesystem::create_directories(root / "world/scripts");
	const std::filesystem::path modules{JETTISON_SCRIPT_TEST_MODULES};
	std::filesystem::copy_file(modules / "limits.wasm", root / "world/scripts/limits.wasm");
	std::filesystem::copy_file(modules / "time.wasm", root / "meter/ui/scripts/time.wasm");

	std::vector<Pong> applied;
	const auto session = [&](bool server, bool withMeter)
	{
		Host::Options options{{Vfs::Mount{"mod:world", root / "world", false}}, 1.0 / 60.0, 1};
		if (withMeter)
			options.content.push_back(Vfs::Mount{"mod:meter", root / "meter", false});
		options.server = server;
		options.scripts = Script::HostLimits{};
		return std::make_unique<Host::Session>(
		    std::move(options), std::make_unique<ScriptedGame>(applied));
	};
	const auto names = [](Host::Session &of)
	{
		Lines loaded;
		for (const Script::ScriptStatus &script : of.Scripts().Scripts())
			loaded.push_back(script.name);
		return loaded;
	};

	// The world's keeps its name, and is what both hold: a player may have the mod and the server not.
	const Test::LogCapture said{"script"};
	const auto pClient = session(false, true);
	CHECK(names(*pClient) == Lines{"meter", "taken"});
	CHECK(said.Contains("Script 'taken': a script of that name is loaded from defs/scripts"));
	CHECK(said.Contains("misspelt.yaml"));
	const auto pServer = session(true, false);
	CHECK_FALSE(
	    Host::ContentDifference(
	        Host::DescribeWorldContent(pClient->Files()),
	        Host::DescribeWorldContent(pServer->Files())));
	CHECK(names(*session(true, true)) == Lines{"taken"});
}


TEST_CASE("Script: one of the client's alone may ask for all but to answer the step, refused by name")
{
	ScriptTest::RegisterTypes();
	Sim::SimWorld world{1.0 / 60.0, 1};
	world.ShowInSnapshots<ScriptTest::Hold>();
	world.RegisterCommand<Pong>([](Sim::SimWorld &, const Pong &) {});
	const Vfs::FileSystem files = Modules();
	Script::ScriptHost host{files};
	host.SendCommandsTo(world);
	Script::ScriptDefinition definition;
	definition.module = "settings.wasm";
	definition.capabilities = {"log",   "time",           "settings",       "actions",       "ui",
	                           "store", "send:Test.Pong", "read:Test.Hold", "find:Test.Hold"};
	host.Load("mine", definition, Script::Reach::Screen);
	CHECK(host.Scripts().size() == 1);
	CHECK_THROWS_WITH_AS(
	    host.Load("mine", definition), "Script 'mine': a script of that name is loaded from ui/scripts",
	    Script::ScriptError);

	// Its place alone is what refuses it: the same is loaded as one of the world's.
	definition.inputs = {{"keeps", "keeps"}};
	host.Load("world's", definition);
	CHECK_THROWS_WITH_AS(
	    host.Load("other", definition, Script::Reach::Screen),
	    "Script 'other': it answers the input 'keeps', which the world's step asks for: a script of "
	    "the "
	    "client's alone, under ui/scripts, may not",
	    Script::ScriptError);

	// What the game does not have is told as it loads, by the name of what is missing.
	definition.inputs.clear();
	for (const auto &[capability, why] :
	     {std::pair{
	          "read:Test.Nothing", "it needs 'read:Test.Nothing', a type this game does not give"},
	      std::pair{
	          "send:Test.Ping", "it needs 'send:Test.Ping', a command nothing in this game applies"}})
	{
		CAPTURE(capability);
		definition.capabilities = {capability};
		CHECK_THROWS_WITH_AS(
		    host.Load("other", definition, Script::Reach::Screen), doctest::Contains(why),
		    Script::ScriptError);
	}
	definition.capabilities.clear();
	definition.events = {{"Test.Nothing", "on_nothing"}};
	CHECK_THROWS_WITH_AS(
	    host.Load("other", definition, Script::Reach::Screen),
	    "Script 'other': it needs the event 'Test.Nothing', which this game does not give scripts",
	    Script::ScriptError);
}
