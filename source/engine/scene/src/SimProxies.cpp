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

// The change of speed in a step past which the step was a jump, in metres a second: 30 g at 60 steps a
// second. A vehicle that does change so is only heard to a step late.
constexpr double kJumpSpeed = 5.0;


void TrackVelocity(
    SimProxyComponent &proxy, const Sim::Snapshot &previous, const Sim::Snapshot &current)
{
	if (proxy.velocityStep == current.step)
		return;
	proxy.velocityStep = current.step;
	const Sim::TransformSample *from = previous.FindSample(proxy.simEntity);
	const Sim::TransformSample *to = current.FindSample(proxy.simEntity);
	const double seconds = current.time - previous.time;
	if (from == nullptr || to == nullptr || from->frame != to->frame || !(seconds > 0.0))
	{
		proxy.velocity.reset();
		proxy.jumped = false;
		return;
	}
	const glm::dvec3 moved = (to->transform.position - from->transform.position) / seconds;
	proxy.jumped = !proxy.jumped && proxy.velocity && glm::length(moved - *proxy.velocity) > kJumpSpeed;
	if (!proxy.jumped)
		proxy.velocity = moved;
}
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
		TrackVelocity(proxy, previous, current);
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


Carried CarriedBy(const entt::registry &registry, entt::entity entity)
{
	bool placed = false;
	while (registry.valid(entity))
	{
		if (const auto *proxy = registry.try_get<SimProxyComponent>(entity))
			return {proxy->simEntity, proxy->velocity};
		placed = placed || registry.all_of<PlacementComponent>(entity);
		const auto *parent = registry.try_get<ParentComponent>(entity);
		entity = parent != nullptr ? parent->entity : entt::entity{entt::null};
	}
	return {entt::null, placed ? std::nullopt : std::optional{glm::dvec3{0.0}}};
}


Carried CameraCarriedBy(const entt::registry &registry, entt::entity camera)
{
	if (!registry.valid(camera))
		return {};
	const auto *player = registry.try_get<SequencePlayerComponent>(camera);
	if (player != nullptr && player->started)
		return {};
	const auto *pose = registry.try_get<CameraPoseComponent>(camera);
	if (pose == nullptr)
		return {entt::null, glm::dvec3{0.0}};
	return registry.valid(pose->carrier) ? CarriedBy(registry, pose->carrier) : Carried{};
}
} // namespace Jettison::Scene
