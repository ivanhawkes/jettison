#pragma once

#include <entt/entity/entity.hpp>

#include <cstddef>
#include <functional>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include <jettison/render/Costs.h>
#include <jettison/render/DebugViews.h>

namespace Jettison::App
{
// The name a thing of the scene goes by, where it has one.
using NameOf = std::function<std::optional<std::string>(entt::entity)>;

// A model in words: a file as it is, and a shape as what it is.
std::string SayModel(const std::string &model);

// What costs the most first: by one kind of cost, or for null by its largest share of any of what the
// whole scene comes to, so that the worst of each kind are all near the top.
void SortWorst(Render::SceneCosts &costs, const Render::CostKind *pBy);

// An amount of a kind, with its unit.
std::string SayAmount(const Render::CostKind &kind, std::uint64_t amount);

// What a line of the list is of: its name where it is one of a name, else how many of what. Without its
// model's whole path, the last of it comes first, for a narrow column: what is beside it may share its
// name.
std::string SayThing(const Render::ThingCost &thing, const NameOf &nameOf, bool wholePath = true);

// The scene's totals against the marks, a line a kind, then the things in their order, at most so many.
std::vector<std::string> DescribeCosts(
    const Render::SceneCosts &costs, const Render::CostTotals &marks, const NameOf &nameOf,
    std::size_t most);

// What the panel keeps between frames.
struct CostsPanelState
{
	// Half a second, at sixty frames a second: an artist reads it, and it walks the whole scene.
	static constexpr int kFramesBetween = 30;

	// The list in its order, by what, and in how many frames it is measured again.
	Render::SceneCosts costs;
	const Render::CostKind *pBy{nullptr};
	int framesLeft{0};

	// The model and the material of the line that is lit.
	std::optional<std::pair<std::string, std::string>> lit;
};

// The entities that are to be lit: of the line that is, while the scene has it.
std::vector<entt::entity> LitEntities(const CostsPanelState &state);

// Inside an ImGui frame. The panel "What costs most" (docs/rendering.md, "The worst first").
void DrawCostsPanel(CostsPanelState &state, const Render::CostTotals &marks, const NameOf &nameOf);
} // namespace Jettison::App
