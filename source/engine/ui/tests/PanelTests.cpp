#include <jettison/ui/PanelPlace.h>
#include <jettison/ui/UiSystem.h>
#include <jettison/ui/ValueModel.h>

#include <jettison/test/Scratch.h>
#include <jettison/vfs/FileSystem.h>

#include <doctest/doctest.h>

#include <format>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

using namespace Jettison;

namespace
{
constexpr int kWidth = 640;
constexpr int kHeight = 480;
constexpr const char *kGauge = "ui/gauge.rml";


// A document whose body is 100 by 50 dp with its margin, 20 dp from the right and 10 dp down.
std::string Document(std::string_view style = {})
{
	return std::format(
	    "<rml><head><title>Gauge</title><style>body {{ display: block; font-family: Droid Sans; "
	    "font-size: 16px; right: 20dp; top: 10dp; margin-left: 5dp; width: 100dp; height: 50dp; }} "
	    "button {{ pointer-events: auto; display: block; width: 100dp; height: 50dp; }} "
	    "{}</style></head>"
	    "<body data-model=\"gauge\"><button id=\"press\" data-event-click=\"press('it')\">"
	    "<span id=\"rows\"><p style=\"display: block; height: 100dp\" data-for=\"row : rows\"/></span>"
	    "</button></body></rml>",
	    style);
}


struct Fixture
{
	Test::Scratch scratch{"panel-tests"};
	Vfs::FileSystem files;
	std::optional<Ui::UiSystem> ui;
	Ui::ModHandle mod;
	double seconds{0.0};


	explicit Fixture(std::string_view style = {})
	{
		files.AddMount({"assets", JETTISON_ASSET_SOURCE_DIR, false});
		scratch.Put(std::string{"mod/"} + kGauge, Document(style));
		scratch.Put(std::string{"game/"} + "ui/hud.rml", Document(style));
		files.AddMount({"game", scratch.Path("game"), false});
		files.AddMount({"mod", scratch.Path("mod"), false});
		ui.emplace(files, kWidth, kHeight);
		ui->LoadFont("fonts/DroidSans.ttf");
		mod = ui->AddMod({"copper", 2, {0, 1}});
		Ui::ValueModel &values = ui->Values(mod, "gauge");
		values.SetLimits({.names = 8, .rows = 256, .textBytes = 4096});
		values.SetRows("rows", 0);
	}


	void Update()
	{
		ui->Update(seconds += 0.02);
	}


	Ui::DocumentHandle Open(const Ui::PanelPlace &place = {})
	{
		const Ui::DocumentHandle panel = ui->OpenPanel(mod, kGauge);
		ui->PlacePanel(panel, place);
		Update();
		return panel;
	}


	Ui::FrameBox Box(Ui::DocumentHandle panel) const
	{
		return ui->Panel(panel).value().box;
	}
};
} // namespace


TEST_CASE("Panels: a place in a room and the box there are each other's, and both are held to the room")
{
	const Ui::FrameBox room{100.0f, 50.0f, 400.0f, 200.0f};
	const Ui::FrameBox box{200.0f, 50.0f, 200.0f, 100.0f};
	const glm::vec2 at = Ui::PlaceIn(box, room);
	CHECK(at == glm::vec2{0.5f, 0.0f});
	CHECK(Ui::BoxAt(at, {200.0f, 100.0f}, room) == box);

	// Out past each edge.
	CHECK(Ui::PlaceIn({-900.0f, -900.0f, 200.0f, 100.0f}, room) == glm::vec2{0.0f, 0.0f});
	CHECK(Ui::PlaceIn({900.0f, 900.0f, 200.0f, 100.0f}, room) == glm::vec2{1.0f, 1.0f});

	// As large as the room or larger, it has one place.
	CHECK(Ui::PlaceIn({300.0f, 60.0f, 400.0f, 300.0f}, room) == glm::vec2{0.0f, 0.0f});
	CHECK(
	    Ui::BoxAt({1.0f, 1.0f}, {500.0f, 300.0f}, room) == Ui::FrameBox{100.0f, 50.0f, 500.0f, 300.0f});
}


TEST_CASE("Panels: one not arranged stands where its document has it, and one arranged at its share")
{
	Fixture fixture;
	const Ui::DocumentHandle panel = fixture.Open();
	CHECK(fixture.Box(panel) == Ui::FrameBox{520.0f, 10.0f, 100.0f, 50.0f});
	CHECK(fixture.ui->Panel(panel)->title == "Gauge");
	CHECK(fixture.ui->Panel(panel)->path == "@copper/ui/gauge.rml");

	// At the right edge and half way down, at any size of the frame and of the interface.
	fixture.ui->PlacePanel(panel, {.at = glm::vec2{1.0f, 0.5f}, .size = {}, .hidden = false});
	fixture.Update();
	CHECK(fixture.Box(panel) == Ui::FrameBox{540.0f, 215.0f, 100.0f, 50.0f});
	fixture.ui->SetSize(1280, 720, 2.0f);
	fixture.Update();
	CHECK(fixture.Box(panel) == Ui::FrameBox{1080.0f, 310.0f, 200.0f, 100.0f});

	// Put back, it is where its document has it, in the size the frame has now.
	fixture.ui->PlacePanel(panel, {});
	fixture.Update();
	CHECK(fixture.Box(panel) == Ui::FrameBox{1040.0f, 20.0f, 200.0f, 100.0f});
}


TEST_CASE("Panels: a size is the player's, no smaller than can be held and no larger than the room")
{
	Fixture fixture;
	const Ui::DocumentHandle panel =
	    fixture.Open({.at = glm::vec2{1.0f, 1.0f}, .size = glm::vec2{200.0f, 80.0f}, .hidden = false});
	CHECK(fixture.Box(panel) == Ui::FrameBox{440.0f, 400.0f, 200.0f, 80.0f});

	fixture.ui->PlacePanel(
	    panel, {.at = glm::vec2{0.0f, 0.0f}, .size = glm::vec2{1.0f, 9000.0f}, .hidden = false});
	fixture.Update();
	CHECK(fixture.Box(panel) == Ui::FrameBox{0.0f, 0.0f, Ui::kLeastPanelSide, 480.0f});
}


TEST_CASE("Panels: the game's room holds every panel, and one that grows is kept whole in it")
{
	Fixture fixture{"body { height: auto; } button { height: auto; }"};
	fixture.ui->SetPanelRoom({.left = 0.25f, .top = 0.25f, .width = 0.5f, .height = 0.5f});
	CHECK(fixture.ui->PanelRoom() == Ui::FrameBox{160.0f, 120.0f, 320.0f, 240.0f});
	const Ui::DocumentHandle panel = fixture.Open();

	// Its document's place is out of the room.
	CHECK(fixture.Box(panel).left == 380.0f);
	CHECK(fixture.Box(panel).top == 120.0f);

	fixture.ui->PlacePanel(panel, {.at = glm::vec2{0.0f, 1.0f}, .size = {}, .hidden = false});
	fixture.ui->Values(fixture.mod, "gauge").SetRows("rows", 2);
	fixture.Update();
	CHECK(fixture.Box(panel) == Ui::FrameBox{160.0f, 160.0f, 100.0f, 200.0f});
	fixture.ui->Values(fixture.mod, "gauge").SetRows("rows", 9);
	fixture.Update();
	fixture.Update();
	CHECK(fixture.Box(panel) == Ui::FrameBox{160.0f, 120.0f, 100.0f, 240.0f});
}


TEST_CASE("Panels: what a document sets on its own body stays, and one that grew is as small again")
{
	Fixture fixture;
	const auto body = [&](std::string_view style)
	{
		fixture.scratch.Put(
		    "mod/ui/inline.rml",
		    std::format(
		        "<rml><head><style>body {{ display: block; font-family: Droid Sans; }}"
		        "div {{ display: block; }}</style></head>"
		        "<body data-model=\"gauge\" style=\"{}\"><div style=\"height: 100px\" "
		        "data-for=\"row : rows\"/></body></rml>",
		        style));
		const Ui::DocumentHandle panel = fixture.ui->OpenPanel(fixture.mod, "ui/inline.rml");
		fixture.ui->PlacePanel(panel, {});
		fixture.Update();
		return panel;
	};
	const Ui::DocumentHandle fixed = body("left: 120px; top: 50px; width: 90px; height: 60px;");
	const Ui::FrameBox own{120.0f, 50.0f, 90.0f, 60.0f};
	CHECK(fixture.Box(fixed) == own);
	fixture.ui->PlacePanel(
	    fixed, {.at = glm::vec2{1.0f, 0.0f}, .size = glm::vec2{200.0f, 80.0f}, .hidden = false});
	fixture.Update();
	CHECK(fixture.Box(fixed) == Ui::FrameBox{440.0f, 0.0f, 200.0f, 80.0f});
	fixture.ui->PlacePanel(fixed, {});
	fixture.Update();
	CHECK(fixture.Box(fixed) == own);

	// With a border, which its sides are given without; and to the limit it has itself where that is
	// the less.
	const auto heights = [&](Ui::DocumentHandle panel)
	{
		std::vector<float> seen;
		for (const std::uint32_t rows : {2U, 9U, 2U})
		{
			fixture.ui->Values(fixture.mod, "gauge").SetRows("rows", rows);
			fixture.Update();
			fixture.Update();
			seen.push_back(fixture.Box(panel).height);
		}
		return seen;
	};
	CHECK(heights(body("width: 90px; border: 5px #fff;")) == std::vector{210.0f, 480.0f, 210.0f});
	CHECK(
	    heights(body("width: 90px; border: 5px #fff; box-sizing: border-box;")) ==
	    std::vector{210.0f, 480.0f, 210.0f});
	CHECK(heights(body("width: 90px; max-height: 300px;")) == std::vector{200.0f, 300.0f, 200.0f});
}


TEST_CASE("Panels: one its document holds by its far edges, or by both, is as large wherever it stands")
{
	const glm::vec2 middle{0.5f, 0.5f};
	{
		Fixture fixture{"body { top: auto; bottom: 10dp; height: auto; } button { height: auto; "
		                "min-height: 30dp; }"};
		const Ui::DocumentHandle panel = fixture.Open();
		const Ui::FrameBox own = fixture.Box(panel);
		CHECK(own.top + own.height == 470.0f);
		fixture.ui->PlacePanel(panel, {.at = middle, .size = {}, .hidden = false});
		fixture.Update();
		CHECK(
		    fixture.Box(panel) == Ui::FrameBox{270.0f, (480.0f - own.height) / 2, 100.0f, own.height});

		// It still grows with what it shows.
		fixture.ui->Values(fixture.mod, "gauge").SetRows("rows", 3);
		fixture.Update();
		fixture.Update();
		CHECK(fixture.Box(panel).height > own.height);
		fixture.ui->PlacePanel(panel, {});
		fixture.ui->Values(fixture.mod, "gauge").SetRows("rows", 0);
		fixture.Update();
		fixture.Update();
		CHECK(fixture.Box(panel) == own);
	}
	Fixture fixture{
	    "body { left: 40dp; right: 40dp; top: 10dp; bottom: 400dp; width: auto; height: auto; }"};
	const Ui::DocumentHandle bar = fixture.Open();
	CHECK(fixture.Box(bar) == Ui::FrameBox{45.0f, 10.0f, 555.0f, 70.0f});
	fixture.ui->PlacePanel(bar, {.at = glm::vec2{1.0f, 1.0f}, .size = {}, .hidden = false});
	fixture.Update();
	CHECK(fixture.Box(bar) == Ui::FrameBox{85.0f, 410.0f, 555.0f, 70.0f});
}


TEST_CASE("Panels: a mod's panel has no input, is no window, and is read again where it stands")
{
	Fixture fixture;
	int pressed = 0;
	fixture.ui->Values(fixture.mod, "gauge")
	    .Hear([&](const Ui::PressedEvent &) { ++pressed; }, [](const Ui::TypedEvent &) {});
	const Ui::PanelPlace corner{.at = glm::vec2{0.0f, 0.0f}, .size = {}, .hidden = false};
	const Ui::DocumentHandle panel = fixture.Open(corner);
	fixture.ui->MouseMove(20, 20, 0);
	CHECK_FALSE(fixture.ui->WantsMouse());
	fixture.ui->MouseButton(0, true, 0);
	fixture.ui->MouseButton(0, false, 0);
	CHECK(pressed == 0);
	CHECK(fixture.ui->ModDocuments().empty());
	CHECK_FALSE(fixture.ui->TakeKeyboard());

	// The same document as a window is pressed.
	fixture.ui->OpenDocument(fixture.mod, kGauge, false);
	fixture.Update();
	fixture.ui->MouseMove(560, 30, 0);
	fixture.ui->MouseButton(0, true, 0);
	fixture.ui->MouseButton(0, false, 0);
	CHECK(pressed == 1);

	fixture.scratch.Put(std::string{"mod/"} + kGauge, Document("body { width: 130dp; }"));
	CHECK(fixture.ui->ReloadChanged() == 2);
	fixture.Update();
	CHECK(fixture.Box(panel) == Ui::FrameBox{0.0f, 0.0f, 130.0f, 50.0f});
}


TEST_CASE("Panels: one the player hides stays hidden and takes no mouse, whoever shows it")
{
	Fixture fixture;
	fixture.ui->CreateDataModel("gauge").BindEvent("press", [](const Rml::VariantList &) {});
	const Ui::DocumentHandle hud = fixture.ui->LoadDocument("ui/hud.rml");
	CHECK_FALSE(fixture.ui->Panel(hud));
	fixture.ui->Show(hud);
	const Ui::PanelPlace corner{.at = glm::vec2{0.0f, 0.0f}, .size = {}, .hidden = false};
	fixture.ui->PlacePanel(hud, corner);
	fixture.Update();
	fixture.ui->MouseMove(20, 20, 0);
	CHECK(fixture.ui->WantsMouse());

	Ui::PanelPlace hidden = corner;
	hidden.hidden = true;
	fixture.ui->PlacePanel(hud, hidden);
	fixture.Update();
	fixture.ui->MouseMove(21, 20, 0);
	CHECK_FALSE(fixture.ui->WantsMouse());
	fixture.ui->Show(hud);
	CHECK_FALSE(fixture.ui->IsShown(hud));

	// Its box is still told, for where it would be.
	CHECK(fixture.Box(hud) == Ui::FrameBox{0.0f, 0.0f, 100.0f, 50.0f});

	// The player shows it again only while the game does.
	fixture.ui->Hide(hud);
	fixture.ui->PlacePanel(hud, corner);
	CHECK_FALSE(fixture.ui->IsShown(hud));
	fixture.ui->Show(hud);
	CHECK(fixture.ui->IsShown(hud));
}
