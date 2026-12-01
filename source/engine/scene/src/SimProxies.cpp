#include <jettison/scene/SimProxies.h>

#include <optional>

#include <jettison/scene/Components.h>

namespace Jettison::Scene
{
void SyncSimProxies(
    entt::registry &presentation, const Sim::Snapshot &previous, const Sim::Snapshot &current,
    double alpha)
{
	for (auto [entity, proxy] : presentation.view<SimProxyComponent>().each())
	{
		const std::optional<Sim::Transform> shown =
		    Sim::Interpolate(previous, current, proxy.simEntity, alpha);
		if (!shown)
			continue;

		// Its turn stays a quaternion, which the scene composes with no angles to make and read back,
		// and the authored transform stays as it was.
		proxy.shown = true;
		proxy.position = shown->position;
		proxy.orientation = shown->orientation;
	}
}
} // namespace Jettison::Scene
