#include <jettison/ui/UiSystem.h>
#include <jettison/ui/ValueModel.h>

#include <jettison/render/Overlay.h>
#include <jettison/test/Checks.h>
#include <jettison/test/LogCapture.h>
#include <jettison/test/Scratch.h>
#include <jettison/vfs/FileSystem.h>

#include <RmlUi/Core/Context.h>
#include <RmlUi/Core/ElementDocument.h>
#include <doctest/doctest.h>

#include <algorithm>
#include <array>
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
constexpr int kWidth = 640;
constexpr int kHeight = 480;

// The mounts of the fixture's file system, in order.
enum Mount : std::size_t
{
	kAssets,
	kBase,
	kCopper,
	kTin,
	kUser,
};

const std::string kStyle =
    "body { font-family: Droid Sans; font-size: 16px; width: 300px; height: 200px; }"
    "div, p, tr { display: block; height: 20px; } input { width: 100px; height: 20px; }"
    "button { tab-index: auto; width: 60px; height: 20px; }";


std::string Document(std::string_view body, std::string_view head = {}, std::string_view style = {})
{
	return std::format("<rml><head><style>{}{}</style>{}</head>{}</rml>", kStyle, style, head, body);
}

// A UI with two mods over a game, and a place for each to write its files.
struct Fixture
{
	Test::Scratch scratch{"mod-ui-tests"};
	Vfs::FileSystem files;
	Test::LogCapture log;
	std::optional<Ui::UiSystem> ui;
	Ui::ModHandle copper;
	Ui::ModHandle tin;


	Fixture()
	{
		files.AddMount({"assets", JETTISON_ASSET_SOURCE_DIR, false});
		for (const char *mount : {"base", "copper", "tin", "user"})
		{
			std::filesystem::create_directories(scratch.Path(mount));
			files.AddMount({mount, scratch.Path(mount), false});
		}
		ui.emplace(files, kWidth, kHeight);
		ui->LoadFont("fonts/DroidSans.ttf");
		copper = ui->AddMod({"copper", kCopper, {kAssets, kBase}});
		tin = ui->AddMod({"tin", kTin, {kAssets, kBase}});
	}


	Ui::ValueModel &Values(Ui::ModHandle mod, std::string_view name)
	{
		Ui::ValueModel &values = ui->Values(mod, name);
		values.SetLimits({.names = 8, .rows = 256, .textBytes = 4096});
		return values;
	}


	void Update()
	{
		ui->Update(m_time += 0.02);
	}


	void Tap(Rml::Input::KeyIdentifier key, int modifiers = 0)
	{
		ui->Key(key, true, modifiers);
		ui->Key(key, false, modifiers);
	}


	void Type(std::string_view text)
	{
		for (const char character : text)
			ui->Text(static_cast<char32_t>(character));
		Update();
	}


	void Click(int x, int y)
	{
		ui->MouseMove(x, y, 0);
		ui->MouseButton(0, true, 0);
		ui->MouseButton(0, false, 0);
	}


  private:
	double m_time{0.0};
};
} // namespace


TEST_CASE("Mod UI: a mod's template takes the place of no template of the game's")
{
	Fixture fixture;
	const auto window = [](std::string_view whose)
	{
		return std::format(
		    "<template name=\"window\" content=\"in\"><head></head><body><p id=\"whose\">{}</p>"
		    "<div id=\"in\"/></body></template>",
		    whose);
	};
	const std::string document = "<rml><head><link type=\"text/template\" href=\"window.rml\"/></head>"
	                             "<body template=\"window\"><p>x</p></body></rml>";
	fixture.scratch.Put("base/ui/window.rml", window("the game"));
	fixture.scratch.Put("base/ui/a.rml", document);
	fixture.scratch.Put("copper/mine/window.rml", window("a mod"));
	fixture.scratch.Put("copper/mine/a.rml", document);
	Ui::UiSystem &ui = *fixture.ui;
	const Ui::DocumentHandle before = ui.LoadDocument("ui/a.rml");
	CHECK(ui.ElementText(before, "whose") == "the game");

	// RmlUi has one table of templates for every context.
	ui.OpenDocument(fixture.copper, "mine/a.rml", false);
	CHECK(fixture.log.Contains(
	    "'@copper/mine/window.rml' is refused to the mod 'copper': it has a template"));
	CHECK(ui.ElementText(ui.LoadDocument("ui/a.rml"), "whose") == "the game");

	// However its tag is written.
	fixture.scratch.Put("copper/mine/inside.rml", "< TEMPLATE name=\"window\"></TEMPLATE>");
	CHECK_THROWS(ui.OpenDocument(fixture.copper, "mine/inside.rml", false));
	CHECK(ui.ElementText(ui.LoadDocument("ui/a.rml"), "whose") == "the game");
}


TEST_CASE("Mod UI: a mod's documents see its own data model alone, and one name is not another's")
{
	Fixture fixture;
	Ui::UiSystem &ui = *fixture.ui;
	std::string secret = "the game's";
	ui.CreateDataModel("market").Bind("secret", &secret);
	fixture.Values(fixture.copper, "bids").SetText("title", 0, "copper's");
	fixture.Values(fixture.tin, "bids").SetText("title", 0, "tin's");
	for (const char *mod : {"copper", "tin"})
	{
		fixture.scratch.Put(
		    std::format("{}/ui/bids.rml", mod),
		    Document(
		        "<body data-model=\"bids\"><p id=\"title\">{{title}}</p><p id=\"none\">{{unset}}</p>"
		        "</body>"));
		fixture.scratch.Put(
		    std::format("{}/ui/market.rml", mod),
		    Document("<body data-model=\"market\"><p id=\"secret\">{{secret}}</p></body>"));
	}
	const Ui::DocumentHandle copper = ui.OpenDocument(fixture.copper, "ui/bids.rml", false);
	const Ui::DocumentHandle tin = ui.OpenDocument(fixture.tin, "ui/bids.rml", false);
	const Ui::DocumentHandle peeks = ui.OpenDocument(fixture.tin, "ui/market.rml", false);
	fixture.Update();
	CHECK(ui.ElementText(copper, "title") == "copper's");
	CHECK(ui.ElementText(copper, "none").empty());
	CHECK(ui.ElementText(tin, "title") == "tin's");
	CHECK_FALSE(Test::Contains(ui.ElementText(peeks, "secret"), "the game's"));

	// The game loads a document of the mod's in its own place as it did, which reads the game's.
	CHECK(
	    ui.ShownDocuments() ==
	    std::vector<std::string>{"@copper/ui/bids.rml", "@tin/ui/bids.rml", "@tin/ui/market.rml"});
}


TEST_CASE("Mod UI: a mod reads its own files over the game's, and no other mod's nor the player's")
{
	Fixture fixture;
	Ui::UiSystem &ui = *fixture.ui;
	const auto width = [](int pixels) { return std::format("#a {{ width: {}px; }}", pixels); };
	fixture.scratch.Put("base/ui/shared.rcss", width(11));
	fixture.scratch.Put("base/ui/game.rcss", width(12));
	fixture.scratch.Put("copper/ui/game.rcss", width(13));
	fixture.scratch.Put("tin/ui/game.rcss", width(14));
	fixture.scratch.Put("tin/ui/tin.rcss", width(15));
	fixture.scratch.Put("tin/ui/shared.patch.rcss", width(16));
	fixture.scratch.Put("user/ui/user.rcss", width(17));
	const auto widthWith = [&](std::string_view href)
	{
		fixture.scratch.Put(
		    "copper/ui/a.rml",
		    Document(
		        "<body><div id=\"a\" style=\"height: 5px; background-color: #fff;\"/></body>",
		        std::format("<link type=\"text/rcss\" href=\"{}\"/>", href),
		        "body { width: auto; height: auto; pointer-events: none; }"
		        "#a { pointer-events: auto; width: 1px; }"));
		const Ui::DocumentHandle document = ui.OpenDocument(fixture.copper, "ui/a.rml", false);
		fixture.Update();
		const std::optional<Ui::FrameBox> bounds = ui.Bounds(document);
		ui.Close(document);
		fixture.Update();
		return bounds ? static_cast<int>(bounds->width) : 0;
	};
	CHECK(widthWith("shared.rcss") == 11);
	CHECK(widthWith("game.rcss") == 13);
	CHECK(widthWith("/ui/game.rcss") == 13);
	CHECK(widthWith("tin.rcss") == 1);
	CHECK(widthWith("user.rcss") == 1);
	CHECK(widthWith("/@tin/ui/tin.rcss") == 1);
	CHECK(widthWith("../@tin/ui/tin.rcss") == 1);
	CHECK(widthWith("../../tin/ui/tin.rcss") == 1);
	CHECK(widthWith("base.yaml") == 1);
	CHECK(fixture.log.Contains("reads documents and stylesheets alone"));

	// Another mod's document is not there to open, nor the player's.
	fixture.scratch.Put("tin/ui/own.rml", Document("<body/>"));
	fixture.scratch.Put("user/ui/saved.rml", Document("<body/>"));
	for (const char *path : {"ui/own.rml", "ui/saved.rml", "../tin/ui/own.rml", "@tin/ui/own.rml", ""})
		CHECK_THROWS_AS(ui.OpenDocument(fixture.copper, path, false), std::runtime_error);
	CHECK(ui.OpenDocuments() == 0);
}


TEST_CASE("Mod UI: a picture is one of the mod's files, and never a screen of the game's")
{
	Fixture fixture;
	Ui::UiSystem &ui = *fixture.ui;
	ui.NameScreen("map", ui.CreateScreen(32, 32));
	const std::string picture = "P6\n4 4\n255\n" + std::string(48, '\x7f');
	fixture.scratch.Put("copper/ui/own.ppm", picture);
	fixture.scratch.Put("tin/ui/tin.ppm", picture);
	const auto draws = [&](std::string_view source)
	{
		fixture.scratch.Put(
		    "copper/ui/a.rml",
		    Document(
		        std::format(
		            "<body><img src=\"{}\" style=\"width: 8px; height: 8px;\"/></body>", source)));
		const Ui::DocumentHandle document = ui.OpenDocument(fixture.copper, "ui/a.rml", false);
		fixture.Update();
		std::size_t textured = 0;
		for (const Render::OverlayDraw &draw : ui.Overlay().Draws())
			textured += draw.texture != Render::kNoOverlayTexture ? 1 : 0;
		ui.Close(document);
		fixture.Update();
		return textured != 0;
	};
	CHECK(draws("own.ppm"));
	CHECK_FALSE(draws("tin.ppm"));
	CHECK_FALSE(draws("screen:map"));
	CHECK_FALSE(draws("?text://ff"));
}


TEST_CASE("Mod UI: markup is not made of a value, nor a document of more elements than a mod's may be")
{
	Fixture fixture;
	Ui::UiSystem &ui = *fixture.ui;
	Ui::ValueModel &values = fixture.Values(fixture.copper, "bids");
	values.SetText(
	    "markup", 0, "<head><link type='text/rcss' href='late.rcss'/></head><b id='made'>x</b>");
	fixture.scratch.Put(
	    "copper/ui/a.rml",
	    Document("<body data-model=\"bids\"><div id=\"r\" data-rml=\"markup\"/></body>"));
	const Ui::DocumentHandle document = ui.OpenDocument(fixture.copper, "ui/a.rml", false);
	fixture.Update();
	CHECK(ui.ElementText(document, "r").empty());
	CHECK(fixture.log.Contains("data-rml is refused to the mod 'copper'"));

	// A list in a list in a list: 256 rows each.
	values.SetRows("rows", 1);
	fixture.scratch.Put(
	    "copper/ui/b.rml",
	    Document(
	        "<body data-model=\"bids\"><div data-for=\"a : rows\"><div data-for=\"b : rows\">"
	        "<div data-for=\"c : rows\"><p>x</p></div></div></div></body>"));
	const Ui::DocumentHandle nested = ui.OpenDocument(fixture.copper, "ui/b.rml", true);
	fixture.Update();
	REQUIRE(ui.IsOpen(nested));
	values.SetRows("rows", 256);
	for (int frame = 0; frame < 4 && ui.IsOpen(nested); ++frame)
		fixture.Update();
	CHECK_FALSE(ui.IsOpen(nested));
	CHECK_FALSE(ui.IsOpen(document));
	CHECK_FALSE(ui.ModHasKeyboard());
	CHECK(
	    fixture.log.Contains("The mod 'copper' made more than 20000 elements at once, and is closed"));

	// Nor is it opened again with them, and the other mod is as it was.
	CHECK_THROWS_AS(ui.OpenDocument(fixture.copper, "ui/b.rml", true), std::runtime_error);
	CHECK(ui.OpenDocuments() == 0);
	fixture.scratch.Put("tin/ui/a.rml", Document("<body/>"));
	CHECK(ui.IsOpen(ui.OpenDocument(fixture.tin, "ui/a.rml", false)));
}


TEST_CASE("Mod UI: a value is refused, saying why, for a name, a row or a size it cannot have")
{
	Fixture fixture;
	Ui::ValueModel &values = fixture.Values(fixture.copper, "bids");
	const auto refused = [&](std::string_view name, std::uint32_t row = 0, std::string_view text = "x")
	{ return Test::Refusal<std::invalid_argument>([&] { values.SetText(name, row, text); }); };
	for (const char *name :
	     {"", "1st", "a b", "a.b.c", "it", "bids.size", "press", "bids.", ".who", "a:b"})
	{
		CAPTURE(name);
		CHECK(Test::Contains(refused(name), "cannot be a name"));
	}
	CHECK(refused("bids.who") == "there is no row 0 in 'bids', which has 0");
	values.SetRows("bids", 2);
	CHECK(refused("bids.who", 1).empty());
	CHECK(refused("bids.who", 2) == "there is no row 2 in 'bids', which has 2");
	CHECK(refused("bids") == "'bids' is a list, and not a value");
	CHECK(refused("title").empty());
	CHECK(
	    Test::Refusal<std::invalid_argument>([&] { values.SetRows("title", 1); }) ==
	    "'title' is a value, and not a list");
	CHECK(
	    Test::Refusal<std::invalid_argument>([&] { values.SetRows("bids", 257); }) ==
	    "'bids' would have 257 rows, past the 256 a list may have");

	// The bytes are of all the text at once, less what is replaced or has gone with its row.
	CHECK(
	    refused("title", 0, std::string(4096, 'x')) ==
	    "'title' would make 4097 bytes of text, past the 4096 there may be");
	values.SetRows("bids", 1);
	CHECK(refused("title", 0, std::string(4096, 'x')).empty());
	values.Clear();
	CHECK(refused("title", 0, std::string(4096, 'y')).empty());

	for (int name = 0; name < 7; ++name)
		values.SetNumber(std::format("n{}", name), 0, name);
	CHECK(refused("one_more") == "'one_more' would be a name past the 8 there may be");
}


TEST_CASE("Mod UI: a press and a typed value are heard with what they are of, and by whom")
{
	Fixture fixture;
	Ui::UiSystem &ui = *fixture.ui;
	Ui::ValueModel &values = fixture.Values(fixture.copper, "bids");
	std::vector<Ui::PressedEvent> pressed;
	std::vector<Ui::TypedEvent> typed;
	values.Hear(
	    [&](Ui::PressedEvent event) { pressed.push_back(std::move(event)); },
	    [&](Ui::TypedEvent event) { typed.push_back(std::move(event)); });
	values.SetText("filter", 0, "");
	values.SetFlag("mine", 0, false);
	values.SetRows("bids", 2);
	values.SetText("bids.who", 1, "Anna");
	values.SetNumber("bids.offer", 1, 12.5);
	fixture.scratch.Put(
	    "copper/ui/bids.rml",
	    Document(
	        "<body data-model=\"bids\" data-event-show=\"press('shown')\">"
	        "<input id=\"filter\" type=\"text\" autofocus data-value=\"filter\"/>"
	        "<input id=\"mine\" type=\"checkbox\" data-checked=\"mine\"/>"
	        "<p data-for=\"row, i : bids\"><button data-attr-id=\"'bid-' + i\" "
	        "data-event-click=\"press('bid', row.who, row.offer, '7')\">{{row.who}}</button></p>"
	        "<button id=\"many\" data-event-click=\"press('x', 1, 2, 3, 4, 5, 6, 7, 8, 9)\">x</button>"
	        "</body>"));
	const Ui::DocumentHandle document = ui.OpenDocument(fixture.copper, "ui/bids.rml", true);
	fixture.Update();
	fixture.Update();

	// The document's own doing is not the player's.
	for (const Ui::PressedEvent &event : pressed)
		CHECK_FALSE(event.byPlayer);
	pressed.clear();
	REQUIRE(ui.Click(document, "bid-1"));
	REQUIRE(pressed.size() == 1);
	CHECK(pressed[0].document == "ui/bids.rml");
	CHECK(pressed[0].name == "bid");
	CHECK(pressed[0].byPlayer);
	REQUIRE(pressed[0].arguments.size() == 3);
	CHECK(pressed[0].arguments[0].text == "Anna");
	CHECK(pressed[0].arguments[0].number == 0.0);
	CHECK(pressed[0].arguments[1].text == "12.5");
	CHECK(pressed[0].arguments[1].number == 12.5);
	CHECK(pressed[0].arguments[2].number == 7.0);
	ui.Click(document, "many");
	CHECK(pressed.size() == 1);
	CHECK(fixture.log.Contains("press of 'bids' has 10 values"));

	fixture.Type("21");
	REQUIRE(typed.size() == 2);
	CHECK(typed[1].name == "filter");
	CHECK(typed[1].text == "21");
	CHECK(typed[1].number == 21.0);
	ui.Click(document, "mine");
	fixture.Update();
	REQUIRE(typed.size() == 3);
	CHECK(typed[2].name == "mine");
	CHECK(typed[2].flag);

	// By a program's name for it too, as it presses the game's.
	ui.Press("@copper/ui/bids.rml", "bid-0");
	CHECK(pressed.size() == 2);

	// What was cleared is not the script's to hear of.
	values.Clear();
	fixture.Type("3");
	CHECK(typed.size() == 3);
}


TEST_CASE("Mod UI: a window that takes the keyboard is typed in at once, as its rows change under it")
{
	Fixture fixture;
	Ui::UiSystem &ui = *fixture.ui;
	Ui::ValueModel &values = fixture.Values(fixture.copper, "bids");
	const std::array<std::string, 4> goods{"copper", "cobalt", "corn", "tin"};
	std::string filter;
	const auto fill = [&]
	{
		std::vector<std::string> shown;
		for (const std::string &good : goods)
			if (good.starts_with(filter))
				shown.push_back(good);
		values.SetRows("goods", static_cast<std::uint32_t>(shown.size()));
		for (std::uint32_t row = 0; row < shown.size(); ++row)
			values.SetText("goods.name", row, shown[row]);
	};
	std::string chosen;
	values.Hear(
	    [&](Ui::PressedEvent event) { chosen = event.arguments.at(0).text; },
	    [&](Ui::TypedEvent event) { filter = event.text; });
	values.SetText("filter", 0, "");
	fill();
	fixture.scratch.Put(
	    "copper/ui/goods.rml",
	    Document(
	        "<body data-model=\"bids\"><button id=\"first\">x</button><div>"
	        "<input id=\"filter\" type=\"text\" autofocus data-value=\"filter\"/></div>"
	        "<p data-for=\"row, i : goods\"><button data-attr-id=\"'good-' + i\" "
	        "data-event-click=\"press('choose', row.name)\">{{row.name}}</button></p></body>"));
	const std::uint64_t passes = ui.KeyboardPasses();
	const Ui::DocumentHandle document = ui.OpenDocument(fixture.copper, "ui/goods.rml", true);
	CHECK(ui.ModHasKeyboard());
	CHECK(ui.WantsKeyboard());
	CHECK(ui.KeyboardPasses() == passes + 1);
	fixture.Update();
	const auto rows = [&]
	{
		std::vector<std::string> shown;
		for (int row = 0; row < 4; ++row)
			if (const std::string text = ui.ElementText(document, std::format("good-{}", row));
			    !text.empty())
				shown.push_back(text);
		return shown;
	};
	CHECK(rows().size() == 4);
	const std::array<std::vector<std::string>, 3> expected{
	    {{"copper", "cobalt", "corn"}, {"copper", "cobalt", "corn"}, {"copper"}}};
	std::size_t letter = 0;
	for (const char typed : std::string{"cop"})
	{
		fixture.Type(std::string{typed});
		fill();
		fixture.Update();
		CHECK(ui.WantsKeyboard());
		CHECK(rows() == expected.at(letter++));
	}

	// The cursor is where it was left, among what is typed.
	fixture.Tap(Rml::Input::KI_BACK);
	fixture.Tap(Rml::Input::KI_LEFT);
	fixture.Update();
	fill();
	fixture.Update();
	fixture.Type("x");
	CHECK(filter == "cxo");
	fixture.Tap(Rml::Input::KI_BACK);
	fixture.Update();
	fill();
	fixture.Update();

	// Down from the field to the rows, and Enter presses one; Tab goes there too, and back.
	fixture.Tap(Rml::Input::KI_DOWN);
	CHECK_FALSE(ui.WantsKeyboard());
	fixture.Tap(Rml::Input::KI_DOWN);
	fixture.Tap(Rml::Input::KI_RETURN);
	CHECK(chosen == "cobalt");
	fixture.Tap(Rml::Input::KI_UP);
	fixture.Tap(Rml::Input::KI_UP);
	CHECK(ui.WantsKeyboard());
	fixture.Tap(Rml::Input::KI_TAB);
	fixture.Tap(Rml::Input::KI_RETURN);
	CHECK(chosen == "copper");
	fixture.Tap(Rml::Input::KI_TAB, Rml::Input::KM_SHIFT);
	CHECK(ui.WantsKeyboard());
}


TEST_CASE("Mod UI: a window that opens by itself waits, and the keyboard passes to it and back")
{
	Fixture fixture;
	Ui::UiSystem &ui = *fixture.ui;
	fixture.Values(fixture.copper, "bids").SetText("word", 0, "");
	fixture.Values(fixture.tin, "bids").SetText("word", 0, "");
	const auto at = [](int left)
	{
		return Document(
		    "<body data-model=\"bids\"><input id=\"word\" type=\"text\" autofocus "
		    "data-value=\"word\"/></body>",
		    {},
		    std::format("body {{ position: absolute; left: {}px; top: 0px; width: 200px; }}", left));
	};
	fixture.scratch.Put("copper/ui/a.rml", at(0));
	fixture.scratch.Put("tin/ui/a.rml", at(300));
	fixture.scratch.Put(
	    "base/ui/game.rml", Document(
	                            "<body><input id=\"field\" type=\"text\" autofocus/></body>", {},
	                            "body { position: absolute; left: 0px; top: 300px; height: 100px; }"));
	CHECK_FALSE(ui.TakeKeyboard());

	const Ui::DocumentHandle copper = ui.OpenDocument(fixture.copper, "ui/a.rml", false);
	const Ui::DocumentHandle tin = ui.OpenDocument(fixture.tin, "ui/a.rml", false);
	fixture.Update();
	CHECK_FALSE(ui.ModHasKeyboard());
	CHECK_FALSE(ui.WantsKeyboard());
	CHECK(ui.ModDocuments() == std::vector{tin, copper});

	CHECK(ui.TakeKeyboard());
	CHECK(ui.WantsKeyboard());
	fixture.Type("tin");
	CHECK(ui.Elements("@tin/ui/a.rml").front().value == "tin");
	CHECK(ui.Elements("@copper/ui/a.rml").front().value == "");
	ui.ReturnKeyboard();
	CHECK_FALSE(ui.WantsKeyboard());

	// By a click, which brings its mod in front; and one in the world gives the keys back.
	const std::uint64_t passes = ui.KeyboardPasses();
	fixture.Click(20, 10);
	CHECK(ui.KeyboardPasses() == passes + 1);
	CHECK(ui.ModDocuments() == std::vector{copper, tin});
	fixture.Type("cu");
	CHECK(ui.Elements("@copper/ui/a.rml").front().value == "cu");
	fixture.Click(600, 450);
	CHECK_FALSE(ui.ModHasKeyboard());

	// A document of the game's, shown, has them, and a mod's that opens by itself takes nothing.
	CHECK(ui.TakeKeyboard());
	const Ui::DocumentHandle game = ui.LoadDocument("ui/game.rml");
	ui.Show(game);
	CHECK_FALSE(ui.ModHasKeyboard());
	CHECK(ui.WantsKeyboard());
	ui.OpenDocument(fixture.copper, "ui/a.rml", false);
	fixture.Type("game");
	CHECK(ui.Elements("ui/game.rml").front().value == "game");

	// The keys go back as the last window of the mod that has them closes.
	CHECK(ui.TakeKeyboard());
	for (const Ui::DocumentHandle document : ui.ModDocuments())
		ui.Close(document);
	CHECK_FALSE(ui.ModHasKeyboard());
}


TEST_CASE("Mod UI: the game's documents are over the mods', and have the mouse first")
{
	Fixture fixture;
	Ui::UiSystem &ui = *fixture.ui;
	std::vector<std::string> heard;
	fixture.Values(fixture.copper, "bids")
	    .Hear([&](const Ui::PressedEvent &event) { heard.push_back(event.name); }, {});
	const std::string style = "body { position: absolute; left: 0px; top: 0px; }"
	                          "button { display: block; width: 300px; height: 100px; }";
	fixture.scratch.Put(
	    "copper/ui/a.rml", Document(
	                           "<body data-model=\"bids\">"
	                           "<button data-event-click=\"press('mod')\"/></body>",
	                           {}, style));
	fixture.scratch.Put(
	    "base/ui/game.rml", Document(
	                            "<body data-model=\"game\">"
	                            "<button data-event-click=\"press()\"/></body>",
	                            {}, style));
	ui.CreateDataModel("game").BindEvent(
	    "press", [&](const Rml::VariantList &) { heard.emplace_back("game"); });
	const Ui::DocumentHandle game = ui.LoadDocument("ui/game.rml");
	ui.Show(game);
	ui.OpenDocument(fixture.copper, "ui/a.rml", true);
	fixture.Update();
	fixture.Click(20, 20);
	CHECK(heard == std::vector<std::string>{"game"});
	ui.Hide(game);
	fixture.Update();
	fixture.Click(20, 20);
	CHECK(heard == std::vector<std::string>{"game", "mod"});
	CHECK(ui.WantsMouse());

	// A press keeps the mouse until its release, wherever that is.
	ui.MouseButton(0, true, 0);
	ui.MouseMove(20, 400, 0);
	ui.MouseButton(0, false, 0);
	CHECK(heard.size() == 2);
	ui.MouseMove(20, 400, 0);
	CHECK_FALSE(ui.WantsMouse());
}


TEST_CASE("Mod UI: a game played on a document has it behind the mods' windows and panels")
{
	Fixture fixture;
	Ui::UiSystem &ui = *fixture.ui;
	std::vector<std::string> heard;
	fixture.Values(fixture.copper, "bids")
	    .Hear([&](const Ui::PressedEvent &event) { heard.push_back(event.name); }, {});
	const auto ground = [](std::string_view colour)
	{
		return std::format(
		    "body {{ position: absolute; left: 0px; top: 0px; background-color: {}; }}"
		    "button {{ display: block; width: 300px; height: 100px; }}",
		    colour);
	};
	fixture.scratch.Put(
	    "copper/ui/a.rml", Document(
	                           "<body data-model=\"bids\">"
	                           "<button data-event-click=\"press('mod')\"/></body>",
	                           {}, ground("#ff0000")));
	fixture.scratch.Put("copper/ui/panel.rml", Document("<body></body>", {}, ground("#00ff00")));
	fixture.scratch.Put(
	    "base/ui/stage.rml", Document(
	                             "<body data-model=\"stage\">"
	                             "<button data-event-click=\"press()\"/></body>",
	                             {}, ground("#0000ff")));
	ui.CreateDataModel("stage", Ui::UiSystem::kBehindMods)
	    .BindEvent("press", [&](const Rml::VariantList &) { heard.emplace_back("stage"); });
	const Ui::DocumentHandle stage = ui.LoadDocument("ui/stage.rml", Ui::UiSystem::kBehindMods);
	ui.Show(stage);
	CHECK(ui.Context(Ui::UiSystem::kBehindMods).GetNumDocuments() == 1);
	const Ui::DocumentHandle window = ui.OpenDocument(fixture.copper, "ui/a.rml", true);
	ui.OpenPanel(fixture.copper, "ui/panel.rml");
	fixture.Update();

	// The grounds, in the order they are drawn.
	using Colour = std::array<std::uint8_t, 4>;
	const std::vector<Colour> grounds{{0, 0, 255, 255}, {0, 255, 0, 255}, {255, 0, 0, 255}};
	std::vector<Colour> drawn;
	const auto has = [](const std::vector<Colour> &colours, const Colour &colour)
	{ return std::ranges::find(colours, colour) != colours.end(); };
	for (const Render::OverlayVertex &vertex : ui.Overlay().DrawList().vertices)
		if (has(grounds, vertex.color) && !has(drawn, vertex.color))
			drawn.push_back(vertex.color);
	CHECK(drawn == grounds);

	// The stage has the mouse where no window is, and a click on it gives the keyboard back.
	fixture.Click(20, 20);
	CHECK(heard == std::vector<std::string>{"mod"});
	CHECK(ui.ModHasKeyboard());
	ui.Close(window);
	fixture.Update();
	fixture.Click(20, 20);
	CHECK(heard == std::vector<std::string>{"mod", "stage"});
	CHECK_FALSE(ui.ModHasKeyboard());
	CHECK(ui.Elements("ui/stage.rml").size() == 1);

	// It is the game's, and lasts.
	CHECK_THROWS_AS(
	    ui.OpenDocument(fixture.copper, "ui/a.rml", false, Ui::UiSystem::kBehindMods),
	    std::invalid_argument);
	ui.DestroyScreen(Ui::UiSystem::kBehindMods);
	CHECK(ui.IsOpen(stage));
}


TEST_CASE("Mod UI: a fader or a box set by its mod is no typing of the player's, and one moved is")
{
	Fixture fixture;
	Ui::UiSystem &ui = *fixture.ui;
	Ui::ValueModel &values = fixture.Values(fixture.copper, "synth");
	std::vector<Ui::TypedEvent> typed;
	values.Hear({}, [&](Ui::TypedEvent event) { typed.push_back(std::move(event)); });
	values.SetNumber("cutoff", 0, 10.0);
	values.SetFlag("bright", 0, false);
	fixture.scratch.Put(
	    "copper/ui/synth.rml",
	    Document(
	        "<body data-model=\"synth\">"
	        "<input id=\"cutoff\" type=\"range\" min=\"0\" max=\"127\" step=\"1\" "
	        "style=\"tab-index: auto\" data-value=\"cutoff\"/>"
	        "<input id=\"bright\" type=\"checkbox\" data-checked=\"bright\"/>"
	        "<p id=\"shown\">{{cutoff}}</p></body>"));
	const Ui::DocumentHandle document = ui.OpenDocument(fixture.copper, "ui/synth.rml", true);
	fixture.Update();
	values.SetNumber("cutoff", 0, 99.0);
	values.SetFlag("bright", 0, true);
	fixture.Update();
	fixture.Update();
	CHECK(ui.ElementText(document, "shown") == "99");
	CHECK(typed.empty());
	REQUIRE(ui.Focus(document, "cutoff"));
	ui.Key(Rml::Input::KI_RIGHT, true, 0);
	fixture.Update();
	REQUIRE(typed.size() == 1);
	CHECK(typed[0].number == 100.0);
	CHECK(ui.ElementText(document, "shown") == "100");
}


TEST_CASE("Mod UI: a mouse button's release goes where its press did, whatever others do meanwhile")
{
	Fixture fixture;
	Ui::UiSystem &ui = *fixture.ui;
	int pressed = 0;
	fixture.Values(fixture.copper, "bids").Hear([&](const Ui::PressedEvent &) { ++pressed; }, {});
	fixture.scratch.Put(
	    "copper/ui/a.rml", Document(
	                           "<body data-model=\"bids\">"
	                           "<button data-event-click=\"press('it')\"/></body>",
	                           {},
	                           "body { position: absolute; left: 0px; top: 0px; }"
	                           "button { display: block; width: 300px; height: 100px; }"));
	ui.OpenDocument(fixture.copper, "ui/a.rml", false);
	fixture.Update();
	const auto button = [&](int which, bool down, int x, int y)
	{
		ui.MouseMove(x, y, 0);
		ui.MouseButton(which, down, 0);
	};
	constexpr int kLeft = 0;
	constexpr int kRight = 1;

	// The right one tapped while the left is held leaves the left's press the window's.
	button(kLeft, true, 20, 20);
	button(kRight, true, 20, 20);
	button(kRight, false, 20, 20);
	button(kLeft, false, 600, 450);
	CHECK(pressed == 0);

	// A drag from the scene ends over the button.
	button(kLeft, true, 600, 450);
	button(kLeft, false, 20, 20);
	CHECK(pressed == 0);
	button(kLeft, true, 20, 20);
	button(kLeft, false, 20, 20);
	CHECK(pressed == 1);
}


TEST_CASE("Mod UI: a window that waits is given no key as another is read again, or is closed")
{
	Fixture fixture;
	Ui::UiSystem &ui = *fixture.ui;
	const std::string field = Document("<body><input id=\"field\" type=\"text\" autofocus/></body>");
	fixture.scratch.Put("copper/ui/a.rml", field);
	fixture.scratch.Put("copper/ui/b.rml", field);
	const Ui::DocumentHandle taken = ui.OpenDocument(fixture.copper, "ui/a.rml", true);
	const Ui::DocumentHandle waiting = ui.OpenDocument(fixture.copper, "ui/b.rml", false);
	const auto typedIn = [&](std::string_view document, std::string_view text)
	{
		fixture.Update();
		fixture.Type(text);
		return ui.Elements(document).front().value == text;
	};
	CHECK(typedIn("@copper/ui/a.rml", "ab"));
	const std::vector<Ui::DocumentHandle> front = ui.ModDocuments();

	SUBCASE("In another language")
	{
		ui.SetLanguage("en");
		CHECK(ui.ModDocuments() == front);
		CHECK(typedIn("@copper/ui/a.rml", "c"));
		CHECK(ui.Elements("@copper/ui/b.rml").front().value == "");
	}
	SUBCASE("As they are saved")
	{
		fixture.scratch.Put("copper/ui/a.rml", field + "<!-- -->");
		fixture.scratch.Put("copper/ui/b.rml", field + "<!-- -->");
		CHECK(ui.ReloadChanged() == 2);
		CHECK(ui.ModDocuments() == front);
		CHECK(typedIn("@copper/ui/a.rml", "c"));
		CHECK(ui.Elements("@copper/ui/b.rml").front().value == "");
	}
	SUBCASE("As the player's is closed")
	{
		ui.Close(taken);
		CHECK(ui.IsShown(waiting));
		CHECK_FALSE(ui.ModHasKeyboard());
		fixture.Type("x");
		CHECK(ui.Elements("@copper/ui/b.rml").front().value == "");
	}
	SUBCASE("As another the player's own is closed, which gives the keys to the first")
	{
		const Ui::DocumentHandle later = ui.OpenDocument(fixture.copper, "ui/b.rml", true);
		ui.Close(later);
		CHECK(ui.ModHasKeyboard());
		CHECK(typedIn("@copper/ui/a.rml", "abc") == false);
		CHECK(ui.Elements("@copper/ui/a.rml").front().value == "ababc");
	}
}


TEST_CASE(
    "Mod UI: a document behind the mods takes no key and no press of another's, read again or not")
{
	Fixture fixture;
	Ui::UiSystem &ui = *fixture.ui;
	const std::string field = "<input id=\"field\" type=\"text\" autofocus/>";
	const auto at = [](int left)
	{
		return std::format(
		    "body {{ position: absolute; left: {}px; top: 0px; }}"
		    "button {{ display: block; width: 300px; height: 100px; }}",
		    left);
	};
	int stagePressed = 0;
	int modPressed = 0;
	ui.CreateDataModel("stage", Ui::UiSystem::kBehindMods)
	    .BindEvent("press", [&](const Rml::VariantList &) { ++stagePressed; });
	fixture.Values(fixture.copper, "bids").Hear([&](const Ui::PressedEvent &) { ++modPressed; }, {});
	const auto pressed = [&](std::string_view model, int left)
	{
		return Document(
		    std::format(
		        "<body data-model=\"{}\"><button data-event-click=\"press('it')\"/>{}</body>", model,
		        field),
		    {}, at(left));
	};
	fixture.scratch.Put("base/ui/stage.rml", pressed("stage", 320));
	fixture.scratch.Put(
	    "base/ui/menu.rml", Document("<body><button id=\"go\">Go</button>" + field + "</body>"));
	fixture.scratch.Put("copper/ui/a.rml", pressed("bids", 0));
	ui.Show(ui.LoadDocument("ui/stage.rml", Ui::UiSystem::kBehindMods));
	const Ui::DocumentHandle window = ui.OpenDocument(fixture.copper, "ui/a.rml", true);
	const auto typedIn = [&](std::string_view document, std::string_view text)
	{
		fixture.Update();
		fixture.Type(text);
		return ui.Elements(document).back().value == text &&
		       ui.Elements("ui/stage.rml").back().value == "";
	};
	CHECK(typedIn("@copper/ui/a.rml", "ab"));
	ui.SetLanguage("en");
	CHECK(ui.ModHasKeyboard());
	CHECK(typedIn("@copper/ui/a.rml", "c"));

	// A press dragged from the one to the other is neither's.
	constexpr int kOnMod = 20;
	constexpr int kOnStage = 340;
	for (const auto &[from, to] : {std::pair{kOnMod, kOnStage}, std::pair{kOnStage, kOnMod}})
	{
		ui.MouseMove(from, 20, 0);
		ui.MouseButton(0, true, 0);
		ui.MouseMove(to, 20, 0);
		ui.MouseButton(0, false, 0);
	}
	CHECK(modPressed == 0);
	CHECK(stagePressed == 0);
	fixture.Click(kOnStage, 20);
	fixture.Click(kOnMod, 20);
	CHECK(modPressed == 1);
	CHECK(stagePressed == 1);

	// The keys are the game's in front as the window closes, and after another language.
	ui.Close(window);
	const Ui::DocumentHandle menu = ui.LoadDocument("ui/menu.rml");
	ui.Show(menu);
	CHECK(typedIn("ui/menu.rml", "d"));
	CHECK(ui.Focus(menu, "go"));
	CHECK(ui.HasFocus(menu));
	ui.SetLanguage("en");
	CHECK(typedIn("ui/menu.rml", "e"));

	CHECK(ui.Focus(menu, "go"));
	CHECK(ui.HasFocus(menu));
}


TEST_CASE("Mod UI: a name cleared is free for anything, in a document that shows it still")
{
	Fixture fixture;
	Ui::UiSystem &ui = *fixture.ui;
	Ui::ValueModel &values = fixture.Values(fixture.copper, "bids");
	values.SetLimits({.names = 1, .rows = 8, .textBytes = 64});
	values.SetRows("rows", 1);
	values.SetText("rows.who", 0, "Anna");
	fixture.scratch.Put(
	    "copper/ui/a.rml", Document(
	                           "<body data-model=\"bids\"><p id=\"text\">{{rows}}</p>"
	                           "<div id=\"list\"><p data-for=\"row : rows\">{{row.who}}</p></div>"
	                           "<div id=\"other\"><p data-for=\"row : other\">x</p></div></body>"));
	const auto shownIn = [&](Ui::DocumentHandle document, const char *id, std::string_view text)
	{ return ui.ElementText(document, id).find(text) != std::string::npos; };
	const Ui::DocumentHandle document = ui.OpenDocument(fixture.copper, "ui/a.rml", false);
	fixture.Update();
	CHECK(shownIn(document, "list", "Anna"));

	// The list is a value now, and another name the one list there may be.
	values.Clear();
	fixture.Update();
	CHECK_FALSE(shownIn(document, "list", "Anna"));
	values.SetText("rows", 0, "a title");
	values.SetRows("other", 1);
	fixture.Update();
	CHECK(ui.ElementText(document, "text") == "a title");
	CHECK_THROWS_AS(values.SetRows("rows", 1), std::invalid_argument);

	// And a list again.
	values.Clear();
	values.SetRows("rows", 1);
	values.SetText("rows.who", 0, "Ben");
	fixture.Update();
	CHECK(shownIn(document, "list", "Ben"));
	ui.Close(document);
	fixture.Update();
}


TEST_CASE("Mod UI: a screen the game gives is one mod's at a time, and the game's again after")
{
	Fixture fixture;
	Ui::UiSystem &ui = *fixture.ui;
	fixture.Values(fixture.copper, "bids").SetText("title", 0, "copper's");
	fixture.Values(fixture.tin, "bids");
	const std::string document =
	    Document("<body data-model=\"bids\"><p id=\"title\">{{title}}</p></body>");
	fixture.scratch.Put("copper/ui/a.rml", document);
	fixture.scratch.Put("tin/ui/a.rml", document);
	fixture.scratch.Put("base/ui/a.rml", document);
	const Scene::ScreenHandle place = ui.CreateScreen(200, 100);
	const Ui::DocumentHandle on = ui.OpenDocument(fixture.copper, "ui/a.rml", true, place);
	CHECK_FALSE(ui.ModHasKeyboard());
	fixture.Update();
	CHECK(ui.ElementText(on, "title") == "copper's");
	const std::uint64_t revision = ui.Screens().front().revision;
	fixture.Values(fixture.copper, "bids").SetText("title", 0, "new");
	fixture.Update();
	CHECK(ui.ElementText(on, "title") == "new");
	CHECK(ui.Screens().front().revision > revision);

	CHECK_THROWS_WITH_AS(
	    ui.OpenDocument(fixture.tin, "ui/a.rml", false, place),
	    "the screen is not free for the mod 'tin': it is the game's or another mod's",
	    std::invalid_argument);
	CHECK_THROWS_AS(ui.LoadDocument("ui/a.rml", place), std::runtime_error);
	CHECK_THROWS_AS(ui.CreateDataModel("bids", place), std::logic_error);

	ui.Close(on);
	const Ui::DocumentHandle tin = ui.OpenDocument(fixture.tin, "ui/a.rml", false, place);
	fixture.Update();
	CHECK(ui.ElementText(tin, "title").empty());
	ui.Close(tin);
	ui.CreateDataModel("game", place);
	CHECK_THROWS_AS(ui.OpenDocument(fixture.tin, "ui/a.rml", false, place), std::invalid_argument);

	// Gone with its screen, and its values are read by the next.
	const Scene::ScreenHandle other = ui.CreateScreen(200, 100);
	const Ui::DocumentHandle gone = ui.OpenDocument(fixture.copper, "ui/a.rml", false, other);
	ui.DestroyScreen(other);
	CHECK_FALSE(ui.IsOpen(gone));
	fixture.Values(fixture.copper, "bids").SetText("title", 0, "after");
	fixture.Update();
}


TEST_CASE("Mod UI: a document of a mod's is read again as it is saved, and in another language")
{
	Fixture fixture;
	Ui::UiSystem &ui = *fixture.ui;
	fixture.scratch.Put("copper/strings/en/bids.yaml", "version: 1\nbids: { title: Bids }\n");
	fixture.scratch.Put("copper/strings/de/bids.yaml", "version: 1\nbids: { title: Gebote }\n");
	fixture.scratch.Put("copper/ui/a.rml", Document("<body><p id=\"t\">[[bids.title]]</p></body>"));
	ui.SetLanguage("en");
	const Ui::DocumentHandle document = ui.OpenDocument(fixture.copper, "ui/a.rml", false);
	CHECK(ui.ElementText(document, "t") == "Bids");
	ui.SetLanguage("de");
	CHECK(ui.ElementText(document, "t") == "Gebote");

	fixture.scratch.Put(
	    "copper/ui/a.rml", Document("<body><p id=\"t\">[[bids.title]]: neu</p></body>"));
	CHECK(ui.ReloadChanged() == 1);
	CHECK(ui.ElementText(document, "t") == "Gebote: neu");

	// One a mod breaks keeps the player from no language.
	fixture.scratch.Put("copper/ui/a.rml", "< template>");
	CHECK_NOTHROW(ui.SetLanguage("en"));
	CHECK(ui.ElementText(document, "t") == "Gebote: neu");
}


TEST_CASE("Mod UI: a mod whose name would be part of an address, or is another's, has no screens")
{
	Fixture fixture;
	for (const char *name : {"", "a:b", "a|b", "a/b", "a\\b", "a?b"})
		CHECK_THROWS_AS(fixture.ui->AddMod({name, kCopper, {}}), std::invalid_argument);
	CHECK_THROWS_WITH_AS(
	    fixture.ui->AddMod({"tin", kCopper, {}}), "there is a mod 'tin' with screens already",
	    std::invalid_argument);
}
