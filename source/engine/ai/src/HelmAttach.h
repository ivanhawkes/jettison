#pragma once

#include <entt/entt.hpp>

#include <functional>

namespace Jettison::Sim
{
class SimWorld;
} // namespace Jettison::Sim

namespace Jettison::Ai::Helm
{
// What Behaviours does as a helm is taken and left, called with the vehicle: `taken` once its helm
// is taken and the HelmTaken raised, `left` once the one at it has let go (Sim::Helm removed, the
// controls let go), before the HelmLeft, and for a helm left by taking another too. Either may be
// empty.
struct Hooks
{
	std::function<void(Sim::SimWorld &, entt::entity)> taken;
	std::function<void(Sim::SimWorld &, entt::entity)> left;
};

// Helm::Attach with the hooks, as Behaviours::Attach registers the helm.
void Attach(Sim::SimWorld &world, Hooks hooks);
} // namespace Jettison::Ai::Helm
