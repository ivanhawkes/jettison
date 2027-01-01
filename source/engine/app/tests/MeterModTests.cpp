#include "HudPanels.h"
#include "ModActions.h"
#include "ModScreens.h"
#include "ModSettings.h"
#include "Settings.h"

#include <jettison/console/Console.h>
#include <jettison/core/Config.h>
#include <jettison/host/Session.h>
#include <jettison/host/WorldContent.h>
#include <jettison/input/ShellActions.h>
#include <jettison/net/Client.h>
#include <jettison/net/Key.h>
#include <jettison/net/Server.h>
#include <jettison/script/ScriptDefinition.h>
#include <jettison/script/ScriptHost.h>
#include <jettison/sim/DefinitionRegistry.h>
#include <jettison/sim/Events.h>
#include <jettison/test/LogCapture.h>
#include <jettison/test/Scratch.h>
#include <jettison/vfs/FileSystem.h>

#include "TestTypes.h"

#include <doctest/doctest.h>

#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <format>
#include <fstream>
#include <functional>
#include <limits>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

using namespace Jettison;
using Input::Keys::Character;

namespace
{
using Names = std::vector<std::string>;

constexpr const char *kMeter = "@meter/ui/meter/meter.rml";
constexpr std::array<const char *, 2> kLanguages{"c", "rs"};
constexpr double kFrame = 1.0 / 60.0;

// A second and a little, in frames.
constexpr int kAWhile = 70;


// The test mod with its script of the language, in a directory the runs of one player share.
void PutMod(const Test::Scratch &scratch, const char *language)
{
	std::filesystem::copy(
	    std::filesystem::path{JETTISON_TEST_MODS_DIR} / "meter", scratch.Path("meter"),
	    std::filesystem::copy_options::recursive);
	std::filesystem::create_directories(scratch.Path("meter/ui/scripts"));
	std::filesystem::copy_file(
	    std::filesystem::path{JETTISON_TEST_MOD_SCRIPTS} / std::format("meter-{}.wasm", language),
	    scratch.Path("meter/ui/scripts/meter.wasm"));

	// With an event of the suite's own, as a game has them, which the mod has a handler for.
	std::ofstream{scratch.Path("meter/ui/scripts/meter.yaml"), std::ios::app}
	    << "  - {event: Test.Ping, function: on_amount}\n";
}


Sim::SimEvent Did(std::string who, double amount)
{
	ScriptTest::Ping event;
	event.text = std::move(who);
	event.value = amount;
	return Sim::SimEvent{1, entt::meta_any{event}};
}


// One run of a program with the mod, over the player's files: what the shell has of it, and no world.
struct Run
{
	Vfs::FileSystem files;
	Input::InputSystem input;
	Console::Console console;
	App::Settings settings;
	Core::Config panelSettings;
	std::optional<Ui::UiSystem> ui;
	std::optional<Script::ScriptHost> scripts;
	std::optional<App::ModSettings> kept;
	std::optional<App::HudPanels> panels;
	std::optional<App::ModScreens> screens;
	std::optional<App::ModActions> actions;
	double seconds{0.0};


	explicit Run(const Test::Scratch &scratch) : settings{scratch.Path("user/settings.yaml")}
	{
		ScriptTest::RegisterTypes();
		App::RegisterArrangeScreenTypes();
		files.AddMount({"engine", JETTISON_ASSET_SOURCE_DIR, false});
		files.AddMount({"mod:meter", scratch.Path("meter"), false});
		Input::DefineShellActions(input);
		input.PushContext(Input::kModContext);
		settings.Load(input);
		ui.emplace(files, 1280, 720);
		ui->LoadFont("fonts/Roboto-Medium.ttf");
		ui->LoadFont("fonts/Hack-Regular.ttf");
		ui->SetLanguage("en");
		ui->SetInput(input);
		scripts.emplace(files);
		Sim::DefinitionRegistry definitions{files};
		Script::LoadDefinitions(definitions, Script::kScreenScriptDirectory);
		REQUIRE(scripts->LoadAll(definitions, {}, Script::Reach::Screen) == 1);
		kept.emplace(scratch.Path("user/mod-settings.bin"), *scripts);
		panels.emplace(*ui, panelSettings, [] {});
		screens.emplace(*ui, files, *scripts, *panels);
		actions.emplace(
		    input, settings, console, scripts->Actions(),
		    [this](std::string_view script, Script::ActionPressed pressed)
		    { screens->Act(script, std::move(pressed)); });
		Frames(2);
	}


	~Run()
	{
		kept->Write();
	}


	Run(const Run &) = delete;

	Run &operator=(const Run &) = delete;


	void Frames(int count)
	{
		for (int frame = 0; frame < count; ++frame)
		{
			input.Poll();
			actions->Poll();
			screens->Deliver(seconds += kFrame);
			kept->Update(seconds);
			panels->Update();
			ui->Update(seconds);
		}
	}


	void Press(Input::InputCode key)
	{
		input.SetButton(key, true);
		Frames(1);
		input.SetButton(key, false);
		Frames(1);
	}


	void Did(std::string who, double amount)
	{
		screens->Dispatch(::Did(std::move(who), amount), false);
	}


	// An element's text, by its name.
	std::string Shown(std::string_view element) const
	{
		for (const Ui::ElementInfo &each : ui->Elements(kMeter))
			if (each.name == element)
				return each.text;
		return "none";
	}


	Names Row(int row) const
	{
		Names texts;
		for (const char *column : {"name", "amount", "share", "rate"})
			texts.push_back(Shown(std::format("{}-{}", column, row)));
		return texts;
	}
};


// What a script sets, as it is set.
struct Recorder final : Script::Screens
{
	std::map<std::string, std::string> texts;
	std::map<std::string, std::vector<double>> numbers;


	bool Open(const Script::ScreenOwner &, std::string_view, std::string_view) override
	{
		return true;
	}


	void Close(const Script::ScreenOwner &, std::string_view) override
	{
	}


	void SetText(
	    const Script::ScreenOwner &, std::string_view name, std::uint32_t row,
	    std::string_view text) override
	{
		texts[std::format("{}-{}", name, row)] = text;
	}


	void SetNumber(
	    const Script::ScreenOwner &, std::string_view name, std::uint32_t row, double number) override
	{
		numbers[std::format("{}-{}", name, row)].push_back(number);
	}


	void SetFlag(const Script::ScreenOwner &, std::string_view, std::uint32_t, bool) override
	{
	}


	void SetRows(const Script::ScreenOwner &, std::string_view, std::uint32_t) override
	{
	}


	void Publish(const Script::ScreenOwner &, std::string_view, const entt::meta_any &) override
	{
	}


	void Forget(std::string_view) override
	{
	}
};
} // namespace


TEST_CASE("Meter mod: an event's amounts are added up by name, with each one's share and rate a second")
{
	for (const char *language : kLanguages)
	{
		CAPTURE(language);
		const Test::Scratch scratch{"meter-mod-tests"};
		PutMod(scratch, language);
		const Test::LogCapture log{{}, Core::Severity::Warning};
		Run run{scratch};
		REQUIRE(run.ui->ShownDocuments() == Names{kMeter});
		CHECK(run.Shown("name-0") == "none");
		run.Did("Ash", 100.0);
		run.Did("Birch", 300.0);

		// Two seconds on by the meter's own clock, and what is no amount adds nothing.
		run.Frames(120);
		run.Did("Ash", 500.0);
		for (const double wrong :
		     {0.0, -50.0, std::numeric_limits<double>::infinity(),
		      std::numeric_limits<double>::quiet_NaN()})
			run.Did("Cedar", wrong);
		run.Frames(kAWhile);
		CHECK(run.Row(0) == Names{"Ash", "600", "67%", "300.0/s"});
		CHECK(run.Row(1) == Names{"Birch", "300", "33%", "150.0/s"});
		CHECK(run.Shown("name-2") == "none");
		CHECK_FALSE(log.Contains(""));
	}
}


TEST_CASE("Meter mod: put away by the player's key, and its colour and key are there after a restart")
{
	for (const char *language : kLanguages)
	{
		CAPTURE(language);
		const Test::Scratch scratch{"meter-mod-tests"};
		PutMod(scratch, language);
		std::filesystem::create_directories(scratch.Path("user"));
		{
			Run run{scratch};
			App::Bind(run.input, Names{"mods", "meter.toggle", "Key.M"});
			run.settings.Save(run.input);
			run.Press(Character('m'));
			CHECK(run.ui->ShownDocuments().empty());
			run.Press(Character('m'));
			CHECK(run.ui->ShownDocuments() == Names{kMeter});
			CHECK_FALSE(run.ui->ModHasKeyboard());
			run.console.Execute("meter colour 3");
			run.Frames(2);
			run.Press(Character('m'));
			CHECK(run.ui->ShownDocuments().empty());
		}

		// As it was left: away, on its key, and then in its colour.
		Run run{scratch};
		CHECK(run.ui->ShownDocuments().empty());
		Recorder shown;
		run.Press(Character('m'));
		CHECK(run.ui->ShownDocuments() == Names{kMeter});
		run.scripts->ShowOn(&shown);
		run.scripts->TellReady();
		CHECK(shown.texts["colour-0"] == "#fab387");
		run.scripts->ShowOn(nullptr);
	}
}


TEST_CASE("Meter mod: the bars move to where the amounts have them, more names than rows or not")
{
	for (const char *language : kLanguages)
	{
		CAPTURE(language);
		const Test::Scratch scratch{"meter-mod-tests"};
		PutMod(scratch, language);
		ScriptTest::RegisterTypes();
		Vfs::FileSystem files;
		files.AddMount({"mod:meter", scratch.Path("meter"), false});
		Script::ScriptHost scripts{files};
		Sim::DefinitionRegistry definitions{files};
		Script::LoadDefinitions(definitions, Script::kScreenScriptDirectory);
		REQUIRE(scripts.LoadAll(definitions, {}, Script::Reach::Screen) == 1);
		Recorder shown;
		scripts.ShowOn(&shown);
		scripts.Advance(0.0);
		scripts.TellReady();
		scripts.Dispatch(Did("Ash", 100.0));
		scripts.Dispatch(Did("Birch", 50.0));
		for (int tenth = 1; tenth <= 30; ++tenth)
			scripts.Advance(tenth * 0.11);
		const std::vector<double> &width = shown.numbers["sources.width-1"];
		REQUIRE(width.size() > 20);
		CHECK(width.front() > 0.0);
		CHECK(width.front() < 30.0);
		for (std::size_t index = 1; index < width.size(); ++index)
			CHECK(width[index] >= width[index - 1]);
		CHECK(width.back() == doctest::Approx(50.0).epsilon(0.01));

		// A name too long is cut between two characters, and one with no row left is in the whole.
		scripts.Dispatch(Did("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa\xc3\xa9 and more", 1000.0));
		for (int name = 0; name < 20; ++name)
			scripts.Dispatch(Did(std::format("name {}", name), 1.0));
		scripts.Advance(10.0);
		CHECK(shown.texts["sources.name-0"] == std::string(31, 'a'));
		CHECK(shown.numbers["sources.share-0"].back() == doctest::Approx(100.0 * 1000.0 / 1170.0));
		CHECK_FALSE(shown.texts.contains("sources.name-12"));
		CHECK(scripts.Scripts().front().traps == 0);
		scripts.ShowOn(nullptr);
	}
}


TEST_CASE(
    "Meter mod: a player who has it joins a server that has not, and it counts what the server tells")
{
	const Test::Scratch scratch{"meter-mod-tests"};
	PutMod(scratch, "c");
	scratch.Put("base/defs/rules.yaml", "version: 1\n");
	ScriptTest::RegisterTypes();
	const auto session = [&](bool server)
	{
		Host::Options options{{Vfs::Mount{"base", scratch.Path("base"), false}}, kFrame, 1};
		if (!server)
			options.content.push_back({"mod:meter", scratch.Path("meter"), false});
		options.server = server;
		options.scripts = Script::HostLimits{};
		return std::make_unique<Host::Session>(std::move(options), std::make_unique<Host::Game>());
	};
	const auto pServed = session(true);
	const auto pPlayed = session(false);
	CHECK(pServed->Scripts().Scripts().empty());
	REQUIRE(pPlayed->Scripts().Scripts().size() == 1);

	// A game's own welcome and its one message, over the engine's network: what the server runs on, and
	// an amount.
	constexpr Net::MessageKind kWelcome = 1;
	constexpr Net::MessageKind kAmount = 2;
	const Net::ServerKey key = Net::GenerateServerKey();
	Net::ServerConfig serves;
	serves.port = 0;
	serves.protocol = "test";
	serves.versions = {1, 1};
	serves.secretKey = key.secretKey;
	std::optional<Net::SessionId> joined;
	Net::Server server{
	    serves, [&](Net::SessionId id, std::span<const std::byte>) -> std::optional<Net::Reason>
	    {
		    joined = id;
		    return std::nullopt;
	    }};
	Net::ClientConfig joins;
	joins.port = server.Port();
	joins.protocol = {"test", 1};
	joins.serverKey = key.publicKey;
	Net::Client client{joins};
	std::vector<Net::Message> heard;
	const auto until = [&](const std::function<bool()> &done)
	{
		const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds{5};
		while (!done())
		{
			REQUIRE(std::chrono::steady_clock::now() < deadline);
			server.Poll(std::chrono::milliseconds{1});
			for (Net::ClientEvent &event : client.Poll())
				if (event.type == Net::ClientEvent::Type::Message)
					heard.push_back(std::move(event.message));
		}
	};
	until([&] { return client.Admitted(); });
	REQUIRE(joined);
	REQUIRE(server.Send(
	    *joined, Net::Channel::Reliable, kWelcome,
	    Host::EncodeWorldContent(Host::DescribeWorldContent(pServed->Files()))));
	constexpr std::string_view kWho = "Ash";
	REQUIRE(server.Send(
	    *joined, Net::Channel::Reliable, kAmount, std::as_bytes(std::span{kWho.data(), kWho.size()})));
	until([&] { return heard.size() == 2; });
	REQUIRE(heard[0].kind == kWelcome);
	CHECK_FALSE(
	    Host::ContentDifference(
	        Host::DescribeWorldContent(pPlayed->Files()), Host::DecodeWorldContent(heard[0].body)));
	REQUIRE(heard[1].kind == kAmount);

	Recorder shown;
	Script::ScriptHost &scripts = pPlayed->Scripts();
	scripts.ShowOn(&shown);
	scripts.Advance(0.0);
	scripts.TellReady();
	scripts.Dispatch(
	    Did(std::string{reinterpret_cast<const char *>(heard[1].body.data()), heard[1].body.size()},
	        120.0));
	scripts.Advance(1.0);
	CHECK(shown.texts["sources.name-0"] == "Ash");
	CHECK(shown.numbers["sources.amount-0"].back() == 120.0);
	scripts.ShowOn(nullptr);
}
