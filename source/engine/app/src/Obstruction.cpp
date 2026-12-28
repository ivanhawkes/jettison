#include <jettison/app/Obstruction.h>

#include <glm/glm.hpp>

#include <optional>

#include <jettison/physics/SnapshotPicker.h>
#include <jettison/sim/Snapshot.h>

namespace Jettison::App
{
namespace
{
// How far short of the sound the ray stops, in metres: a sound on the ground is not under it.
constexpr double kSurfaceMargin = 0.1;
} // namespace


std::optional<std::string_view> Obstruction::operator()(
    const glm::dvec3 &listener, const glm::dvec3 &sound, entt::entity emitter) const
{
	const glm::dvec3 way = sound - listener;
	const std::optional<Physics::CastHit> hit = picker.CastRay(
	    previous, current, alpha, frame, listener, way, glm::length(way) - kSurfaceMargin,
	    {.ignore = listenerBody});
	if (!hit || hit->entity == emitter)
		return std::nullopt;
	const auto *pBody = current.Get<Physics::Body>(hit->entity);
	return pBody != nullptr ? picker.SurfaceOf(*pBody, hit->part, hit->surface) : std::string_view{};
}
} // namespace Jettison::App
