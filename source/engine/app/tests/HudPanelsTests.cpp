#include "HudPanels.h"

#include <jettison/core/Config.h>
#include <jettison/test/Checks.h>
#include <jettison/test/Scratch.h>
#include <jettison/vfs/FileSystem.h>

#include <doctest/doctest.h>

#include <optional>
#include <string>
#include <string_view>
#include <vector>

using namespace Jettison;

namespace
{
using Words = std::vector<std::string>;

constexpr const char *kBids = "@copper/ui/bids.rml";

// Bodies of 100 by 50 dp: the mod's at the right, and the game's at the left.
constexpr const char *kBidsDocument = "<rml><head><title>Bids</title><style>body { right: 0; top: 0; "
                                      "width: 100dp; height: 50dp; }</style>"
                                      "</head><body/></rml>";
constexpr const char *kHudDocument = "<rml><head><title>Speed</title><style>body { left: 0; top: 0; "
                                     "width: 100dp; height: 50dp; }</style>"
                                     "</head><body/></rml>";


// A UI with a mod's panel and one of the game's, and settings that outlive it, as a file does a run.
struct Fixture
{
	Test::Scratch scratch{"hud-panels-tests"};
	Vfs::FileSystem files;
	Core::Config &settings;
	int saved{0};
	std::optional<Ui::UiSystem> ui;
	std::optional<App::HudPanels> panels;
	Ui::DocumentHandle bids;
	Ui::DocumentHandle hud;
	double seconds{0.0};


	explicit Fixture(Core::Config &kept) : settings{kept}
	{
		App::RegisterArrangeScreenTypes();
		scratch.Put("game/ui/hud.rml", kHudDocument);
		scratch.Put("mod/ui/bids.rml", kBidsDocument);
		files.AddMount({"engine", JETTISON_ASSET_SOURCE_DIR, false});
		files.AddMount({"game", scratch.Path("game"), false});
		files.AddMount({"mod:copper", scratch.Path("mod"), false});
		ui.emplace(files, 1000, 800);
		ui->LoadFont("fonts/Roboto-Medium.ttf");
		ui->SetLanguage("en");
		panels.emplace(*ui, settings, [this] { ++saved; });
		const Ui::ModHandle mod = ui->AddMod({"copper", 2, {0, 1}});
		bids = ui->OpenPanel(mod, "ui/bids.rml");
		panels->Add(bids, "copper");
		hud = ui->LoadDocument("ui/hud.rml");
		ui->Show(hud);
		panels->Add(hud, {});
		Frame();
	}


	void Frame()
	{
		panels->Update();
		ui->Update(seconds += 0.02);
	}


	Ui::FrameBox Box(Ui::DocumentHandle panel) const
	{
		return ui->Panel(panel).value().box;
	}


	// The mouse pressed there, moved by steps to the other place and let go, a frame between each.
	void Drag(int fromX, int fromY, int toX, int toY)
	{
		constexpr int kSteps = 4;
		ui->MouseMove(fromX, fromY, 0);
		ui->MouseButton(0, true, 0);
		Frame();
		for (int step = 1; step <= kSteps; ++step)
		{
			ui->MouseMove(
			    fromX + (toX - fromX) * step / kSteps, fromY + (toY - fromY) * step / kSteps, 0);
			Frame();
		}
		ui->MouseButton(0, false, 0);
		Frame();
		Frame();
	}
};
} // namespace


TEST_CASE("HUD panels: one dragged stands there after a restart, at another size of the screen too")
{
	Core::Config settings;
	{
		Fixture fixture{settings};
		CHECK(fixture.Box(fixture.bids) == Ui::FrameBox{900.0f, 0.0f, 100.0f, 50.0f});
		REQUIRE(fixture.panels->Arrange(true));
		fixture.Frame();
		fixture.ui->MouseMove(700, 20, 0);
		CHECK(fixture.ui->WantsMouse());

		// By the point it was taken by, and one frame after another.
		fixture.Drag(950, 25, 150, 425);
		CHECK(fixture.Box(fixture.bids) == Ui::FrameBox{100.0f, 400.0f, 100.0f, 50.0f});
		CHECK(fixture.saved == 1);

		// Past the edge it stops at it.
		fixture.Drag(150, 425, 999, 425);
		CHECK(fixture.Box(fixture.bids) == Ui::FrameBox{900.0f, 400.0f, 100.0f, 50.0f});
		CHECK(fixture.saved == 2);
		CHECK(fixture.panels->Arrange(false));
		fixture.Frame();
		fixture.ui->MouseMove(700, 21, 0);
		CHECK_FALSE(fixture.ui->WantsMouse());
	}
	Fixture again{settings};
	CHECK(again.Box(again.bids) == Ui::FrameBox{900.0f, 400.0f, 100.0f, 50.0f});
	CHECK(again.Box(again.hud) == Ui::FrameBox{0.0f, 0.0f, 100.0f, 50.0f});
	again.ui->SetSize(1920, 1080, 1.5f);
	again.Frame();
	CHECK(again.Box(again.bids).left == 1770.0f);
	CHECK(again.saved == 0);
}


TEST_CASE("HUD panels: one is sized by its corner, from where it stands to the screen's edge")
{
	Core::Config settings;
	Fixture fixture{settings};
	fixture.panels->Command(Words{"move", "ui/hud.rml", "0.5", "0.5"});
	fixture.Frame();
	REQUIRE(fixture.Box(fixture.hud) == Ui::FrameBox{450.0f, 375.0f, 100.0f, 50.0f});
	REQUIRE(fixture.panels->Arrange(true));
	fixture.Frame();

	// The screen in the middle is over it there, as the keys' way is for.
	fixture.panels->Choose(1);
	fixture.panels->Size({60.0f, 30.0f});
	fixture.Frame();
	CHECK(fixture.Box(fixture.hud) == Ui::FrameBox{450.0f, 375.0f, 160.0f, 80.0f});
	fixture.panels->Size({-900.0f, 9000.0f});
	fixture.Frame();
	CHECK(fixture.Box(fixture.hud) == Ui::FrameBox{450.0f, 375.0f, Ui::kLeastPanelSide, 425.0f});

	// By the mouse, at the top left, where nothing is over it.
	fixture.panels->Command(Words{"move", "ui/hud.rml", "0", "0"});
	fixture.panels->Command(Words{"size", "ui/hud.rml", "100", "50"});
	fixture.Frame();
	fixture.Frame();
	fixture.Drag(95, 45, 145, 65);
	CHECK(fixture.Box(fixture.hud) == Ui::FrameBox{0.0f, 0.0f, 150.0f, 70.0f});
}


TEST_CASE("HUD panels: a step of the keys less than a pixel is carried on to the next")
{
	Core::Config settings;
	Fixture fixture{settings};
	REQUIRE(fixture.panels->Arrange(true));
	fixture.panels->Choose(1);
	for (int step = 0; step < 8; ++step)
	{
		fixture.panels->Move({0.25f, 0.5f});
		fixture.Frame();
	}
	CHECK(fixture.Box(fixture.hud) == Ui::FrameBox{2.0f, 4.0f, 100.0f, 50.0f});
}


TEST_CASE("HUD panels: hidden and put back, by the screen's buttons, and kept so")
{
	Core::Config settings;
	{
		Fixture fixture{settings};
		REQUIRE(fixture.panels->Arrange(true));
		fixture.Frame();
		fixture.ui->Press("ui/arrange.rml", "toggle-1");
		fixture.Frame();
		CHECK_FALSE(fixture.ui->IsShown(fixture.hud));
		CHECK(fixture.panels->Arranging());
		fixture.panels->Command(Words{"move", kBids, "0", "1"});
		fixture.Frame();
		CHECK(
		    fixture.panels->Describe() ==
		    Words{
		        "@copper/ui/bids.rml: copper: Bids, 100 by 50 pixels at 0, 750, moved to 0.000 1.000",
		        "ui/hud.rml: Speed, 100 by 50 pixels at 0, 0, hidden by the player"});
	}
	Fixture again{settings};
	CHECK_FALSE(again.ui->IsShown(again.hud));
	REQUIRE(again.panels->Arrange(true));
	again.Frame();
	again.ui->Press("ui/arrange.rml", "put-all-back");
	again.Frame();
	again.Frame();
	CHECK(again.ui->IsShown(again.hud));
	CHECK(again.Box(again.bids) == Ui::FrameBox{900.0f, 0.0f, 100.0f, 50.0f});
	const std::string key = App::HudPanels::KeyOf(kBids);
	CHECK_FALSE(settings.GetNumber(key + ".across"));
	again.ui->Press("ui/arrange.rml", "done");
	CHECK_FALSE(again.panels->Arranging());
}


TEST_CASE("HUD panels: one changed as the run ends is kept once, however few frames were left")
{
	for (int updates = 0; updates <= 2; ++updates)
	{
		CAPTURE(updates);
		Core::Config settings;
		Fixture fixture{settings};
		fixture.panels->Flush();
		CHECK(fixture.saved == 0);
		fixture.panels->Command(Words{"hide", "ui/hud.rml"});
		for (int update = 0; update < updates; ++update)
			fixture.panels->Update();
		fixture.panels->Flush();
		CHECK(fixture.saved == 1);
		fixture.panels->Flush();
		fixture.Frame();
		CHECK(fixture.saved == 1);
	}
}


TEST_CASE(
    "HUD panels: what is not shown is not arranged, and with nothing to arrange it does not begin")
{
	Core::Config settings;
	Fixture fixture{settings};
	fixture.ui->Hide(fixture.hud);
	REQUIRE(fixture.panels->Arrange(true));
	fixture.panels->Choose(1);
	fixture.panels->Move({0.0f, 10.0f});
	fixture.Frame();
	CHECK(fixture.Box(fixture.bids).top == 10.0f);
	CHECK(fixture.Box(fixture.hud).top == 0.0f);

	// Closed while they are arranged, the last one ends it.
	fixture.ui->Close(fixture.bids);
	fixture.Frame();
	CHECK_FALSE(fixture.panels->Arranging());
	CHECK_FALSE(fixture.panels->Arrange(true));
	CHECK(
	    Test::Refusal([&] { fixture.panels->Command(Words{"arrange"}); }) ==
	    "there is no panel to arrange");
}


TEST_CASE("HUD panels: a setting that is no place leaves a panel where its document has it")
{
	Core::Config settings;
	const std::string key = App::HudPanels::KeyOf(kBids);
	settings.Set(key + ".across", "nan");
	settings.Set(key + ".down", "0.5");
	settings.Set(key + ".width", "wide");
	settings.Set(key + ".height", "50");
	const Fixture fixture{settings};
	CHECK(fixture.Box(fixture.bids) == Ui::FrameBox{900.0f, 0.0f, 100.0f, 50.0f});
}


TEST_CASE("HUD panels: no two documents have one key, and each is a key the settings take")
{
	CHECK(App::HudPanels::KeyOf("ui/hud.rml") == "panels.ui_2fhud_2erml");
	CHECK(App::HudPanels::KeyOf("ui/a_b.rml") != App::HudPanels::KeyOf("ui/a/b.rml"));
	CHECK(App::HudPanels::KeyOf("ui/a_2fb.rml") != App::HudPanels::KeyOf("ui/a/b.rml"));
	Core::Config settings;
	settings.Set(App::HudPanels::KeyOf("@c o-p\xc3\xa9/ui/x.rml") + ".hidden", "true");
}


TEST_CASE("HUD panels: a command refused says why, and changes nothing")
{
	Core::Config settings;
	Fixture fixture{settings};
	const Words before = fixture.panels->Describe();
	const auto refusal = [&](const Words &words)
	{ return Test::Refusal([&] { fixture.panels->Command(words); }); };
	CHECK(refusal({"move", "ui/none.rml", "0", "0"}) == "there is no panel 'ui/none.rml'");
	CHECK(refusal({"move", kBids, "0", "low"}) == "'0' and 'low' are not two numbers");
	CHECK(refusal({"size", kBids, "nan", "3"}) == "'nan' and '3' are not two numbers");
	CHECK(refusal({"hide"}).starts_with("takes arrange, done"));
	CHECK(fixture.panels->Describe() == before);
}
