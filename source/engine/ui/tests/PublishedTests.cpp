#include <jettison/ui/Amount.h>
#include <jettison/ui/Published.h>
#include <jettison/ui/UiSystem.h>
#include <jettison/ui/ValueModel.h>

#include <jettison/reflect/Reflect.h>
#include <jettison/test/Checks.h>
#include <jettison/test/Scratch.h>
#include <jettison/vfs/FileSystem.h>

#include <doctest/doctest.h>

#include <algorithm>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

using namespace Jettison;

namespace
{
struct PublishedRow
{
	std::string name;
	double worth{0.0};
};

struct PublishedAbility
{
	std::string id;
	Ui::Wait wait;
	Ui::Amount charge;
};

constexpr const char *kDocument =
    "<rml><head><style>body, p, div { display: block; font-family: Droid Sans; font-size: 16px; } "
    "input { width: 100px; height: 20px; } body { width: 300px; height: 200px; }</style></head>"
    "<body data-model=\"game\"><p id=\"speed\">{{speed | decimal(1)}}</p>"
    "<div id=\"rows\"><p data-for=\"row : rows\">{{row.name}} {{row.worth}}</p></div>"
    "<input id=\"field\" type=\"text\" autofocus data-value=\"speed\"/>"
    "<div id=\"write\" data-event-click=\"speed = 99\">x</div></body></rml>";


struct Fixture
{
	Test::Scratch scratch{"published-tests"};
	Vfs::FileSystem files;
	double speed{3.0};
	std::vector<PublishedRow> rows{{"ore", 12.0}};
	Ui::Published published;
	std::optional<Ui::UiSystem> ui;
	double seconds{0.0};


	Fixture()
	{
		static const bool registered = []
		{
			Reflect::RegisterType<PublishedRow>("Test.PublishedRow")
			    .Field<&PublishedRow::name>("name")
			    .Field<&PublishedRow::worth>("worth");
			Ui::RegisterAmountTypes();
			Reflect::RegisterType<PublishedAbility>("Test.PublishedAbility")
			    .Field<&PublishedAbility::id>("id")
			    .Field<&PublishedAbility::wait>("wait")
			    .Field<&PublishedAbility::charge>("charge");
			return true;
		}();
		(void)registered;
		files.AddMount({"assets", JETTISON_ASSET_SOURCE_DIR, false});
		scratch.Put("mod/ui/a.rml", kDocument);
		files.AddMount({"mod", scratch.Path("mod"), false});
		published.Bind("speed", &speed, "How fast, in metres a second");
		published.Bind("rows", &rows, "What is aboard");
		ui.emplace(files, 640, 480);
		ui->LoadFont("fonts/DroidSans.ttf");
	}


	void Update()
	{
		ui->Update(seconds += 0.02);
	}
};
} // namespace


TEST_CASE(
    "Published: a mod's panel, window and screen each show what the game publishes, as it changes")
{
	Fixture fixture;
	Ui::UiSystem &ui = *fixture.ui;
	ui.Publish(fixture.published);
	const Ui::ModHandle mod = ui.AddMod({"copper", 1, {0}});
	const Scene::ScreenHandle screen = ui.CreateScreen(300, 200);
	const Ui::DocumentHandle panel = ui.OpenPanel(mod, "ui/a.rml");
	const Ui::DocumentHandle window = ui.OpenDocument(mod, "ui/a.rml", false);
	const Ui::DocumentHandle placed = ui.OpenDocument(mod, "ui/a.rml", false, screen);
	fixture.Update();
	for (const Ui::DocumentHandle each : {panel, window, placed})
		CHECK(ui.ElementText(each, "speed") == "3.0");
	CHECK(ui.ElementText(panel, "rows").find("ore 12") != std::string::npos);

	fixture.speed = 7.5;
	fixture.rows.push_back({"tin", 2.0});
	fixture.published.Changed("speed");
	fixture.published.Changed("rows");
	fixture.Update();
	for (const Ui::DocumentHandle each : {panel, window, placed})
		CHECK(ui.ElementText(each, "speed") == "7.5");
	CHECK(ui.ElementText(panel, "rows").find("tin 2") != std::string::npos);

	// The screen back, and given again, with the values on it again.
	ui.Close(placed);
	const Ui::DocumentHandle again = ui.OpenDocument(mod, "ui/a.rml", false, screen);
	fixture.Update();
	CHECK(ui.ElementText(again, "speed") == "7.5");
	ui.DestroyScreen(screen);
	fixture.speed = 1.0;
	fixture.published.Changed("speed");
	fixture.Update();
	CHECK(ui.ElementText(panel, "speed") == "1.0");

	// Gone with the UI, and told of a change all the same.
	fixture.ui.reset();
	fixture.published.Changed("speed");
}


TEST_CASE("Published: a value is a share of its most, and a wait told once moves by the game's clock")
{
	Fixture fixture;
	Ui::Amount health{.now = 30.0, .least = 10.0, .most = 90.0};
	Ui::Wait dash;
	fixture.published.Bind("health", &health, "What is left of the player");
	fixture.published.Bind("dash", &dash, "Until the next dash");
	fixture.scratch.Put(
	    "mod/ui/b.rml",
	    "<rml><head><style>* { display: block; font-family: Droid Sans; font-size: 16px; "
	    "}</style></head><body data-model=\"game\"><p id=\"share\">{{health.share}}</p>"
	    "<p id=\"most\">{{health.most}}</p><p id=\"left\">{{dash.left}}</p>"
	    "<p id=\"swept\">{{dash.share}}</p></body></rml>");
	Ui::UiSystem &ui = *fixture.ui;
	ui.Publish(fixture.published);
	const Ui::ModHandle mod = ui.AddMod({"copper", 1, {0}});
	const Scene::ScreenHandle screen = ui.CreateScreen(300, 200);
	const Ui::DocumentHandle panel = ui.OpenPanel(mod, "ui/b.rml");
	const Ui::DocumentHandle placed = ui.OpenDocument(mod, "ui/b.rml", false, screen);
	ui.SetGameTime(100.0);
	fixture.Update();
	CHECK(ui.ElementText(panel, "share") == "0.25");
	CHECK(ui.ElementText(panel, "most") == "90");
	CHECK(ui.ElementText(panel, "left") == "0");
	CHECK(ui.ElementText(panel, "swept") == "0");

	dash = {.began = 100.0, .ends = 108.0};
	fixture.published.Changed("dash");
	fixture.Update();
	CHECK(ui.ElementText(panel, "left") == "8");
	ui.SetGameTime(102.0);
	fixture.Update();
	for (const Ui::DocumentHandle each : {panel, placed})
	{
		CHECK(ui.ElementText(each, "left") == "6");
		CHECK(ui.ElementText(each, "swept") == "0.75");
	}

	// It stands as the game does, and has nothing left once it has ended.
	fixture.Update();
	CHECK(ui.ElementText(panel, "left") == "6");
	ui.SetGameTime(109.0);
	fixture.Update();
	CHECK(ui.ElementText(panel, "left") == "0");

	// No value is told of again once nothing waits: this one has changed and was not said to.
	fixture.Update();
	dash.ends = 200.0;
	fixture.Update();
	CHECK(ui.ElementText(panel, "left") == "0");
	CHECK(ui.Problems() == 0);
}


TEST_CASE("Published: a list's row is found by its id, wherever it is, and is nothing where it is not")
{
	Fixture fixture;
	std::vector<PublishedAbility> abilities{
	    {"dash", {}, {1.0, 0.0, 2.0}}, {"ward", {}, {2.0, 0.0, 2.0}}};
	fixture.published.Bind("abilities", &abilities, "What the player can do");
	fixture.scratch.Put(
	    "mod/ui/b.rml",
	    "<rml><head><style>* { display: block; font-family: Droid Sans; font-size: 16px; "
	    "}</style></head><body data-model=\"game\"><p id=\"ward\">{{abilities.ward.charge.share}}</p>"
	    "<p id=\"there\">{{abilities.ward ? 'yes' : 'no'}}</p>"
	    "<p id=\"first\">{{abilities[1].charge.now}}</p></body></rml>");
	Ui::UiSystem &ui = *fixture.ui;
	ui.Publish(fixture.published);
	const Ui::ModHandle mod = ui.AddMod({"copper", 1, {0}});
	const Ui::DocumentHandle panel = ui.OpenPanel(mod, "ui/b.rml");
	fixture.Update();
	CHECK(ui.ElementText(panel, "ward") == "1");
	CHECK(ui.ElementText(panel, "there") == "yes");
	CHECK(ui.ElementText(panel, "first") == "2");

	std::ranges::reverse(abilities);
	fixture.published.Changed("abilities");
	fixture.Update();
	CHECK(ui.ElementText(panel, "ward") == "1");
	CHECK(ui.ElementText(panel, "first") == "1");

	abilities.erase(abilities.begin());
	fixture.published.Changed("abilities");
	fixture.Update();
	CHECK(ui.ElementText(panel, "ward").empty());
	CHECK(ui.ElementText(panel, "there") == "no");
	CHECK(ui.ElementText(panel, "first").empty());
	CHECK(ui.Problems() == 0);
}


TEST_CASE("Published: a script's document reads it on a part of its own, beside the script's values")
{
	Fixture fixture;
	fixture.scratch.Put(
	    "mod/ui/both.rml", "<rml><head/><body data-model=\"mine\"><p id=\"mine\">{{word}}</p>"
	                       "<div data-model=\"game\"><p id=\"game\">{{speed}}</p></div></body></rml>");
	Ui::UiSystem &ui = *fixture.ui;
	ui.Publish(fixture.published);
	const Ui::ModHandle mod = ui.AddMod({"copper", 1, {0}});
	Ui::ValueModel &mine = ui.Values(mod, "mine");
	mine.SetLimits({.names = 8, .rows = 8, .textBytes = 64});
	mine.SetText("word", 0, "here");
	const Ui::DocumentHandle window = ui.OpenDocument(mod, "ui/both.rml", false);
	fixture.Update();
	CHECK(ui.ElementText(window, "mine") == "here");
	CHECK(ui.ElementText(window, "game") == "3");
}


TEST_CASE("Published: no document writes it, by a control or by an event")
{
	Fixture fixture;
	Ui::UiSystem &ui = *fixture.ui;
	ui.Publish(fixture.published);
	const Ui::ModHandle mod = ui.AddMod({"copper", 1, {0}});
	const Ui::DocumentHandle window = ui.OpenDocument(mod, "ui/a.rml", true);
	fixture.Update();
	REQUIRE(ui.WantsKeyboard());
	ui.Text(U'5');
	fixture.Update();
	CHECK(fixture.speed == 3.0);
	REQUIRE(ui.Click(window, "write"));
	fixture.Update();
	CHECK(fixture.speed == 3.0);
	CHECK(ui.ElementText(window, "speed") == "3.0");
}


TEST_CASE("Published: what one mod shares every mod's documents show, there before it is or after")
{
	Fixture fixture;
	fixture.scratch.Put(
	    "mod/ui/shared.rml",
	    "<rml><head/><body data-model=\"mods\"><p id=\"total\">{{tally_total.worth}}</p>"
	    "<p id=\"gone\" data-if=\"tally_total.name == 'ore'\">{{tally_total.name}}</p>"
	    "<div id=\"rows\"><p data-for=\"row : tally_rows\">{{row.name}} {{row.worth}}</p></div>"
	    "<div id=\"write\" data-event-click=\"tally_total.worth = 99\">x</div></body></rml>");
	Ui::UiSystem &ui = *fixture.ui;
	ui.Publish(fixture.published);
	const Ui::ModHandle copper = ui.AddMod({"copper", 1, {0}});
	const Ui::DocumentHandle early = ui.OpenDocument(copper, "ui/shared.rml", false);
	fixture.Update();
	CHECK(ui.ElementText(early, "total").empty());

	ui.Share("tally_total", entt::meta_any{PublishedRow{"ore", 12.0}});
	ui.Share("tally_rows", entt::meta_any{std::vector<PublishedRow>{{"ore", 12.0}, {"tin", 2.0}}});
	const Ui::ModHandle tin = ui.AddMod({"tin", 1, {0}});
	const Ui::DocumentHandle late = ui.OpenPanel(tin, "ui/shared.rml");
	fixture.Update();
	CHECK(ui.ElementText(late, "total") == "12");
	CHECK(ui.ElementText(late, "rows").find("tin 2") != std::string::npos);

	// As it changes, and none of it once the mod is gone.
	ui.Share("tally_total", entt::meta_any{PublishedRow{"ore", 15.0}});
	fixture.Update();
	CHECK(ui.ElementText(late, "total") == "15");
	CHECK(ui.ElementText(early, "total") == "15");
	ui.Unshare("tally_total");
	ui.Unshare("tally_rows");
	ui.Unshare("never");
	fixture.Update();
	CHECK(ui.ElementText(late, "total") == "0");
	CHECK(ui.ElementText(late, "rows").find("tin") == std::string::npos);

	CHECK(
	    Test::Refusal([&] { ui.Share("tally_total", entt::meta_any{2.0}); }) ==
	    "'tally_total' is shown as a 'Test.PublishedRow' until the next start, and not as another "
	    "type");
	CHECK_FALSE(Test::Refusal([&] { ui.Share("no-dash", entt::meta_any{2.0}); }).empty());
	CHECK(
	    Test::Refusal([&] { ui.Values(tin, "mods"); }) ==
	    "'mods' is the name of what the mods publish");
}


TEST_CASE("Published: what cannot be published is refused, and a script cannot take the name")
{
	Fixture fixture;
	Ui::Published &published = fixture.published;
	const double value = 0.0;
	struct Unknown
	{
	};
	const Unknown unknown;
	const auto refusal = [&](const char *name, const char *about)
	{ return Test::Refusal([&] { published.Bind(name, &value, about); }); };
	CHECK(refusal("speed", "Again") == "Published: 'speed' is bound already");
	CHECK(refusal("heat", "") == "Published: nothing is said about 'heat'");
	CHECK(refusal("no-dash", "A dash").starts_with("Published: 'no-dash' cannot be a name"));
	CHECK(refusal("size", "A word of RmlUi's").starts_with("Published: 'size' cannot be a name"));
	CHECK(
	    Test::Refusal([&] { published.Bind("odd", &unknown, "No type"); }).find("'odd' is of a type") !=
	    std::string::npos);
	REQUIRE(published.Values().size() == 2);
	CHECK(published.Values()[0].name == "speed");
	CHECK(published.Values()[1].about == "What is aboard");

	Ui::UiSystem &ui = *fixture.ui;
	ui.Publish(published);
	CHECK(refusal("late", "Too late") == "Published: 'late' is bound once a UI has the rest");
	const Ui::ModHandle mod = ui.AddMod({"copper", 1, {0}});
	CHECK(
	    Test::Refusal([&] { ui.Values(mod, "game"); }) ==
	    "'game' is the name of what the game publishes");
	Ui::Published second;
	CHECK_FALSE(Test::Refusal([&] { ui.Publish(second); }).empty());
}
