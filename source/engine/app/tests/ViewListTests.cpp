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
}
