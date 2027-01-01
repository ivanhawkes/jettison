#include "ViewList.h"
#include "ViewsPanel.h"

#include <doctest/doctest.h>

#include <imgui.h>
#include <imgui_internal.h>

#include <algorithm>
#include <array>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

#include <jettison/app/AppArguments.h>
#include <jettison/render/Costs.h>
#include <jettison/render/DebugDraw.h>
#include <jettison/test/HeadlessImGui.h>

using namespace Jettison;
using namespace Jettison::App;
using Names = std::vector<std::string>;

namespace
{
constexpr std::array<Render::ViewColour, 1> kWells{{{{0.0f, 0.0f, 1.0f}, "Water"}}};

ViewOverlay Wells(int *pDrawn = nullptr)
{
	return {
	    .name = "wells",
	    .title = "Wells",
	    .shows = "Where the water is.",
	    .key = {kWells.begin(), kWells.end()},
	    .settings = {{"depth", "metres down", 10.0f, 1.0f, 50.0f}},
	    .missing = {},
	    .draw = [pDrawn](Render::DebugDraw &draw, std::span<const ViewSetting> settings)
	    {
		    draw.Line({}, {0.0, -double{settings[0].value}, 0.0}, glm::vec4{1.0f});
		    if (pDrawn != nullptr)
			    ++*pDrawn;
	    }};
}


ViewOverlay Called(std::string name, std::string why = {})
{
	ViewOverlay overlay = Wells();
	overlay.title = "The " + name;
	overlay.name = std::move(name);
	overlay.missing = [why] { return why; };
	return overlay;
}


std::string NoRays(const Render::DebugViewInfo &view)
{
	return view.view == Render::DebugView::Rays ? "this card traces none" : "";
}


Names Command(ViewList &views, Names arguments)
{
	return views.Command(arguments);
}


Names Sets(ViewList &views, Names arguments)
{
	return views.SetsCommand(arguments);
}


// An item of the panel's pressed, as the keyboard would.
void Press(ViewList &views, ViewsPanelState &state, ImGuiID item)
{
	ImGui::ActivateItemByID(item);
	for (int frame = 0; frame < 2; ++frame)
		Test::HeadlessImGui::Frame([&] { (void)DrawViewsPanel(views, state); });
}
} // namespace


TEST_CASE(
    "ViewList: every view and overlay is had from the command, the debug key, --view and the panel")
{
	ViewList views;
	views.AddOverlay(Wells());
	views.AddOverlay(Called("paths"));
	Names all;
	for (const Render::DebugViewInfo &view : Render::kDebugViews)
		if (view.view != Render::DebugView::Shaded)
			all.emplace_back(view.name);
	for (const ViewOverlay &overlay : views.Overlays())
		all.push_back(overlay.name);

	for (const std::string &name : all)
	{
		CAPTURE(name);
		views.AllOff();
		CHECK(Command(views, {name}) == Names{"on: " + name});
		CHECK(views.On() == Names{name});
		CHECK(Command(views, {name, "off"}) == Names{"on: nothing"});

		std::array<std::string, 3> words{"game", "--view", name};
		std::array<char *, 3> argv{words[0].data(), words[1].data(), words[2].data()};
		const std::optional<AppArguments> arguments = ParseAppArguments(3, argv.data(), "assets", "");
		REQUIRE(arguments);
		REQUIRE(arguments->commands.size() == 1);
		CHECK(arguments->commands[0].line == "view " + name + " on");
	}

	// The key goes through them in the list's order and comes back to the shaded picture alone.
	views.AllOff();
	for (const std::string &name : all)
	{
		views.Step();
		CHECK(views.On() == Names{name});
	}
	views.Step();
	CHECK(views.On().empty());

	// The panel's arrow and its boxes, pressed.
	const Test::HeadlessImGui imgui;
	ViewsPanelState state;
	Press(views, state, 0);
	const ImGuiWindow *pPanel = ImGui::FindWindowByName("Views");
	REQUIRE(pPanel != nullptr);
	for (std::size_t step = 1; step <= Render::kDebugViews.size(); ++step)
	{
		Press(views, state, ImHashStr("next", 0, pPanel->ID));
		CHECK(views.Painted() == Render::kDebugViews[step % Render::kDebugViews.size()].view);
	}
	for (const ViewOverlay &overlay : views.Overlays())
	{
		const ImGuiID box =
		    ImHashStr(overlay.title.c_str(), 0, ImHashStr(overlay.name.c_str(), 0, pPanel->ID));
		Press(views, state, box);
		CHECK(views.On() == Names{overlay.name});
		Press(views, state, box);
		CHECK(views.On().empty());
	}
}


TEST_CASE("ViewList: one view at a time paints the surfaces, and overlays are laid together")
{
	ViewList views;
	views.AddOverlay(Wells());
	views.AddOverlay(Called("paths"));
	views.Show("normals");
	views.Show("clusters");
	views.Show("wells");
	views.Show("paths");
	CHECK(views.On() == Names{"clusters", "wells", "paths"});

	// What is turned off is not what is painted, so it stays.
	(void)Command(views, {"normals", "off"});
	CHECK(views.Painted() == Render::DebugView::ClusterHeat);
	views.AllOff();
	CHECK(views.On().empty());
}


TEST_CASE("ViewList: the debug key leaves on what was ticked by hand, and passes over it")
{
	ViewList views;
	views.AddOverlay(Wells());
	views.AddOverlay(Called("paths"));
	views.Show("wells");
	for (std::size_t step = 1; step < Render::kDebugViews.size(); ++step)
		views.Step();
	views.Step();
	CHECK(views.On() == Names{"wells", "paths"});
	views.Step();
	CHECK(views.On() == Names{"wells"});
}


TEST_CASE("ViewList: what this run cannot have is refused with why, and stepped over")
{
	ViewList views{NoRays};
	views.AddOverlay(Called("water", "there is none"));
	CHECK_THROWS_WITH_AS(
	    views.Show("rays"), "'rays' cannot be shown: this card traces none", std::invalid_argument);
	CHECK_THROWS_WITH_AS(
	    views.Show("water"), "'water' cannot be shown: there is none", std::invalid_argument);
	CHECK_THROWS_AS(views.Show("nothing"), std::invalid_argument);
	Names seen;
	do
	{
		views.Step();
		for (const std::string &name : views.On())
			seen.push_back(name);
	} while (!views.On().empty());
	CHECK(seen.size() == Render::kDebugViews.size() - 2);
	CHECK(std::ranges::find(seen, "rays") == seen.end());
	const Names lines = Command(views, {});
	CHECK(
	    std::ranges::find(
	        lines, "[  ]  rays: What rays meet (not in this run: this card traces none)") !=
	    lines.end());
}


TEST_CASE("ViewList: an overlay draws while it is on, by its settings")
{
	int drawn = 0;
	ViewList views;
	views.AddOverlay(Wells(&drawn));
	Render::DebugDraw lines;
	views.Draw(lines);
	CHECK(drawn == 0);
	views.Show("wells");
	(void)Command(views, {"set", "wells", "depth", "25"});
	views.Draw(lines);
	CHECK(drawn == 1);
	std::vector<Render::LineVertex> vertices;
	(void)lines.Build({}, vertices);
	REQUIRE(vertices.size() == 2);
	CHECK(vertices[1].position.y == -25.0f);
	CHECK_THROWS_AS(views.Set("wells", "depth", 51.0f), std::invalid_argument);
	CHECK_THROWS_AS(views.Set("wells", "width", 2.0f), std::invalid_argument);
	CHECK_THROWS_AS(Command(views, {"set", "wells", "depth", "deep"}), std::invalid_argument);
}


TEST_CASE("ViewList: an overlay's name is its own, and no word of the command's")
{
	ViewList views;
	views.AddOverlay(Wells());
	for (const std::string name :
	     {"wells", "normals", "off", "next", "set", "key", "", "Wells", "a b", "a,b"})
	{
		CAPTURE(name);
		CHECK_THROWS_AS(views.AddOverlay(Called(name)), std::invalid_argument);
	}
	CHECK(views.Overlays().size() == 1);
}


TEST_CASE("ViewList: sets are kept by name, written as text and read back")
{
	ViewList views;
	views.AddOverlay(Wells());
	views.Show("normals");
	views.Show("wells");
	(void)Sets(views, {"keep", "level"});
	views.AllOff();
	(void)Sets(views, {"keep", "nothing"});

	ViewList next{NoRays};
	next.ReadSets(views.SetsText() + ";gone=rays,normals;no name=wells");
	CHECK(next.Sets().size() == 3);

	// What is not there any more is said, and the rest is shown.
	const Names left = Sets(next, {"use", "level"});
	REQUIRE(left.size() == 2);
	CHECK(left[0].find("no view or overlay 'wells'") != std::string::npos);
	CHECK(left[1] == "on: normals");
	CHECK(Sets(next, {"use", "gone"}).size() == 2);
	(void)Sets(next, {"use", "nothing"});
	CHECK(next.On().empty());
	(void)Sets(next, {"forget", "gone"});
	CHECK(next.Sets().size() == 2);
	CHECK_THROWS_AS(next.UseSet("gone"), std::invalid_argument);
	CHECK_THROWS_AS(next.KeepSet("a=b"), std::invalid_argument);
}


TEST_CASE("ViewList: the key of colours is on the picture with the panel shut, unless it is turned off")
{
	const Test::HeadlessImGui imgui;
	ViewList views;
	views.AddOverlay(Wells());
	const auto keyed = [&]
	{
		for (int frame = 0; frame < 2; ++frame)
			Test::HeadlessImGui::Frame([&] { DrawViewKeys(views); });
		const ImGuiWindow *pKeys = ImGui::FindWindowByName("View keys");
		return pKeys != nullptr && pKeys->Active;
	};
	CHECK_FALSE(keyed());
	views.Show("linear");
	CHECK_FALSE(keyed());
	views.Show("normals");
	CHECK(keyed());
	views.AllOff();
	views.Show("wells");
	CHECK(keyed());
	(void)Command(views, {"key", "off"});
	CHECK_FALSE(keyed());

	// What is wrong on purpose is said whether or not the key is.
	ViewOverlay held = Called("held");
	held.warns = [] { return std::string{"Things are missing on purpose."}; };
	views.AddOverlay(std::move(held));
	const auto warned = [&]
	{
		bool drawn = false;
		Test::HeadlessImGui::Frame(
		    [&]
		    {
			    DrawViewKeys(views);
			    drawn = ImGui::GetForegroundDrawList()->VtxBuffer.Size > 0;
		    });
		return drawn;
	};
	views.AllOff();
	CHECK_FALSE(warned());
	views.Show("held");
	CHECK(warned());
	CHECK_FALSE(keyed());
	views.AllOff();
	CHECK_FALSE(warned());
}


TEST_CASE("ViewList: a mark is a game's or the console's to set, and the colours are at its amounts")
{
	ViewList views;
	(void)Command(views, {"mark", "texels-metre", "256", "4"});
	CHECK(views.marks.texelsAMetre.right == 256.0f);
	CHECK(views.marks.texelsAMetre.span == 4.0f);
	const Names listed = Command(views, {});
	CHECK(
	    std::ranges::any_of(
	        listed, [](const std::string &line)
	        { return line.find("mark texels-metre 256 4: texels a metre") != std::string::npos; }));
	for (const Names &wrong :
	     {Names{"mark", "normals", "1", "2"}, Names{"mark", "texels", "0", "2"},
	      Names{"mark", "texels", "1", "1"}, Names{"mark", "texels", "1"},
	      Names{"mark", "texels", "one", "2"}})
	{
		CAPTURE(wrong[1]);
		CHECK_THROWS_AS(Command(views, wrong), std::invalid_argument);
	}
	CHECK(views.marks.texels.right == 1.0f);
}


TEST_CASE("Views of cost: textures larger than was wanted are listed with what they would save")
{
	const std::vector<Render::TextureUse> textures{
	    {"textures/wall.ktx2", 2048, 1024, 4 << 20, 2, 3 << 20},
	    {"textures/door.ktx2", 512, 512, 2 << 20, 1, 1 << 20},
	    {"textures/floor.ktx2", 512, 512, 2 << 20, 0, 0}};
	const Names all = DescribeWaste(textures, 20);
	REQUIRE(all.size() == 3);
	CHECK(all[0].starts_with("2 of the 3 textures"));
	CHECK(all[0].find("4.0 MiB") != std::string::npos);
	CHECK(all[1] == "textures/wall.ktx2: 2048 x 1024, 512 x 256 would do, 3.0 MiB of 4.0 less");
	CHECK(DescribeWaste(textures, 1).back() == "and 1 more");
}


TEST_CASE(
    "Views of cost: what is at the pointer is said in the view's words, by its name where it has one")
{
	const Render::DebugViewInfo &metre = Render::InfoOf(Render::DebugView::TexelsAMetre);
	const Render::DebugViewInfo &ever = Render::InfoOf(Render::DebugView::TexelsEver);
	const Render::CostAtPointer crate{entt::null, "models/crate.glb", "textures/crate.ktx2", 1023.6f};
	CHECK(
	    DescribeCostAt(metre, crate, "The crate") ==
	    "The crate: 1024 texels a metre\nmodels/crate.glb\ntextures/crate.ktx2");
	CHECK(
	    DescribeCostAt(ever, {entt::null, "procedural:box:1,1,1", "", 2.0f}, std::nullopt) ==
	    "a box: 4 times as wide as was wanted");
	CHECK(
	    DescribeCostAt(metre, {entt::null, "models/crate.glb", "", -1.0f}, std::nullopt) ==
	    "models/crate.glb: nothing to measure");
	const Render::DebugViewInfo &levels = Render::InfoOf(Render::DebugView::Levels);
	CHECK(
	    DescribeCostAt(levels, {entt::null, "models/crate.glb", "", 2.0f, 5}, std::nullopt) ==
	    "models/crate.glb: level 3 of 5, 1 the finest");
	CHECK(
	    DescribeCostAt(levels, {entt::null, "models/crate.glb", "", 0.0f, 1}, std::nullopt) ==
	    "models/crate.glb: one level of detail alone");
	Render::CostAtPointer bush{entt::null, "models/bush.glb", "", 9.0f};
	bush.layers = {6, 2, 0};
	CHECK(
	    DescribeCostAt(Render::InfoOf(Render::DebugView::Overdraw), bush, std::nullopt) ==
	    "models/bush.glb: 9 deep: 6 cut out, 2 see-through, 0 of smoke and fire, and what is seen");
	const auto shadows = [&](const Render::ShadowCost &shadow)
	{
		bush.shadow = shadow;
		return DescribeCostAt(Render::InfoOf(Render::DebugView::ShadowCost), bush, std::nullopt);
	};
	CHECK(
	    shadows({3, Render::ShadowDrawn::Moved, 2}) ==
	    "models/bush.glb: drawn into 3 of the sun's maps, and it moved or bends; 2 lamps' shadows "
	    "here");
	CHECK(
	    shadows({std::nullopt, Render::ShadowDrawn::SunMoved, 0}) ==
	    "models/bush.glb: drawn into some of the sun's maps, and the sun moved; 0 lamps' shadows here");
	CHECK(
	    shadows({0, Render::ShadowDrawn::Still, 1}) ==
	    "models/bush.glb: in none of the sun's maps; 1 lamps' shadows here");
}
