// What mods need every day (J225): time and timers, the player's settings, keys and finding things.
#include "TestTypes.h"

#include <jettison/script/ScriptEvents.h>
#include <jettison/script/ScriptHost.h>
#include <jettison/serialise/Archive.h>
#include <jettison/sim/Events.h>
#include <jettison/sim/SimWorld.h>
#include <jettison/test/LogCapture.h>
#include <jettison/test/Scratch.h>
#include <jettison/vfs/FileSystem.h>

#include <doctest/doctest.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <format>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

using namespace Jettison;

namespace
{
constexpr std::array<const char *, 2> kTimeModules{"time.wasm", "time_rs.wasm"};
constexpr std::array<const char *, 2> kSettingModules{"settings.wasm", "settings_rs.wasm"};


Vfs::FileSystem Modules()
{
	Vfs::FileSystem files;
	files.AddMount({"modules", JETTISON_SCRIPT_TEST_MODULES, false});
	return files;
}

struct Said : Test::LogCapture
{
	Said() : Test::LogCapture{"script"}
	{
	}
};


Script::ScriptDefinition TimeDefinition(const char *module)
{
	Script::ScriptDefinition definition;
	definition.module = module;
	definition.capabilities = {"time"};
	definition.events = {{"Script.Ready", "on_begun"}, {"Time.Due", "on_due"}};
	for (const char *input : {"clock", "counts", "starts", "stops"})
		definition.inputs.push_back({input, input});
	return definition;
}


Script::ScriptDefinition Settings(const char *module)
{
	Script::ScriptDefinition definition;
	definition.module = module;
	definition.capabilities = {"settings"};
	definition.inputs = {{"keeps", "keeps"}, {"reads", "reads"}};
	return definition;
}


std::int32_t Ask(Script::ScriptHost &host, std::string_view script, std::string_view function)
{
	const std::optional<std::vector<std::int32_t>> result = host.Call(script, function, {});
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


TEST_CASE("Script: a timer is heard at its interval, or once, and no oftener for a frame that is late")
{
	const Vfs::FileSystem files = Modules();
	for (const char *module : kTimeModules)
	{
		CAPTURE(module);
		Script::ScriptHost host{files};
		host.Load("time", TimeDefinition(module));
		const auto ask = [&](std::string_view function) { return Ask(host, "time", function); };
		CHECK(ask("begun") == 0);
		host.Advance(10.0);
		CHECK(ask("begun") == 1);
		CHECK(ask("milliseconds") == 10'000);
		host.Advance(10.25);
		CHECK(ask("once") == 1);
		CHECK(ask("ticks") == 0);
		host.Advance(10.5);
		host.Advance(11.0);
		CHECK(ask("ticks") == 2);

		// Ten of its intervals in one frame are one event, and the next is an interval after it.
		host.Advance(16.0);
		CHECK(ask("ticks") == 3);
		host.Advance(16.25);
		CHECK(ask("ticks") == 3);
		host.Advance(16.5);
		CHECK(ask("ticks") == 4);
		CHECK(host.Call("time", "stop", {}));
		host.Advance(20.0);
		CHECK(ask("ticks") == 4);
		CHECK(ask("once") == 1);
		CHECK(ask("begun") == 1);
		CHECK(StatusOf(host, "time").traps == 0);
	}
}


TEST_CASE("Script: a timer too short, too long, of no number or no name, or one too many is refused")
{
	const Vfs::FileSystem files = Modules();
	Script::HostLimits limits;
	limits.timers = 3;
	for (const char *module : kTimeModules)
	{
		CAPTURE(module);
		Script::ScriptHost host{files, limits};
		host.Load("time", TimeDefinition(module));
		const Said said;
		const auto start = [&](std::int32_t count, std::int32_t milliseconds)
		{ return host.Call("time", "start", std::array{count, milliseconds}).has_value(); };
		CHECK_FALSE(start(1, 99));
		CHECK(said.Contains(
		    "Script 'time': start trapped: timer_start: 'a0' is of 0.099 s, and a timer is of 0.1 to "
		    "86400"));
		CHECK_FALSE(start(1, 0));
		CHECK_FALSE(start(1, -500));
		CHECK_FALSE(start(1, 86'400'001));
		CHECK_FALSE(host.Call("time", "start_nan", {}));
		CHECK_FALSE(host.Call("time", "start_unnamed", {}));
		CHECK(said.Contains("start_unnamed trapped: timer_start: an empty key"));
		CHECK_FALSE(start(4, 100));
		CHECK(said.Contains("timer_start: 'a3' would be a timer past its 3"));

		// What a refused call had started went with its instance, and those allowed run.
		host.Advance(1.0);
		host.Advance(2.0);
		CHECK(Ask(host, "time", "asked") == 0);
	}
	Script::ScriptHost host{files, limits};
	Script::ScriptDefinition alone = TimeDefinition(kTimeModules[0]);
	alone.events.erase(alone.events.begin());
	host.Load("time", alone);
	CHECK(host.Call("time", "start", std::array{3, 100}));

	// Started again, one is the same timer and none the more.
	CHECK(host.Call("time", "start", std::array{3, 100}));
	host.Advance(0.1);
	CHECK(Ask(host, "time", "asked") == 3);
}


TEST_CASE(
    "Script: a script's timers go with its instance, which begins anew for a save and not for a trap")
{
	const Vfs::FileSystem files = Modules();
	for (const char *module : kTimeModules)
	{
		CAPTURE(module);
		Script::ScriptHost host{files};
		host.Load("time", TimeDefinition(module));
		host.Advance(0.0);
		host.SetStore({});
		CHECK(Ask(host, "time", "begun") == 0);
		host.Advance(1.0);
		CHECK(Ask(host, "time", "begun") == 1);
		CHECK(Ask(host, "time", "ticks") == 0);
		host.Load("time", TimeDefinition(module));
		host.Advance(1.1);
		CHECK(Ask(host, "time", "begun") == 1);

		// A trap in a timer's handler ends every timer, so it is not called to trap again for ever.
		CHECK(host.Call("time", "start_trap", {}));
		for (double seconds = 2.0; seconds < 6.0; seconds += 0.5)
			host.Advance(seconds);
		CHECK(StatusOf(host, "time").traps == 1);
		CHECK(Ask(host, "time", "begun") == 0);
		CHECK(Ask(host, "time", "ticks") == 0);
	}
}


TEST_CASE("Script: the step a handler reads is its snapshot's, and no input may ask for the time")
{
	const Vfs::FileSystem files = Modules();
	ScriptTest::RegisterTypes();
	Sim::SimWorld world{1.0 / 60.0, 1};
	world.Step();
	world.Step();
	const Sim::Snapshot snapshot = Sim::Capture(world);
	for (const char *module : kTimeModules)
	{
		CAPTURE(module);
		Script::ScriptHost host{files};
		host.Load("time", TimeDefinition(module));
		CHECK(Ask(host, "time", "step") == 0);
		host.ReadFrom(snapshot);
		CHECK(Ask(host, "time", "step") == 2);
		host.Advance(5.0);
		const Said said;
		for (const auto &[input, import] :
		     {std::pair{"clock", "time_seconds"}, std::pair{"counts", "time_step"},
		      std::pair{"starts", "timer_start"}, std::pair{"stops", "timer_stop"}})
		{
			CHECK(host.Input(input, [](std::string_view) { return 0.0; }) == 0.0);
			CHECK(said.Contains(std::format("{} trapped: {} while answering an input", input, import)));
		}

		// Nor did the one it tried to stop.
		host.Advance(5.5);
		CHECK(Ask(host, "time", "ticks") == 1);
	}
	Script::ScriptHost host{files};
	Script::ScriptDefinition ungranted = TimeDefinition(kTimeModules[0]);
	ungranted.capabilities.clear();
	CHECK_THROWS_WITH_AS(
	    host.Load("time", ungranted), doctest::Contains("which it is not granted"),
	    Script::ScriptError);
}


TEST_CASE("Script: what a mod keeps for the player is its scripts' alone, and is in no save")
{
	// Two mods of the one module, and a second script of the first's.
	Vfs::FileSystem files;
	const Test::Scratch scratch{"script-settings"};
	for (const char *mod : {"one", "two"})
	{
		std::filesystem::create_directories(scratch.Path(mod));
		for (const char *module : kSettingModules)
			std::filesystem::copy_file(
			    std::filesystem::path{JETTISON_SCRIPT_TEST_MODULES} / module,
			    scratch.Path(mod) / (std::string{mod} + module));
		files.AddMount({std::string{"mod:"} + mod, scratch.Path(mod), false});
	}
	for (const char *module : kSettingModules)
	{
		CAPTURE(module);
		Script::ScriptHost host{files};
		const auto load = [&](const char *name, const std::string &path)
		{
			Script::ScriptDefinition definition = Settings(path.c_str());
			definition.inputs.clear();
			host.Load(name, definition);
		};
		load("a", std::string{"one"} + module);
		load("b", std::string{"one"} + module);
		load("other", std::string{"two"} + module);
		CHECK(host.SettingsRevision() == 0);
		CHECK(Ask(host, "a", "kept") == -1);
		CHECK(host.Call("a", "keep", std::array{7}));
		CHECK(Ask(host, "a", "kept") == 7);
		CHECK(Ask(host, "b", "kept") == 7);
		CHECK(Ask(host, "other", "kept") == -1);
		CHECK(host.SettingsRevision() == 1);

		// The same again is no change, so nothing is written for it.
		CHECK(host.Call("b", "keep", std::array{7}));
		CHECK(host.SettingsRevision() == 1);

		// A game loaded changes none of it, and no save holds it.
		CHECK(host.Store().empty());
		host.SetStore({});
		CHECK(Ask(host, "a", "kept") == 7);

		// Nor does a mod unloaded, whose file is read by a later run.
		host.Unload("a");
		host.Unload("b");
		const std::vector<std::byte> bytes = Script::WriteSettings(host.Settings());
		CHECK(Script::ReadSettings(bytes) == host.Settings());
		CHECK_THROWS_AS((void)Script::ReadStore(bytes), Serialise::FormatError);
		Script::ScriptHost again{files};
		again.SetSettings(Script::ReadSettings(bytes));
		again.Load("a", Settings((std::string{"one"} + module).c_str()));
		CHECK(Ask(again, "a", "kept") == 7);
		CHECK(again.Call("a", "drop", {}));
		CHECK(Ask(again, "a", "kept") == -1);
		CHECK(again.SettingsRevision() == 1);
	}
}


TEST_CASE("Script: a mod is refused more of the player's settings than it may keep, and its inputs any")
{
	const Vfs::FileSystem files = Modules();
	Script::HostLimits limits;
	limits.storeKeys = 3;
	limits.storeBytes = 1024;
	for (const char *module : kSettingModules)
	{
		CAPTURE(module);
		Script::ScriptHost host{files, limits};
		host.Load("meter", Settings(module));
		const Said said;
		CHECK(host.Call("meter", "hoard", std::array{3, 10}));
		const Script::ScriptStore before = host.Settings();
		CHECK_FALSE(host.Call("meter", "hoard", std::array{4, 10}));
		CHECK(said.Contains(
		    "Script 'meter': hoard trapped: setting_store: 'k3' would be a key past its 3"));
		CHECK_FALSE(host.Call("meter", "hoard", std::array{1, 1020}));
		CHECK(
		    said.Contains("setting_store: 1020 bytes under 'k0' would keep 1046 bytes, past its 1024"));
		CHECK_FALSE(host.Call("meter", "unnamed", {}));
		CHECK(said.Contains("setting_store: an empty key"));
		CHECK(host.Settings() == before);
		for (const auto &[input, import] :
		     {std::pair{"keeps", "setting_store"}, std::pair{"reads", "setting_load"}})
		{
			CHECK(host.Input(input, [](std::string_view) { return 0.0; }) == 0.0);
			CHECK(said.Contains(std::format("{} trapped: {} while answering an input", input, import)));
		}
		CHECK(host.Settings() == before);
	}
	Script::ScriptHost host{files};
	Script::ScriptDefinition ungranted = Settings(kSettingModules[0]);
	ungranted.capabilities = {"store"};
	CHECK_THROWS_WITH_AS(
	    host.Load("meter", ungranted), doctest::Contains("which it is not granted"),
	    Script::ScriptError);
}


TEST_CASE("Script: a script hears its own actions, declared as names the settings can hold and no more")
{
	const Vfs::FileSystem files = Modules();
	Script::ScriptDefinition definition;
	definition.capabilities = {"actions"};
	definition.events = {{"Action.Pressed", "on_action"}};
	definition.actions = {"toggle", "next_colour"};
	for (const char *module : {"actions.wasm", "actions_rs.wasm"})
	{
		CAPTURE(module);
		definition.module = module;
		Script::ScriptHost host{files};
		host.Load("meter", definition);
		const std::vector<Script::ScriptAction> actions = host.Actions();
		REQUIRE(actions.size() == 2);
		CHECK(actions[1].mod == "modules");
		CHECK(actions[1].script == "meter");
		CHECK(actions[1].name == "next_colour");
		host.Tell("meter", Script::ActionPressed{"toggle", {}});
		CHECK(Ask(host, "meter", "pressed") == 1);
		CHECK(Ask(host, "meter", "size") == 6);
		CHECK(Ask(host, "meter", "value") == -1);
		host.Tell("meter", Script::ActionPressed{"next_colour", {{"3", 3.0}}});
		CHECK(Ask(host, "meter", "value") == 3);
	}

	Script::HostLimits limits;
	limits.actions = 2;
	Script::ScriptHost host{files, limits};
	const auto refused = [&](std::vector<std::string> names, std::string_view why)
	{
		Script::ScriptDefinition wrong = definition;
		wrong.actions = std::move(names);
		CHECK_THROWS_WITH_AS(
		    host.Load("meter", wrong), doctest::Contains(std::string{why}.c_str()),
		    Script::ScriptError);
	};
	refused({"a", "b", "c"}, "Script 'meter': it declares 3 actions, more than the 2 a script may");
	refused({"a", "a"}, "it declares the action 'a' twice");
	for (const std::string &name :
	     {std::string{}, std::string{"a.b"}, std::string{"put away"}, std::string(65, 'a')})
		refused({name}, "is not a name of 1 to 64 letters, digits and underscores");
	definition.capabilities.clear();
	refused({"toggle"}, "it declares actions, and is not granted 'actions'");
	CHECK(host.Actions().empty());
}


TEST_CASE("Script: a handler finds which entities have a component in the snapshot, so many an answer")
{
	ScriptTest::RegisterTypes();
	Sim::SimWorld world{1.0 / 60.0, 1};
	world.ShowInSnapshots<ScriptTest::Hold>();
	entt::registry &registry = world.Registry();
	const Vfs::FileSystem files = Modules();
	Script::ScriptDefinition definition;
	definition.capabilities = {"find:Test.Hold"};
	definition.inputs = {{"finds", "finds"}};
	constexpr std::int32_t kHolds = 600;

	// Every other one, added from the last to the first, so the storage's order is not the
	// identifiers'.
	std::vector<entt::entity> ships(std::size_t{2} * kHolds);
	registry.create(ships.begin(), ships.end());
	for (std::size_t index = ships.size(); index > 0; index -= 2)
		registry.emplace<ScriptTest::Hold>(ships[index - 1]);
	for (const char *module : {"find.wasm", "find_rs.wasm"})
	{
		CAPTURE(module);
		definition.module = module;
		Sim::Snapshot snapshot;
		Script::ScriptHost host{files};
		host.SendCommandsTo(world);
		host.Load("finds", definition);
		const auto ask = [&](std::string_view function, std::int32_t argument)
		{
			const auto answer = host.Call("finds", function, std::array{argument});
			REQUIRE(answer);
			return answer->front();
		};

		// With no snapshot, and with one of nothing, there is none.
		CHECK(ask("count", 10) == 0);
		host.ReadFrom(snapshot);
		CHECK(ask("count", 10) == 0);
		snapshot = Sim::Capture(world);
		CHECK(ask("count", 1) == kHolds);
		CHECK(ask("count", 7) == kHolds);
		CHECK(ask("count", 300) == kHolds);
		CHECK(Ask(host, "finds", "most") == 256);
		CHECK(ask("count", 0) == 0);

		// From one that is there and from one that has none, and past the last.
		const auto identifier = [&](std::size_t index)
		{ return static_cast<std::int32_t>(entt::to_integral(ships[index])); };
		CHECK(ask("after", identifier(1)) == identifier(3));
		CHECK(ask("after", identifier(2)) == identifier(3));
		CHECK(ask("after", identifier(ships.size() - 1)) == -1);

		const Said said;
		CHECK_FALSE(host.Call("finds", "wild", {}));
		CHECK(said.Contains(
		    "Script 'finds': wild trapped: find:Test.Hold: an array of 1 entities at 2147483632 is not "
		    "within its memory"));

		// A count whose bytes are past 32 bits is no small array.
		CHECK_FALSE(host.Call("finds", "too_many", {}));
		CHECK(said.Contains("an array of 1073741825 entities at"));
		CHECK(host.Input("finds", [](std::string_view) { return 0.0; }) == 0.0);
		CHECK(said.Contains("finds trapped: find:Test.Hold while answering an input"));
	}
	Script::ScriptHost host{files};
	CHECK_THROWS_WITH_AS(
	    host.Load("finds", definition),
	    doctest::Contains("it needs 'find:Test.Hold', a component this game's world does not show"),
	    Script::ScriptError);
	host.SendCommandsTo(world);
	for (const auto &[capability, why] :
	     {std::pair{"find:Test.Pong", "a component this game's world does not show"},
	      std::pair{"find:Test.Nothing", "a type this game does not give scripts"},
	      std::pair{"read:Test.Hold", "it imports 'find:Test.Hold', which it is not granted"}})
	{
		CAPTURE(capability);
		definition.capabilities = {capability};
		CHECK_THROWS_WITH_AS(
		    host.Load("finds", definition), doctest::Contains(why), Script::ScriptError);
	}
}
