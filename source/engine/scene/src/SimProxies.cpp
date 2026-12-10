#include <jettison/scene/SimProxies.h>

#include <glm/gtc/quaternion.hpp>

#include <cmath>
#include <optional>

#include <jettison/scene/Components.h>

namespace Jettison::Scene
{
namespace
{
// How fast a correction fades, per second: e to the -30t leaves a twentieth of it after 100 ms, pulled
// back quickly enough to read as the server's correction and slowly enough not to read as a jump.
constexpr double kCorrectionFade = 30.0;

// Past this a pull would cross the screen, as a jump does, only slower.
constexpr double kCorrectionSnap = 25.0;

constexpr glm::dquat kNoTurn{1.0, 0.0, 0.0, 0.0};
} // namespace


void SyncSimProxies(
    entt::registry &presentation, const Sim::Snapshot &previous, const Sim::Snapshot &current,
    double alpha, double realSeconds)
{
	const double kept = std::exp(-kCorrectionFade * realSeconds);
	for (auto [entity, proxy] : presentation.view<SimProxyComponent>().each())
	{
		const std::optional<Sim::Transform> shown =
		    Sim::Interpolate(previous, current, proxy.simEntity, alpha);
		if (!shown)
			continue;

		// Its turn stays a quaternion, which the scene composes with no angles to make and read back,
		// and the authored transform stays as it was.
		proxy.correction *= kept;
		proxy.correctionTurn = glm::slerp(kNoTurn, proxy.correctionTurn, kept);
		proxy.shown = true;
		proxy.position = shown->position + proxy.correction;
		proxy.orientation = proxy.correctionTurn * shown->orientation;
	}
}


void CorrectSimProxy(
    SimProxyComponent &proxy, const Sim::Transform &before, const Sim::Transform &after)
{
	proxy.correction += before.position - after.position;
	proxy.correctionTurn = proxy.correctionTurn * before.orientation * glm::inverse(after.orientation);
	if (glm::length(proxy.correction) > kCorrectionSnap)
	{
		proxy.correction = glm::dvec3{0.0};
		proxy.correctionTurn = kNoTurn;
	}
}
} // namespace Jettison::Scene
