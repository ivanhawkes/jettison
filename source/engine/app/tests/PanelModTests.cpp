#include "Description.h"
#include "HudPanels.h"
#include "ModScreens.h"

#include <jettison/core/Config.h>
#include <jettison/reflect/Reflect.h>
#include <jettison/script/ScriptHost.h>
#include <jettison/test/LogCapture.h>
#include <jettison/test/Scratch.h>
#include <jettison/ui/Amount.h>
#include <jettison/ui/Published.h>
#include <jettison/vfs/FileSystem.h>

#include <doctest/doctest.h>

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

using namespace Jettison;

namespace
{
using Names = std::vector<std::string>;

constexpr const char *kGauge = "@gauge/ui/gauge/speed.rml";

// A game that publishes its speed, as the ground sample does, with the test mod that has no code beside
// another mod, and no world.
struct Fixture
{
	Test::Scratch scratch{"panel-mod-tests"};
	Vfs::FileSystem files;
	Test::LogCapture log{{}, Core::Severity::Warning};
	Core::Config &settings;
	Ui::Amount speed{.now = 0.0, .most = 90.0};
	Ui::Published published;
	std::optional<Ui::UiSystem> ui;
	std::optional<Script::ScriptHost> scripts;
	std::optional<App::HudPanels> panels;
	std::optional<App::ModScreens> screens;
	double seconds{0.0};


	explicit Fixture(Core::Config &kept) : settings{kept}
	{
		App::RegisterArrangeScreenTypes();
		App::RegisterPanelTypes();
		std::filesystem::copy(
		    std::filesystem::path{JETTISON_TEST_MODS_DIR} / "gauge", scratch.Path("gauge"),
		    std::filesystem::copy_options::recursive);
		scratch.Put("base/ui/game.rml", "<rml><head/><body/></rml>");
		scratch.Put("other/ui/other.rml", "<rml><head/><body/></rml>");
		files.AddMount({"engine", JETTISON_ASSET_SOURCE_DIR, false});
		files.AddMount({"base", scratch.Path("base"), false});
		files.AddMount({"mod:gauge", scratch.Path("gauge"), false});
		files.AddMount({"mod:other", scratch.Path("other"), false});
		published.Bind("speed", &speed, "How fast, in kilometres an hour");
		ui.emplace(files, 1280, 720);
		ui->LoadFont("fonts/Roboto-Medium.ttf");
		ui->LoadFont("fonts/Hack-Regular.ttf");
		ui->SetLanguage("en");
		ui->Publish(published);
		scripts.emplace(files);
		panels.emplace(*ui, settings, [] {});
		screens.emplace(*ui, files, *scripts, *panels);
		screens->ReadPanels();
		Frame();
	}


	void Frame()
	{
		screens->Deliver(seconds += 0.02);
		panels->Update();
		ui->Update(seconds);
	}


	std::string Shown(std::string_view element) const
	{
		for (const Ui::ElementInfo &each : ui->Elements(kGauge))
			if (each.name == element)
				return each.text;
		return "none";
	}


	// The mouse pressed there, moved to the other place and let go, a frame between each.
	void Drag(int fromX, int fromY, int toX, int toY)
	{
		ui->MouseMove(fromX, fromY, 0);
		ui->MouseButton(0, true, 0);
		Frame();
		ui->MouseMove((fromX + toX) / 2, (fromY + toY) / 2, 0);
		Frame();
		ui->MouseMove(toX, toY, 0);
		Frame();
		ui->MouseButton(0, false, 0);
		Frame();
		Frame();
	}
};


struct Ship
{
	std::string name;
	std::vector<Ship> tenders;
};
} // namespace


TEST_CASE("Panel mods: one with no code shows what the game publishes, and stands where it was dragged")
{
	Core::Config settings;
	std::string stood;
	{
		Fixture fixture{settings};
		const std::string own = fixture.panels->Describe().front();
		REQUIRE(fixture.ui->ShownDocuments() == Names{kGauge});
		CHECK(fixture.Shown("speed") == "0");
		fixture.speed.now = 42.4;
		fixture.published.Changed("speed");
		fixture.Frame();
		CHECK(fixture.Shown("speed") == "42");
		CHECK(fixture.log.Messages().empty());
		CHECK(
		    fixture.screens->Describe() ==
		    Names{"ui/panels/speed.yaml: ui/gauge/speed.rml of the mod gauge, a panel of the HUD"});
		CHECK(fixture.ui->Problems() == 0);

		REQUIRE(fixture.panels->Arrange(true));
		fixture.Frame();
		fixture.Drag(60, 660, 1000, 100);
		CHECK(fixture.panels->Arrange(false));
		const Names panels = fixture.panels->Describe();
		REQUIRE(panels.size() == 1);
		stood = panels.front();
		CHECK(panels.front().starts_with("@gauge/ui/gauge/speed.rml: gauge: Speed, "));
		CHECK(panels.front().find(" pixels at 964, ") != std::string::npos);

		// As large as it was, from the bottom of the screen, where its document has it.
		const std::string large = own.substr(0, own.find(" pixels"));
		CHECK(panels.front().starts_with(large));
	}
	const Fixture again{settings};
	CHECK(again.panels->Describe().front() == stood);
}


TEST_CASE("Panel mods: a file saved, added or taken away is followed as the game runs")
{
	Core::Config settings;
	Fixture fixture{settings};
	fixture.scratch.Put("other/ui/panels/a.yaml", "version: 1\ndocument: ui/other.rml\n");
	fixture.screens->ReadPanels();
	CHECK(fixture.ui->ShownDocuments() == Names{kGauge, "@other/ui/other.rml"});
	fixture.screens->ReadPanels();
	CHECK(fixture.ui->OpenDocuments() == 2);

	fixture.scratch.Put("other/ui/second.rml", "<rml><head/><body/></rml>");
	fixture.scratch.Put("other/ui/panels/a.yaml", "version: 1\ndocument: ui/second.rml\n");
	fixture.screens->ReadPanels();
	CHECK(fixture.ui->ShownDocuments() == Names{kGauge, "@other/ui/second.rml"});

	std::filesystem::remove(fixture.scratch.Path("other/ui/panels/a.yaml"));
	fixture.screens->ReadPanels();
	fixture.Frame();
	CHECK(fixture.ui->ShownDocuments() == Names{kGauge});
	CHECK(fixture.panels->Describe().size() == 1);
}


TEST_CASE(
    "Panel mods: what is not the mod's or does not read is refused, by its mod and file, until mended")
{
	Core::Config settings;
	Fixture fixture{settings};
	const auto refusal = [&](const std::string &definition)
	{
		fixture.scratch.Put("other/ui/panels/a.yaml", definition);
		fixture.screens->ReadPanels();
		const std::string line = fixture.screens->Describe().back();
		const std::string start = "ui/panels/a.yaml: ";
		REQUIRE(line.starts_with(start));
		return line.substr(line.find("refused: ") + 9);
	};
	CHECK(
	    refusal("version: 1\ndocument: ui/game.rml\n") ==
	    "'ui/game.rml' is not a document of the mod 'other': it is of 'base'");
	CHECK(
	    refusal("version: 1\ndocument: ui/gauge/speed.rml\n") ==
	    "'ui/gauge/speed.rml' is not a document of the mod 'other': it is of 'gauge'");
	CHECK(
	    refusal("version: 1\ndocument: ../base/ui/game.rml\n") ==
	    "'../base/ui/game.rml' is not the path of a document");
	CHECK(refusal("version: 1\n") == "'' is not the path of a document");
	CHECK(refusal("version: 1\ndocumnet: ui/other.rml\n").find("documnet") != std::string::npos);
	CHECK(refusal("{{{").find("refused") == std::string::npos);
	CHECK(fixture.log.Contains("The mod 'other' has no panel by 'ui/panels/a.yaml'"));
	CHECK(fixture.ui->ShownDocuments() == Names{kGauge});

	// Its document not there yet, and then there, with the definition as it was.
	CHECK(
	    refusal("version: 1\ndocument: ui/late.rml\n") ==
	    "'ui/late.rml' is not a document of the mod 'other': there is no such file");
	fixture.screens->ReadPanels();
	CHECK(fixture.ui->OpenDocuments() == 1);
	fixture.scratch.Put("other/ui/late.rml", "<rml><head/><body/></rml>");
	fixture.screens->ReadPanels();
	CHECK(fixture.ui->ShownDocuments() == Names{kGauge, "@other/ui/late.rml"});
}


TEST_CASE("Panel mods: a rule that is wrong is told of its mod, whose panel is there without it")
{
	Core::Config settings;
	Fixture fixture{settings};
	fixture.scratch.Put(
	    "other/ui/other.rml", "<rml><head/>\n<body data-model=\"game\">\n"
	                          "<p data-rule-fast=\"sped.share > 0.9\">x</p></body></rml>");
	fixture.scratch.Put("other/ui/panels/a.yaml", "version: 1\ndocument: ui/other.rml\n");
	fixture.screens->ReadPanels();
	CHECK(fixture.ui->ShownDocuments() == Names{kGauge, "@other/ui/other.rml"});
	CHECK(
	    fixture.screens->RefusedRules("mod:other") ==
	    std::vector<Ui::RefusedRule>{
	        {"ui/other.rml, line 3, data-rule-fast", "there is no 'sped' here; there is speed"}});
	CHECK(fixture.screens->RefusedRules("mod:gauge").empty());
	CHECK(fixture.screens->RefusedRules("mod:none").empty());
}


TEST_CASE("Panel mods: one for a place the game gives waits for it, and is one mod's at a time")
{
	Core::Config settings;
	Fixture fixture{settings};
	fixture.scratch.Put(
	    "other/ui/panels/a.yaml", "version: 1\ndocument: ui/other.rml\nplace: console\n");
	fixture.screens->ReadPanels();
	CHECK(
	    fixture.screens->Describe().back() ==
	    "ui/panels/a.yaml: ui/other.rml of the mod other, not open");
	const Scene::ScreenHandle screen = fixture.ui->CreateScreen(200, 100);
	fixture.screens->GivePlace("console", screen);
	CHECK(
	    fixture.screens->Describe().back() ==
	    "ui/panels/a.yaml: ui/other.rml of the mod other, in 'console'");

	// Not on the HUD, so not the player's to arrange.
	CHECK(fixture.panels->Describe().size() == 1);
	fixture.scratch.Put("gauge/ui/b.rml", "<rml><head/><body/></rml>");
	CHECK_FALSE(fixture.screens->Open({"b", "mod:gauge"}, "ui/b.rml", "console"));
	CHECK(fixture.log.Contains("'other' has the place 'console'"));

	fixture.screens->GivePlace("console", {});
	fixture.ui->DestroyScreen(screen);
	fixture.Frame();
	CHECK(fixture.screens->Describe().back().ends_with("not open"));
	fixture.screens->GivePlace("console", fixture.ui->CreateScreen(200, 100));
	CHECK(fixture.screens->Describe().back().ends_with("in 'console'"));
}


TEST_CASE("Panel mods: what is published is listed for an author, with all that is in it")
{
	static const bool registered = []
	{
		Reflect::RegisterType<Ship>("Test.Ship")
		    .Field<&Ship::name>("name")
		    .Field<&Ship::tenders>("tenders");
		return true;
	}();
	(void)registered;
	const Ui::Amount speed;
	const Ui::Wait docking;
	const Ship ship;
	Ui::Published published;
	published.Bind("speed", &speed, "How fast, in kilometres an hour");
	published.Bind("docking", &docking, "Until she is docked");
	published.Bind("ship", &ship, "The one aboard");
	CHECK(
	    App::DescribePublished(published) == "  speed: Ui.Amount. How fast, in kilometres an hour\n"
	                                         "    now: double\n"
	                                         "    least: double\n"
	                                         "    most: double\n"
	                                         "    share: double, worked out\n"
	                                         "  docking: Ui.Wait. Until she is docked\n"
	                                         "    began: double\n"
	                                         "    ends: double\n"
	                                         "    left: double, worked out\n"
	                                         "    share: double, worked out\n"
	                                         "  ship: Test.Ship. The one aboard\n"
	                                         "    name: string\n"
	                                         "    tenders: list of Test.Ship\n");
}
