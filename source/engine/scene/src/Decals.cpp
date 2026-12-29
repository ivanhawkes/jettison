#include <jettison/scene/Decals.h>

#include <algorithm>
#include <cmath>
#include <vector>

#include <entt/entity/registry.hpp>

namespace Jettison::Scene
{
namespace
{
// Along a normal nearer to the world's up than this a decal's own up is taken from another axis.
constexpr double kNearlyUp = 0.99;

// Turned nearer than this to square about Y, X and Z turn about one axis, and X alone is given it.
constexpr double kTurnsAsOne = 1e-6;


// The turns about X, Y and Z that make a rotation, as a TransformComponent's are put together.
glm::vec3 TurnsOf(const glm::dmat3 &axes)
{
	const double across = std::hypot(axes[0].x, axes[1].x);
	const double about = std::atan2(axes[2].x, across);
	if (across < kTurnsAsOne)
		return glm::vec3{
		    glm::dvec3{std::atan2(std::copysign(1.0, axes[2].x) * axes[0].y, axes[1].y), about, 0.0}};
	return glm::vec3{
	    glm::dvec3{std::atan2(-axes[2].y, axes[2].z), about, std::atan2(-axes[1].x, axes[0].x)}};
}
} // namespace


entt::entity LayDecal(
    entt::registry &registry, entt::entity onto, const DecalComponent &decal, const glm::dvec3 &point,
    const glm::dvec3 &normal, const glm::vec3 &half, float turn, std::size_t most)
{
	const glm::dvec3 outward = glm::normalize(normal);
	const glm::dvec3 above =
	    std::abs(outward.y) < kNearlyUp ? glm::dvec3{0.0, 1.0, 0.0} : glm::dvec3{0.0, 0.0, -1.0};
	const glm::dvec3 level = glm::normalize(glm::cross(above, outward));
	const glm::dvec3 up = glm::cross(outward, level);
	const double c = std::cos(double{turn});
	const double s = std::sin(double{turn});
	glm::dmat4 place{1.0};
	place[0] = glm::dvec4{(level * c + up * s) * double{half.x}, 0.0};
	place[1] = glm::dvec4{(up * c - level * s) * double{half.y}, 0.0};
	place[2] = glm::dvec4{outward * double{half.z}, 0.0};
	place[3] = glm::dvec4{point, 1.0};
	if (const auto *world =
	        onto == entt::null ? nullptr : registry.try_get<const WorldTransformComponent>(onto))
		place = glm::inverse(world->matrix) * place;

	const glm::dvec3 scale{
	    glm::length(glm::dvec3{place[0]}), glm::length(glm::dvec3{place[1]}),
	    glm::length(glm::dvec3{place[2]})};
	const entt::entity entity = registry.create();
	registry.emplace<TransformComponent>(
	    entity, TransformComponent{
	                glm::dvec3{place[3]},
	                TurnsOf(
	                    {glm::dvec3{place[0]} / scale.x, glm::dvec3{place[1]} / scale.y,
	                     glm::dvec3{place[2]} / scale.z}),
	                glm::vec3{scale}});
	if (onto != entt::null)
		registry.emplace<ParentComponent>(entity, ParentComponent{onto});
	registry.emplace<DecalComponent>(entity, decal);

	LaidDecalComponent *pOldest = nullptr;
	std::size_t staying = 1;
	LaidDecalComponent laid;
	for (const auto [other, decalLaid] : registry.view<LaidDecalComponent>().each())
	{
		laid.number = std::max(laid.number, decalLaid.number);
		if (decalLaid.going)
			continue;
		++staying;
		if (pOldest == nullptr || decalLaid.number < pOldest->number)
			pOldest = &decalLaid;
	}
	if (staying > most && pOldest != nullptr)
		pOldest->going = true;
	++laid.number;
	registry.emplace<LaidDecalComponent>(entity, laid);
	return entity;
}


void FadeLaidDecals(entt::registry &registry, float seconds)
{
	std::vector<entt::entity> gone;
	for (const auto [entity, laid] : registry.view<LaidDecalComponent>().each())
	{
		if (!laid.going)
			continue;
		laid.shows -= seconds / kLaidDecalFade;
		if (laid.shows <= 0.0f)
			gone.push_back(entity);
	}
	registry.destroy(gone.begin(), gone.end());
}
} // namespace Jettison::Scene
