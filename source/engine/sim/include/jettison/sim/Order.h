#pragma once

#include <entt/entt.hpp>

#include <algorithm>
#include <vector>

namespace Jettison::Sim
{
// Puts entities in identifier order: the order a step works them in. A storage's own order is its
// history of additions and removals, and a view walks its smallest storage, so neither is an order
// to rely on (docs/coding-standards.md, "Simulation code").
inline void SortByEntity(std::vector<entt::entity> &entities)
{
	std::ranges::sort(entities, {}, [](entt::entity entity) { return entt::to_integral(entity); });
}


// The entities with every one of the components, in identifier order (SortByEntity).
template <typename... Components>
std::vector<entt::entity> InEntityOrder(const entt::registry &registry)
{
	const auto view = registry.view<const Components...>();
	std::vector<entt::entity> entities{view.begin(), view.end()};
	SortByEntity(entities);
	return entities;
}
} // namespace Jettison::Sim
