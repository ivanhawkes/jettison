#include "CostList.h"

#include <doctest/doctest.h>

#include <imgui.h>
#include <imgui_internal.h>

#include <algorithm>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <jettison/test/HeadlessImGui.h>

using namespace Jettison;
using namespace Jettison::App;

namespace
{
constexpr std::uint64_t kMiB = std::uint64_t{1} << 20;
constexpr Render::CostTotals kMarks{100 * kMiB, 100'000, 100, 100 * kMiB};
constexpr const char *kShape = "procedural:box:1.000000,1.000000,1.000000";


Render::ThingCost Thing(
    std::string model, std::string material, std::uint64_t count, const Render::CostTotals &costs,
    std::uint32_t entity)
{
	return {std::move(model), std::move(material), count, {entt::entity{entity}}, costs};
}


// Of things that are much alike, one with four times the textures, and one with ten times the triangles.
Render::SceneCosts Faults()
{
	Render::SceneCosts costs;
	costs.things = {
	    Thing(kShape, "materials/crate.material.yaml", 2, {kMiB, 24, 1, 0}, 1),
	    Thing("models/ball.glb", "", 2, {0, 2'000, 2, kMiB}, 2),
	    Thing(kShape, "materials/crate-fine.material.yaml", 1, {4 * kMiB, 12, 1, 0}, 3),
	    Thing("models/ball-dense.glb", "", 1, {0, 10'000, 1, 2 * kMiB}, 4)};
	costs.all = {5 * kMiB, 12'036, 105, 3 * kMiB};
	return costs;
}


std::optional<std::string> Named(entt::entity entity)
{
	return entity == entt::entity{3} ? std::optional<std::string>{"crate-fine"} : std::nullopt;
}


std::vector<std::string> Order(const Render::SceneCosts &costs)
{
	std::vector<std::string> names;
	for (const Render::ThingCost &thing : costs.things)
		names.push_back(SayThing(thing, Named));
	return names;
}
} // namespace


TEST_CASE("Cost list: what has too much is first, by its share of the whole or by one cost")
{
	Render::SceneCosts costs = Faults();
	SortWorst(costs, nullptr);
	CHECK(
	    Order(costs) == std::vector<std::string>{
	                        "1 x models/ball-dense.glb", "crate-fine (a box of crate-fine)",
	                        "2 x models/ball.glb", "2 x a box of crate"});
	SortWorst(costs, Render::kCostKinds.data());
	CHECK(Order(costs).front() == "crate-fine (a box of crate-fine)");
	CHECK(SayThing(costs.things.front(), Named, false) == "a box of crate-fine (crate-fine)");
	CHECK(Order(costs)[1] == "2 x a box of crate");
	SortWorst(costs, &Render::kCostKinds.at(2));
	CHECK(Order(costs).front() == "2 x models/ball.glb");
}


TEST_CASE("Cost list: the scene's totals come first against their marks, then as many lines as are asked for")
{
	Render::SceneCosts costs = Faults();
	SortWorst(costs, Render::kCostKinds.data());
	const std::vector<std::string> lines = DescribeCosts(costs, kMarks, Named, 1);
	CHECK(
	    lines == std::vector<std::string>{
	                 "Textures: 5.0 MiB of 100.0 MiB, 5.00%", "Triangles: 12 thousand of 100 thousand, 12%",
	                 "Draws: 105 of 100, 105%", "For rays: 3.0 MiB of 100.0 MiB, 3.00%",
	                 "1. crate-fine (a box of crate-fine): textures 4.0 MiB, triangles 12, draws 1, rays "
	                 "0.0 MiB",
	                 "and 3 more"});
}


TEST_CASE("Cost list: what is lit stays so as the list is measured again, until it is gone")
{
	CostsPanelState state;
	CHECK(LitEntities(state).empty());
	state.costs = Faults();
	state.lit = {kShape, "materials/crate-fine.material.yaml"};
	CHECK(LitEntities(state) == std::vector{entt::entity{3}});
	SortWorst(state.costs, &Render::kCostKinds.at(2));
	CHECK(LitEntities(state) == std::vector{entt::entity{3}});
	std::erase_if(
	    state.costs.things, [](const Render::ThingCost &thing) { return thing.costs.triangles == 12; });
	CHECK(LitEntities(state).empty());
}


TEST_CASE("Cost list: the panel has a line for each thing, and one clicked is lit")
{
	const Test::HeadlessImGui imgui;
	CostsPanelState state;
	state.costs = Faults();
	state.lit = {"models/ball.glb", ""};
	const auto frame = [&]
	{ Test::HeadlessImGui::Frame([&] { DrawCostsPanel(state, kMarks, Named); }); };
	frame();
	Test::HeadlessImGui::Frame(
	    []
	    {
		    ImGui::SetWindowPos("What costs most", {0.0f, 0.0f});
		    ImGui::SetWindowSize("What costs most", {800.0f, 500.0f});
	    });
	frame();
	REQUIRE(state.costs.things.size() == 4);
	ImGuiWindow *pPanel = ImGui::FindWindowByName("What costs most");
	REQUIRE(pPanel != nullptr);
	const ImGuiTable *pTable = ImGui::TableFindByID(pPanel->GetID("things"));
	REQUIRE(pTable != nullptr);
	CHECK(pTable->ColumnsCount == 6);
	CHECK(LitEntities(state) == std::vector{entt::entity{2}});

	// The second line, a line and a half under the heading.
	const float line = ImGui::GetTextLineHeightWithSpacing();
	ImGuiIO &io = ImGui::GetIO();
	io.AddMousePosEvent(pTable->InnerRect.Min.x + 40.0f, pTable->InnerRect.Min.y + 2.8f * line);
	frame();
	io.AddMouseButtonEvent(0, true);
	frame();
	io.AddMouseButtonEvent(0, false);
	frame();
	CHECK(LitEntities(state) == std::vector{entt::entity{3}});
}
