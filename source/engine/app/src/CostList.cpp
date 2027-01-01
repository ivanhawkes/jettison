#include "CostList.h"

#include <imgui.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <format>
#include <string_view>
#include <tuple>
#include <utility>

#include <jettison/core/Bytes.h>

namespace Jettison::App
{
namespace
{
constexpr double kPercent = 100.0;


double Share(
    const Render::CostTotals &costs, const Render::CostTotals &marks, const Render::CostKind &kind)
{
	return static_cast<double>(costs.*kind.pAmount) /
	       static_cast<double>(std::max<std::uint64_t>(marks.*kind.pAmount, 1));
}


double LargestShare(const Render::CostTotals &costs, const Render::CostTotals &marks)
{
	double largest = 0.0;
	for (const Render::CostKind &kind : Render::kCostKinds)
		largest = std::max(largest, Share(costs, marks, kind));
	return largest;
}


// The last part of a path, with no ending.
std::string_view Stem(std::string_view path)
{
	path.remove_prefix(path.find_last_of('/') + 1);
	return path.substr(0, path.find('.'));
}


std::string SayPercent(double share)
{
	constexpr double kSaidWhole = 0.1;
	return share >= kSaidWhole ? std::format("{:.0f}%", share * kPercent)
	                           : std::format("{:.2f}%", share * kPercent);
}


void DrawTotals(const Render::CostTotals &all, const Render::CostTotals &marks)
{
	constexpr ImVec4 kOver{1.0f, 0.35f, 0.3f, 1.0f};
	for (const Render::CostKind &kind : Render::kCostKinds)
	{
		const double share = Share(all, marks, kind);
		const std::string said = std::format(
		    "{} of {}, {}", SayAmount(kind, all.*kind.pAmount), SayAmount(kind, marks.*kind.pAmount),
		    SayPercent(share));
		ImGui::AlignTextToFramePadding();
		ImGui::TextUnformatted(kind.title.data(), kind.title.data() + kind.title.size());
		ImGui::SameLine(ImGui::GetFontSize() * 6.0f);
		if (share > 1.0)
			ImGui::PushStyleColor(ImGuiCol_PlotHistogram, kOver);
		ImGui::ProgressBar(static_cast<float>(std::min(share, 1.0)), {-1.0f, 0.0f}, said.c_str());
		if (share > 1.0)
			ImGui::PopStyleColor();
	}
}
} // namespace


std::string SayModel(const std::string &model)
{
	constexpr std::string_view kShape = "procedural:";
	if (!model.starts_with(kShape))
		return model;
	const std::string shape = model.substr(kShape.size());
	return "a " + shape.substr(0, shape.find(':'));
}


void SortWorst(Render::SceneCosts &costs, const Render::CostKind *pBy)
{
	const auto amount = [&](const Render::ThingCost &thing)
	{
		return pBy != nullptr ? Share(thing.costs, costs.all, *pBy)
		                      : LargestShare(thing.costs, costs.all);
	};
	std::ranges::sort(
	    costs.things,
	    [&](const Render::ThingCost &a, const Render::ThingCost &b)
	    {
		    const double ofA = amount(a);
		    const double ofB = amount(b);
		    return std::tie(ofB, a.model, a.material) < std::tie(ofA, b.model, b.material);
	    });
}


std::string SayAmount(const Render::CostKind &kind, std::uint64_t amount)
{
	if (kind.bytes)
		return std::format(
		    "{:.1f} MiB", static_cast<double>(amount) / static_cast<double>(Core::kMebibyte));
	constexpr double kThousand = 1e3;
	constexpr double kMillion = 1e6;
	const auto number = static_cast<double>(amount);
	return number >= kMillion         ? std::format("{:.1f} million", number / kMillion)
	       : number >= 10 * kThousand ? std::format("{:.0f} thousand", number / kThousand)
	                                  : std::format("{}", amount);
}


std::string SayThing(const Render::ThingCost &thing, const NameOf &nameOf, bool wholePath)
{
	const std::optional<std::string> name =
	    thing.count == 1 && thing.entities.size() == 1 ? nameOf(thing.entities.front()) : std::nullopt;
	std::string what = SayModel(thing.model);
	if (!wholePath)
		what = Stem(what);
	if (!thing.material.empty())
		what += std::format(" of {}", Stem(thing.material));
	if (!name)
		return std::format("{} x {}", thing.count, what);
	return wholePath ? std::format("{} ({})", *name, what) : std::format("{} ({})", what, *name);
}


std::vector<std::string> DescribeCosts(
    const Render::SceneCosts &costs, const Render::CostTotals &marks, const NameOf &nameOf,
    std::size_t most)
{
	std::vector<std::string> lines;
	for (const Render::CostKind &kind : Render::kCostKinds)
		lines.push_back(
		    std::format(
		        "{}: {} of {}, {}", kind.title, SayAmount(kind, costs.all.*kind.pAmount),
		        SayAmount(kind, marks.*kind.pAmount), SayPercent(Share(costs.all, marks, kind))));
	for (std::size_t index = 0; index < std::min(most, costs.things.size()); ++index)
	{
		const Render::ThingCost &thing = costs.things[index];
		std::string line = std::format("{}. {}:", index + 1, SayThing(thing, nameOf));
		for (const Render::CostKind &kind : Render::kCostKinds)
			line += std::format(
			    "{} {} {}", &kind == Render::kCostKinds.data() ? "" : ",", kind.name,
			    SayAmount(kind, thing.costs.*kind.pAmount));
		lines.push_back(std::move(line));
	}
	if (costs.things.size() > most)
		lines.push_back(std::format("and {} more", costs.things.size() - most));
	return lines;
}


std::vector<entt::entity> LitEntities(const CostsPanelState &state)
{
	if (state.lit)
		for (const Render::ThingCost &thing : state.costs.things)
			if (thing.model == state.lit->first && thing.material == state.lit->second)
				return thing.entities;
	return {};
}


void DrawCostsPanel(CostsPanelState &state, const Render::CostTotals &marks, const NameOf &nameOf)
{
	// Under the Views panel, until the player moves it.
	ImGui::SetNextWindowPos({1230.0f, 675.0f}, ImGuiCond_FirstUseEver);
	ImGui::SetNextWindowSize({680.0f, 400.0f}, ImGuiCond_FirstUseEver);
	if (ImGui::Begin("What costs most"))
	{
		DrawTotals(state.costs.all, marks);
		ImGui::TextWrapped(
		    "The scene's meshes: all of their textures, their finest triangles, and the draws in view. "
		    "Click a line to light it up, and a heading to sort by it.");
		ImGui::BeginDisabled(!state.lit);
		if (ImGui::SmallButton("Light nothing"))
			state.lit.reset();
		ImGui::EndDisabled();

		// A column each, after what it is, and last its largest share of the whole, by which it begins.
		constexpr int kColumns = static_cast<int>(Render::kCostKinds.size()) + 2;
		constexpr ImGuiTableFlags kFlags = ImGuiTableFlags_Sortable | ImGuiTableFlags_ScrollY |
		                                   ImGuiTableFlags_RowBg | ImGuiTableFlags_Resizable |
		                                   ImGuiTableFlags_BordersInnerV;
		if (ImGui::BeginTable("things", kColumns, kFlags))
		{
			constexpr ImGuiTableColumnFlags kAmount = ImGuiTableColumnFlags_WidthFixed |
			                                          ImGuiTableColumnFlags_PreferSortDescending |
			                                          ImGuiTableColumnFlags_NoSortAscending;
			ImGui::TableSetupScrollFreeze(0, 1);
			ImGui::TableSetupColumn(
			    "What", ImGuiTableColumnFlags_WidthStretch | ImGuiTableColumnFlags_NoSort);
			for (const Render::CostKind &kind : Render::kCostKinds)
				ImGui::TableSetupColumn(kind.title.data(), kAmount);
			ImGui::TableSetupColumn("Of the whole", kAmount | ImGuiTableColumnFlags_DefaultSort);
			ImGui::TableHeadersRow();
			if (ImGuiTableSortSpecs *pSpecs = ImGui::TableGetSortSpecs();
			    pSpecs != nullptr && pSpecs->SpecsDirty && pSpecs->SpecsCount > 0)
			{
				const int column = pSpecs->Specs[0].ColumnIndex;
				state.pBy = column < kColumns - 1
				                ? &Render::kCostKinds.at(static_cast<std::size_t>(column - 1))
				                : nullptr;
				SortWorst(state.costs, state.pBy);
				pSpecs->SpecsDirty = false;
			}
			ImGuiListClipper clipper;
			clipper.Begin(static_cast<int>(state.costs.things.size()));
			while (clipper.Step())
				for (int row = clipper.DisplayStart; row < clipper.DisplayEnd; ++row)
				{
					const auto index = static_cast<std::size_t>(row);
					const Render::ThingCost &thing = state.costs.things[index];
					ImGui::TableNextRow();
					ImGui::TableNextColumn();
					ImGui::PushID(row);
					const bool lit = state.lit == std::pair{thing.model, thing.material};
					if (ImGui::Selectable(
					        SayThing(thing, nameOf, false).c_str(), lit,
					        ImGuiSelectableFlags_SpanAllColumns))
						state.lit =
						    lit ? std::nullopt : std::optional{std::pair{thing.model, thing.material}};
					ImGui::SetItemTooltip("%s", SayThing(thing, nameOf).c_str());
					ImGui::PopID();
					for (const Render::CostKind &kind : Render::kCostKinds)
					{
						ImGui::TableNextColumn();
						ImGui::TextUnformatted(SayAmount(kind, thing.costs.*kind.pAmount).c_str());
					}
					ImGui::TableNextColumn();
					ImGui::TextUnformatted(
					    SayPercent(LargestShare(thing.costs, state.costs.all)).c_str());
				}
			ImGui::EndTable();
		}
	}
	ImGui::End();
}
} // namespace Jettison::App
