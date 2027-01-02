// Instruments and files for a mod's scripts (J248): what the imports hand on and answer, whose they
// are, and the library in both languages. What does it for them is the app suite's.
#include <jettison/script/Files.h>
#include <jettison/script/Midi.h>
#include <jettison/script/ScriptHost.h>
#include <jettison/test/LogCapture.h>
#include <jettison/vfs/FileSystem.h>

#include <doctest/doctest.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <format>
#include <map>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

using namespace Jettison;

namespace
{
constexpr std::array<const char *, 2> kModules{"midi.wasm", "midi_rs.wasm"};
constexpr std::int32_t kLongest = 300'000;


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


// Two ports, and every call as a line.
class Instruments : public Script::Midi
{
  public:
	std::vector<std::string> Ports() override
	{
		return {"Made up:1", "Another:1"};
	}

	std::optional<std::uint32_t> Open(std::string_view script, std::string_view name) override
	{
		calls.push_back(std::format("{} opens {}", script, name));
		if (name == "Another:1")
			return std::nullopt;
		return 3;
	}

	void SetPace(
	    std::string_view script, std::uint32_t port, std::uint32_t piece, double every,
	    double between) override
	{
		calls.push_back(std::format("{} paces {}: {} {} {}", script, port, piece, every, between));
	}

	std::uint32_t Send(
	    std::string_view script, std::uint32_t port, std::span<const std::uint8_t> message) override
	{
		if (port != 3)
			throw std::invalid_argument{"no port of that number"};
		sent.assign(message.begin(), message.end());
		calls.push_back(std::format("{} sends {}", script, message.size()));
		return 7;
	}

	std::uint32_t Ask(std::string_view script, const Script::MidiAsking &asking) override
	{
		calls.push_back(
		    std::format(
		        "{} asks {}: {} {} {} {} {}", script, asking.port, asking.message.size(),
		        asking.last.size(), asking.more.size(), asking.seconds, asking.tries));
		return 8;
	}

	void Stop(std::string_view script, std::uint32_t number) override
	{
		calls.push_back(std::format("{} stops {}", script, number));
	}

	std::uint32_t Gone(std::string_view, std::uint32_t number) const override
	{
		return number * 100;
	}

	std::uint32_t Coming(std::string_view, std::uint32_t port) const override
	{
		return port * 10;
	}

	void Still(std::string_view script) override
	{
		calls.push_back(std::format("{} stilled", script));
	}

	void Forget(std::string_view script) override
	{
		calls.push_back(std::format("{} forgotten", script));
	}

	std::vector<std::string> calls;
	std::vector<std::uint8_t> sent;
};


class Kept : public Script::Files
{
  public:
	bool Write(std::string_view mount, std::string_view name, std::span<const std::byte> bytes) override
	{
		if (bytes.size() > 200'000)
			return false;
		files[std::format("{}/{}", mount, name)] = {bytes.begin(), bytes.end()};
		return true;
	}

	std::optional<std::vector<std::byte>> Read(
	    std::string_view mount, std::string_view name) const override
	{
		const auto found = files.find(std::format("{}/{}", mount, name));
		return found == files.end() ? std::nullopt : std::optional{found->second};
	}

	std::vector<std::string> Names(std::string_view mount) const override
	{
		std::vector<std::string> names;
		for (const auto &[path, bytes] : files)
			if (path.starts_with(std::format("{}/", mount)))
				names.push_back(path.substr(mount.size() + 1));
		return names;
	}

	std::map<std::string, std::vector<std::byte>> files;
};


Script::ScriptDefinition Definition(const char *module)
{
	Script::ScriptDefinition definition;
	definition.module = module;
	definition.capabilities = {"files", "midi"};
	definition.events = {
	    {"Midi.Answered", "on_answered"},
	    {"Midi.Heard", "on_heard"},
	    {"Midi.Port", "on_port"},
	    {"Midi.Sent", "on_sent"}};

	// The longest message, gone through a byte at a time.
	definition.fuel = Script::HostLimits{}.fuel;
	return definition;
}


std::int32_t Ask(
    Script::ScriptHost &host, std::string_view function,
    const std::vector<std::int32_t> &arguments = {})
{
	const std::optional<std::vector<std::int32_t>> result = host.Call("synth", function, arguments);
	REQUIRE(result);
	REQUIRE(result->size() == 1);
	return result->front();
}
} // namespace


TEST_CASE("Script MIDI: the calls of a mod go to what plays for it, and say whose they are")
{
	const Vfs::FileSystem files = Modules();
	for (const char *module : kModules)
	{
		CAPTURE(module);
		Instruments midi;
		Script::ScriptHost host{files};
		host.PlayOn(&midi);
		host.Load("synth", Definition(module), Script::Reach::Screen);
		CHECK(Ask(host, "open", {0}) == 3);
		CHECK(Ask(host, "open", {1}) == -1);
		CHECK(Ask(host, "open", {2}) == -2);
		CHECK(Ask(host, "send", {3, kLongest}) == 7);
		REQUIRE(midi.sent.size() == kLongest);
		CHECK(midi.sent.front() == 0xF0);
		CHECK(midi.sent[kLongest / 2] == 5);
		CHECK(midi.sent.back() == 0xF7);
		CHECK(Ask(host, "ask", {3}) == 8);
		CHECK(Ask(host, "gone", {7}) == 700);
		CHECK(Ask(host, "coming", {3}) == 30);
		CHECK(host.Call("synth", "stop", std::array{8}));
		CHECK(
		    midi.calls == std::vector<std::string>{
		                      "synth opens Made up:1", "synth opens Another:1",
		                      std::format("synth sends {}", kLongest), "synth paces 3: 16 0.01 0.05",
		                      "synth asks 3: 4 6 3 0.5 2", "synth stops 8"});

		// A refusal traps, and what it had goes with the instance that had it.
		const Said said;
		midi.calls.clear();
		CHECK_FALSE(host.Call("synth", "send", std::array{4, 10}));
		CHECK(said.Contains("send trapped: midi_send: no port of that number"));
		CHECK(midi.calls == std::vector<std::string>{"synth forgotten"});
		host.Load("synth", Definition(module), Script::Reach::Screen);
		CHECK(midi.calls.size() == 2);
		host.Unload("synth");
		CHECK(midi.calls.size() == 3);
	}
}


TEST_CASE("Script MIDI: a message is read by the handler that hears of it, and by no other call")
{
	const Vfs::FileSystem files = Modules();
	for (const char *module : kModules)
	{
		CAPTURE(module);
		Instruments midi;
		Script::ScriptHost host{files};
		host.PlayOn(&midi);
		host.Load("synth", Definition(module), Script::Reach::Screen);
		host.Tell("synth", Script::MidiPort{.port = 3, .listens = true, .sends = false});
		CHECK(Ask(host, "told") == 1310);
		const std::array<std::uint8_t, 6> message{0xF0, 1, 2, 3, 4, 0xF7};
		host.Tell("synth", Script::MidiHeard{.port = 3, .size = 6, .seconds = 1.0}, message);
		CHECK(Ask(host, "told") == 0xF0 + 10 + 0xF7);
		CHECK(Ask(host, "unheard") == 0);
		const std::vector<std::uint8_t> dump(kLongest, 1);
		host.Tell("synth", Script::MidiHeard{.port = 3, .size = kLongest, .seconds = 1.0}, dump);
		CHECK(Ask(host, "told") == kLongest);
		host.Tell(
		    "synth",
		    Script::MidiAnswered{
		        .question = 2, .reply = Script::MidiReply::Last, .which = 1, .size = 6, .seconds = 1.0},
		    message);
		CHECK(Ask(host, "told") == 2116);
		host.Tell("synth", Script::MidiAnswered{.question = 2, .reply = Script::MidiReply::Nothing});
		CHECK(Ask(host, "told") == 2200);
		host.Tell("synth", Script::MidiSent{.number = 9, .end = Script::MidiEnd::Lost});
		CHECK(Ask(host, "told") == 92);
		CHECK(host.Scripts().at(0).traps == 0);
	}
}


TEST_CASE("Script MIDI: with none, or kept from it by the player, a mod finds no ports and goes on")
{
	const Vfs::FileSystem files = Modules();
	const std::vector<std::string> heard{"Midi.Heard"};
	for (const char *module : kModules)
	{
		CAPTURE(module);
		Script::ScriptHost host{files};
		const Said said;
		host.Load("synth", Definition(module), Script::Reach::Screen);
		const auto nothing = [&]
		{
			CHECK(Ask(host, "open", {0}) == -2);
			CHECK(Ask(host, "send", {3, 10}) == 0);
			CHECK(Ask(host, "ask", {3}) == 0);
			CHECK(Ask(host, "coming", {3}) == 0);
			CHECK(host.Call("synth", "stop", std::array{1}));
		};
		nothing();
		CHECK(said.Contains("Script 'synth' asks for MIDI, and there is none here"));
		Instruments midi;
		host.PlayOn(&midi);
		host.Withhold(host.Scripts().at(0).mod, heard, heard);
		nothing();
		CHECK(midi.calls == std::vector<std::string>{"synth stilled"});
		midi.calls.clear();

		// One that may listen and not send.
		host.Withhold(host.Scripts().at(0).mod, heard, {});
		CHECK(Ask(host, "open", {0}) == 3);
		CHECK(Ask(host, "send", {3, 10}) == 0);
		CHECK(Ask(host, "ask", {3}) == 0);
		CHECK(midi.calls == std::vector<std::string>{"synth stilled", "synth opens Made up:1"});
		CHECK(host.Scripts().at(0).traps == 0);
	}
}


TEST_CASE("Script MIDI: no script of the world's has it or files")
{
	const Vfs::FileSystem files = Modules();
	for (const char *capability : {"midi", "files"})
	{
		Script::ScriptDefinition definition = Definition(kModules[0]);
		definition.capabilities = {capability};
		definition.events.clear();
		Script::ScriptHost host{files};
		CHECK_THROWS_WITH_AS(
		    host.Load("synth", definition), doctest::Contains("the player's own machine's"),
		    Script::ScriptError);
	}
}


TEST_CASE("Script files: a mod's own are written, read and listed, and it names no others")
{
	const Vfs::FileSystem files = Modules();
	for (const char *module : kModules)
	{
		CAPTURE(module);
		Script::ScriptHost host{files};
		host.Load("synth", Definition(module), Script::Reach::Screen);
		CHECK(Ask(host, "write", {1, 10}) == 0);
		CHECK(Ask(host, "read", {1}) == -1);
		CHECK(Ask(host, "files") == 0);
		Kept kept;
		host.KeepFilesBy(&kept);
		CHECK(Ask(host, "write", {1, 1000}) == 1);
		CHECK(Ask(host, "write", {2, 0}) == 1);
		CHECK(Ask(host, "write", {3, kLongest}) == 0);
		CHECK(Ask(host, "read", {1}) == 1000);
		CHECK(Ask(host, "read", {2}) == 0);
		CHECK(Ask(host, "read", {3}) == -1);
		CHECK(Ask(host, "files") == 2);
		const Said said;
		CHECK_FALSE(host.Call("synth", "escape", {}));
		CHECK(said.Contains("escape trapped: file_write: a file's name is of letters"));
		CHECK(kept.files.size() == 2);
	}
	for (const char *name : {"a", "Bass (2).syx", "k2000-all.syx", "1_2.3", "com.syx", "COM10", "(a)"})
		CHECK(Script::IsFileName(name));
	for (const char *name :
	     {"", ".", "..", ".hidden", "a.", "a ", " a", "a/b", "a\\b", "a:b", "-a", "nul", "Con.syx",
	      "com1.syx", "LPT9", "caf\xC3\xA9"})
	{
		CAPTURE(name);
		CHECK_FALSE(Script::IsFileName(name));
	}
	CHECK(Script::IsFileName(std::string(64, 'a')));
	CHECK_FALSE(Script::IsFileName(std::string(65, 'a')));
	CHECK_FALSE(Script::IsFileName(std::string_view{"a\0b", 3}));
}


TEST_CASE("Script MIDI: what makers do to data comes out as their vectors say, in both languages")
{
	const Vfs::FileSystem files = Modules();
	for (const char *module : kModules)
	{
		CAPTURE(module);
		Script::ScriptHost host{files};
		host.Load("synth", Definition(module), Script::Reach::Screen);
		CHECK(Ask(host, "library") == 0);
	}
}
