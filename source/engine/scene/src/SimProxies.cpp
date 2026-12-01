#include <jettison/scene/SimProxies.h>

#include <optional>

#include <jettison/scene/Components.h>

namespace Jettison::Scene
{
void SyncSimProxies(
    entt::registry &presentation, const Sim::Snapshot &previous, const Sim::Snapshot &current,
    double alpha)
{
	for (auto [entity, proxy, transform] :
	     presentation.view<const SimProxyComponent, const TransformComponent>().each())
	{
		const std::optional<Sim::Transform> shown =
		    Sim::Interpolate(previous, current, proxy.simEntity, alpha);
		if (!shown)
			continue;

		// A placement, not the transform: its turn stays a quaternion, which the scene composes with
		// no angles to make and read back, and the transform stays as authored.
		auto &placement = presentation.get_or_emplace<PlacementComponent>(entity);
		placement.position = shown->position;
		placement.orientation = shown->orientation;
	}
}
} // namespace Jettison::Scene
