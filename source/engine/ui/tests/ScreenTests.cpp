#include <jettison/ui/UiSystem.h>

#include <jettison/input/Actions.h>
#include <jettison/jobs/IoWorker.h>
#include <jettison/render/Overlay.h>
#include <jettison/render/Screen.h>
#include <jettison/resource/ResourceManager.h>
#include <jettison/test/Scratch.h>
#include <jettison/vfs/FileSystem.h>

#include <RmlUi/Core/Context.h>
#include <RmlUi/Core/Core.h>
#include <doctest/doctest.h>

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

using namespace Jettison;

namespace
{
// A UI over the engine's assets and a mount of the case's own.
class Fixture : public Test::Scratch
{
  public:
	explicit Fixture(bool withResources = false) : Test::Scratch{"screen-tests"}
	{
		files.AddMount({"assets", JETTISON_ASSET_SOURCE_DIR, false});
		std::filesystem::create_directories(Path("base"));
		files.AddMount({"base", Path("base"), false});
		Put("base/ui/shield.rml", Shield("Shield"));
		if (withResources)
			pResources = std::make_unique<Resource::ResourceManager>(
			    files, worker, Resource::ResourceOptions{.hotReload = false});
		pUi = std::make_unique<Ui::UiSystem>(files, 640, 480, pResources.get());
		pUi->LoadFont("fonts/DroidSans.ttf");
	}


	static std::string Shield(std::string_view label)
	{
		return "<rml><head><style>body { font-family: Droid Sans; font-size: 16px; width: 100px; "
		       "height: 50px; background-color: #336699; } p { display: block; } "
		       "@media (theme: night) { body { background-color: #000033; } }</style></head>"
		       "<body data-model=\"ship\"><p id=\"label\">" +
		       std::string{label} + "</p><p id=\"value\">{{shield}}</p></body></rml>";
	}


	// What a frame's update makes of the screen's revision.
	std::uint64_t Revision(Scene::ScreenHandle screen, double seconds = 0.0)
	{
		pUi->Update(seconds);
		for (const Render::ScreenSource &source : pUi->Screens())
			if (source.screen == screen)
				return source.revision;
		throw std::logic_error("the screen is not there");
	}

	Vfs::FileSystem files;
	Jobs::IoWorker worker;
	std::unique_ptr<Resource::ResourceManager> pResources;
	std::unique_ptr<Ui::UiSystem> pUi;
};
} // namespace


TEST_CASE("Screens: each shows its own documents by its own models, apart from the frame's UI")
{
	Fixture fixture;
	Ui::UiSystem &ui = *fixture.pUi;
	const Scene::ScreenHandle left = ui.CreateScreen(256, 128);
	const Scene::ScreenHandle right = ui.CreateScreen(320, 160);
	int leftShield = 40;
	int rightShield = 70;
	Ui::DataModel &leftModel = ui.CreateDataModel("ship", left);
	leftModel.Bind("shield", &leftShield);
	ui.CreateDataModel("ship", right).Bind("shield", &rightShield);
	CHECK_THROWS_AS((void)ui.CreateDataModel("ship", right), std::logic_error);
	const Ui::DocumentHandle onLeft = ui.LoadDocument("ui/shield.rml", left);
	const Ui::DocumentHandle onRight = ui.LoadDocument("ui/shield.rml", right);
	ui.Show(onLeft);
	ui.Show(onRight);
	const std::uint64_t leftDrawn = fixture.Revision(left);
	const std::uint64_t rightDrawn = fixture.Revision(right);
	CHECK(ui.ElementText(onLeft, "value") == "40");
	CHECK(ui.ElementText(onRight, "value") == "70");

	const std::vector<Render::ScreenSource> screens = ui.Screens();
	REQUIRE(screens.size() == 2);
	CHECK(screens[0].width == 256);
	CHECK(screens[1].height == 160);
	CHECK_FALSE(screens[0].overlay->Draws().empty());
	CHECK_FALSE(screens[1].overlay->Draws().empty());
	CHECK(ui.Overlay().Draws().empty());

	leftShield = 39;
	leftModel.Changed("shield");
	CHECK(fixture.Revision(left) == leftDrawn + 1);
	CHECK(ui.ElementText(onLeft, "value") == "39");
	CHECK(fixture.Revision(right) == rightDrawn);

	ui.Hide(onLeft);
	CHECK(fixture.Revision(left) == leftDrawn + 2);
	CHECK(ui.Screens()[0].overlay->Draws().empty());
	CHECK(ui.Problems() == 0);
}


TEST_CASE("Screens: one at rest is not laid out, and one laid out the same is not drawn again")
{
	Fixture fixture;
	Ui::UiSystem &ui = *fixture.pUi;
	const Scene::ScreenHandle screen = ui.CreateScreen(256, 128);
	int shield = 40;
	Ui::DataModel &model = ui.CreateDataModel("ship", screen);
	model.Bind("shield", &shield);
	ui.Show(ui.LoadDocument("ui/shield.rml", screen));
	const std::uint64_t drawn = fixture.Revision(screen);

	// An update forgets when the next was asked for, so what is asked for here stays while there is
	// none.
	Rml::Context *pContext = Rml::GetContext("screen 0");
	REQUIRE(pContext != nullptr);
	constexpr double kAsked = 1000.0;
	pContext->RequestNextUpdate(kAsked);
	for (int frame = 1; frame <= 3; ++frame)
		CHECK(fixture.Revision(screen, frame) == drawn);
	CHECK(pContext->GetNextUpdateDelay() == kAsked);

	model.Changed("shield");
	CHECK(fixture.Revision(screen, 4.0) == drawn);
	CHECK(pContext->GetNextUpdateDelay() > kAsked);
	CHECK(ui.Problems() == 0);
}


TEST_CASE("Screens: an animation is laid out each frame until it is over")
{
	Fixture fixture;
	Ui::UiSystem &ui = *fixture.pUi;
	fixture.Put(
	    "base/ui/sweep.rml",
	    "<rml><head><style>@keyframes grow { from { width: 10px; } to { width: 90px; } } "
	    "#bar { display: block; height: 10px; width: 10px; background-color: #336699; "
	    "animation: 1s grow; }</style></head><body><div id=\"bar\"/></body></rml>");
	const Scene::ScreenHandle screen = ui.CreateScreen(256, 128);
	ui.Show(ui.LoadDocument("ui/sweep.rml", screen));
	std::uint64_t last = fixture.Revision(screen);

	// RmlUi moves an animation on by a tenth of a second a frame at most.
	constexpr double kFrame = 0.1;
	for (int frame = 1; frame <= 8; ++frame)
	{
		const std::uint64_t now = fixture.Revision(screen, frame * kFrame);
		CHECK(now == last + 1);
		last = now;
	}
	for (int frame = 9; frame <= 12; ++frame)
		last = fixture.Revision(screen, frame * kFrame);
	CHECK(fixture.Revision(screen, 13 * kFrame) == last);
	CHECK(fixture.Revision(screen, 14 * kFrame) == last);
}


TEST_CASE("Screens: the language, the theme, an input's name and a file read again reach a screen")
{
	Fixture fixture;
	Ui::UiSystem &ui = *fixture.pUi;
	fixture.Put("base/strings/en/panel.yaml", "version: 1\npanel:\n  shield: Shield\n");
	fixture.Put("base/strings/fr/panel.yaml", "version: 1\npanel:\n  shield: Bouclier\n");
	fixture.Put(
	    "base/ui/shield.rml",
	    Fixture::Shield("[[panel.shield]] <key id=\"key\" action=\"helm.dock\"/>"));
	Input::InputSystem input;
	const Input::ActionId dock = input.DefineAction("dock", Input::ActionType::Button);
	input.DefineContext("helm");
	input.Bind("helm", dock, {Input::Keys::Character('g')});
	ui.SetInput(input);
	ui.SetLanguage("en");
	ui.SetTheme("day");
	const Scene::ScreenHandle screen = ui.CreateScreen(256, 128);
	int shield = 40;
	ui.CreateDataModel("ship", screen).Bind("shield", &shield);
	const Ui::DocumentHandle document = ui.LoadDocument("ui/shield.rml", screen);
	ui.Show(document);
	std::uint64_t last = fixture.Revision(screen);
	CHECK(ui.ElementText(document, "label").starts_with("Shield"));
	CHECK(ui.ElementText(document, "key") == "G");
	const auto redrawn = [&]
	{
		const std::uint64_t now = fixture.Revision(screen);
		const bool changed = now == last + 1;
		last = now;
		return changed && fixture.Revision(screen) == now;
	};

	ui.SetLanguage("fr");
	CHECK(redrawn());
	CHECK(ui.ElementText(document, "label").starts_with("Bouclier"));
	CHECK(ui.IsShown(document));

	ui.SetTheme("night");
	CHECK(redrawn());

	input.Rebind("helm", dock, {{Input::Keys::Character('h')}});
	CHECK(redrawn());
	CHECK(ui.ElementText(document, "key") == "H");

	fixture.Put("base/ui/shield.rml", Fixture::Shield("Hull and shield"));
	CHECK(ui.ReloadChanged() == 1);
	CHECK(redrawn());
	CHECK(ui.ElementText(document, "label") == "Hull and shield");
	CHECK(ui.ElementText(document, "value") == "40");

	// A screen made under a theme has it.
	const Scene::ScreenHandle later = ui.CreateScreen(256, 128);
	ui.CreateDataModel("ship", later).Bind("shield", &shield);
	ui.Show(ui.LoadDocument("ui/shield.rml", later));
	ui.Update(0.0);
	const std::vector<Render::ScreenSource> screens = ui.Screens();
	REQUIRE(screens.size() == 2);
	CHECK(screens[0].overlay->Vertices() == screens[1].overlay->Vertices());
	CHECK(ui.Problems() == 0);
}


TEST_CASE("Screens: an image that arrives after the first draw is drawn once it is there")
{
	Fixture fixture{true};
	Ui::UiSystem &ui = *fixture.pUi;
	fixture.Put("base/ui/wide.ppm", "P6\n4 2\n255\n" + std::string(24, '\x80'));
	fixture.Put(
	    "base/ui/gallery.rml", "<rml><head><style>img { display: block; width: 64px; height: 32px; }"
	                           "</style></head><body><img src=\"wide.ppm\"/></body></rml>");
	const Scene::ScreenHandle screen = ui.CreateScreen(256, 128);
	ui.Show(ui.LoadDocument("ui/gallery.rml", screen));
	const std::uint64_t blank = fixture.Revision(screen);
	CHECK(fixture.pResources->Loading() == 1);
	CHECK(fixture.Revision(screen) == blank);
	fixture.worker.WaitIdle();
	fixture.pResources->Update();
	CHECK(fixture.Revision(screen) == blank + 1);
	REQUIRE(ui.Screens()[0].overlay->Draws().size() == 1);
	CHECK(ui.Screens()[0].overlay->Draws()[0].texture != Render::kNoOverlayTexture);
	CHECK(fixture.Revision(screen) == blank + 1);
}


// RmlUi keeps box shadows by their look and decorators by their stylesheet, across contexts, so what
// one context's drawing made was handed to another's (source/external/patches).
TEST_CASE("Screens: one document on two screens and the frame draws the same on each")
{
	Fixture fixture{true};
	Ui::UiSystem &ui = *fixture.pUi;
	fixture.Put("base/ui/wide.ppm", "P6\n4 2\n255\n" + std::string(24, '\x80'));
	fixture.Put(
	    "base/ui/panel.rcss",
	    "body { width: 100px; height: 60px; } div { display: block; width: 40px; height: 20px; } "
	    "#lit { background-color: #336699; box-shadow: #f09020 0px 0px 8px 2px; } "
	    "#pictured { decorator: image(wide.ppm); }");
	fixture.Put(
	    "base/ui/panel.rml", "<rml><head><link type=\"text/rcss\" href=\"panel.rcss\"/></head><body>"
	                         "<div id=\"lit\"/><div id=\"pictured\"/></body></rml>");
	const Scene::ScreenHandle first = ui.CreateScreen(640, 480);
	const Scene::ScreenHandle second = ui.CreateScreen(640, 480);
	ui.Show(ui.LoadDocument("ui/panel.rml"));
	ui.Show(ui.LoadDocument("ui/panel.rml", first));
	ui.Show(ui.LoadDocument("ui/panel.rml", second));
	for (int frame = 0; frame < 3; ++frame)
	{
		ui.Update(0.0);
		const std::vector<Render::ScreenSource> screens = ui.Screens();
		REQUIRE(screens.size() == 2);
		CHECK_FALSE(ui.Overlay().Draws().empty());
		CHECK(screens[0].overlay->DrawList() == ui.Overlay().DrawList());
		CHECK(screens[1].overlay->DrawList() == ui.Overlay().DrawList());
		fixture.worker.WaitIdle();
		fixture.pResources->Update();
	}
	CHECK(ui.Problems() == 0);
}


TEST_CASE("Screens: one destroyed takes its documents and models, and its handle never names the next")
{
	Fixture fixture;
	Ui::UiSystem &ui = *fixture.pUi;
	fixture.Put("base/ui/frame.rml", "<rml><body></body></rml>");
	const Ui::DocumentHandle onFrame = ui.LoadDocument("ui/frame.rml");
	const Scene::ScreenHandle first = ui.CreateScreen(256, 128);
	int shield = 40;
	ui.CreateDataModel("ship", first).Bind("shield", &shield);
	const Ui::DocumentHandle document = ui.LoadDocument("ui/shield.rml", first);
	ui.Show(document);
	ui.Update(0.0);
	CHECK(ui.OpenDocuments() == 2);
	ui.DestroyScreen(first);
	ui.DestroyScreen(first);
	ui.DestroyScreen({});
	CHECK(ui.Screens().empty());
	CHECK(ui.OpenDocuments() == 1);
	CHECK_FALSE(ui.IsShown(document));
	CHECK_THROWS_AS((void)ui.LoadDocument("ui/shield.rml", first), std::logic_error);
	CHECK_THROWS_AS((void)ui.CreateDataModel("ship", first), std::logic_error);

	// The same slot, so the fonts' textures it has are drawn again, under another handle.
	const Scene::ScreenHandle second = ui.CreateScreen(128, 64);
	CHECK(second.index == first.index);
	CHECK_FALSE(second == first);
	shield = 12;
	ui.CreateDataModel("ship", second).Bind("shield", &shield);
	const Ui::DocumentHandle again = ui.LoadDocument("ui/shield.rml", second);
	ui.Show(again);
	ui.Update(0.0);
	REQUIRE(ui.Screens().size() == 1);
	CHECK(ui.Screens()[0].screen == second);
	CHECK(ui.Screens()[0].width == 128);
	CHECK(ui.ElementText(again, "value") == "12");
	for (const Render::OverlayDraw &draw : ui.Screens()[0].overlay->Draws())
		if (draw.texture != Render::kNoOverlayTexture)
			CHECK(ui.Screens()[0].overlay->FindTexture(draw.texture) != nullptr);
	CHECK_FALSE(ui.IsShown(onFrame));
	CHECK(ui.Problems() == 0);
}


TEST_CASE("Screens: a size or a count past the bounds is refused, saying which")
{
	Fixture fixture;
	Ui::UiSystem &ui = *fixture.pUi;
	constexpr int kMaxSide = static_cast<int>(Render::kMaxScreenSize);
	CHECK_THROWS_WITH_AS(
	    (void)ui.CreateScreen(0, 10),
	    "UiSystem: a screen of 0 x 10 pixels has a side that is not 1 to 3840", std::invalid_argument);
	CHECK_THROWS_AS((void)ui.CreateScreen(10, kMaxSide + 1), std::invalid_argument);
	for (std::size_t index = 0; index < Render::kMaxScreens; ++index)
		(void)ui.CreateScreen(1, kMaxSide);
	CHECK_THROWS_WITH_AS(
	    (void)ui.CreateScreen(1, 1), "UiSystem: there are 16 screens already, the most there can be",
	    std::runtime_error);
}


TEST_CASE("Screens: an image of the frame's UI shows the screen of its name, whichever that is")
{
	Fixture fixture;
	Ui::UiSystem &ui = *fixture.pUi;
	fixture.Put(
	    "base/ui/panel.rml",
	    "<rml><head><style>body { width: 200px; height: 200px; } img { display: block; }</style></head>"
	    "<body><img id=\"item\" src=\"screen:item\"/></body></rml>");
	const auto shown = [&]
	{
		ui.Update(0.0);
		std::vector<Scene::ScreenHandle> screens;
		for (const Render::OverlayDraw &draw : ui.Overlay().Draws())
			if (const Render::OverlayTexture *pTexture = ui.Overlay().FindTexture(draw.texture))
				screens.push_back(pTexture->screen);
		return screens;
	};

	// Named before the document is open, it has the screen's size.
	const auto width = [&ui]
	{
		float right = 0.0f;
		for (const Render::OverlayVertex &vertex : ui.Overlay().Vertices())
			right = std::max(right, vertex.position.x);
		return right;
	};
	const Scene::ScreenHandle first = ui.CreateScreen(96, 64);
	ui.NameScreen("item", first);
	ui.Show(ui.LoadDocument("ui/panel.rml"));
	CHECK(shown() == std::vector{first});
	CHECK(width() == doctest::Approx(96.0f));

	// Another of the name takes its place in the open document, and none leaves it empty.
	const Scene::ScreenHandle second = ui.CreateScreen(128, 64);
	ui.NameScreen("item", second);
	CHECK(shown() == std::vector{second});
	CHECK(width() == doctest::Approx(128.0f));
	ui.NameScreen("item", {});
	CHECK(shown().empty());
	ui.DestroyScreen(first);
	CHECK_THROWS_AS(ui.NameScreen("item", first), std::logic_error);
}
