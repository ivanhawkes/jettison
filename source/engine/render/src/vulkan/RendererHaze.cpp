#include "vulkan/Renderer.h"

#include "vulkan/MaterialCache.h"
#include "vulkan/Model.h"

#include <algorithm>
#include <ranges>
#include <tuple>
#include <vector>

#include <jettison/math/Intersect.h>
#include <jettison/render/Haze.h>
#include <jettison/scene/Components.h>

// The renderer's haze (docs/rendering.md, "Haze").
namespace Jettison::Render
{
void Renderer::PlanHaze(
    FrameUBO &constants, const entt::registry &registry, const CameraView &camera,
    const std::vector<SceneDrawCommand> &draws)
{
	m_pView->frameHaze = false;
	m_pView->frameAir = false;
	m_pView->frameUnderwater = false;

	// A view that shows something else of a surface than its light has none.
	if (m_debugView != DebugView::Shaded && m_debugView != DebugView::Linear)
		return;
	for (const auto [entity, haze, world] :
	     registry
	         .view<const Scene::HazeComponent, const Scene::WorldTransformComponent>(
	             entt::exclude<Scene::HiddenComponent>)
	         .each())
	{
		constants.haze = PackHaze(haze, world.matrix, camera.position);
		m_pView->frameHaze = haze.density > 0.0f;
	}
	PlanFogs(constants, registry, camera);
	PlanUnderwater(constants, draws);
	m_pView->frameHaze = m_pView->frameHaze || constants.fogCount.y != 0 || m_pView->frameUnderwater;

	// What the bodies' air scatters is the sun's. The still things the GPU chooses and the particles
	// are not looked at, which are too small to see from outside the air they are in.
	if (constants.sunDirection.w == 0.0f)
		return;
	for (const GpuBody &body : m_pView->bodyScratch)
	{
		const GpuAtmosphere &air = body.atmosphere;
		if (air.shell.y == 0.0f || m_pView->frameAir)
			continue;
		const auto seen = [&](std::size_t draw)
		{ return !LaysOwnAir(draw) && SeenThroughAir(air, draws[draw].bounds); };
		m_pView->frameAir = glm::length(glm::vec3{air.centreRadius}) < air.shell.x ||
		                    std::ranges::any_of(std::views::iota(std::size_t{0}, draws.size()), seen);
	}
	constants.haze.air.x = m_pView->frameAir ? 1.0f : 0.0f;
	m_seesAir = m_seesAir || m_pView->frameAir;
	m_pView->frameHaze = m_pView->frameHaze || m_pView->frameAir;
}


void Renderer::PlanFogs(
    FrameUBO &constants, const entt::registry &registry, const CameraView &camera) const
{
	struct Placed
	{
		bool unseen{false};
		double away{0.0};
		entt::entity entity{entt::null};
		float density{0.0f};
	};
	std::vector<Placed> placed;
	for (const auto [entity, fog, world] :
	     registry
	         .view<const Scene::FogComponent, const Scene::WorldTransformComponent>(
	             entt::exclude<Scene::HiddenComponent>)
	         .each())
	{
		const float density = Scene::FogDensityAt(
		    fog, registry.try_get<const Scene::FogLevelComponent>(entity),
		    {m_presentationTime, m_reduceFlashing});
		if (!(density > 0.0f))
			continue;

		Math::DSphere reach = FogBounds(fog, world.matrix);
		reach.centre -= camera.position;
		placed.push_back(
		    {!Intersects(m_pView->frameFrustum, reach),
		     std::max(glm::length(reach.centre) - reach.radius, 0.0), entity, density});
	}
	std::ranges::sort(
	    placed, {}, [](const Placed &one)
	    { return std::tuple{one.unseen, one.away, entt::to_integral(one.entity)}; });
	if (placed.size() > kMostFogs)
		placed.resize(kMostFogs);

	// The programs take them one after another, which of three in each other is not quite the same in
	// another order: so it is one that a camera which moves does not change.
	std::ranges::sort(
	    placed, {},
	    [](const Placed &one) { return std::pair{one.unseen, entt::to_integral(one.entity)}; });
	for (std::size_t index = 0; index < placed.size(); ++index)
	{
		const Placed &one = placed[index];
		constants.fogs.at(index) = PackFog(
		    registry.get<const Scene::FogComponent>(one.entity),
		    registry.get<const Scene::WorldTransformComponent>(one.entity).matrix, camera.position,
		    one.density, m_presentationTime);
		constants.fogCount.x += one.unseen ? 0u : 1u;
	}
	constants.fogCount.y = static_cast<std::uint32_t>(placed.size());
}


void Renderer::PlanUnderwater(FrameUBO &constants, const std::vector<SceneDrawCommand> &draws)
{
	if (!m_pMaterials->HasWater())
		return;
	for (std::size_t draw = 0; draw < draws.size(); ++draw)
	{
		const MaterialBinding *pMaterial = m_pView->drawMaterials[draw];
		if (pMaterial == nullptr || !pMaterial->waves)
			continue;
		const Model &model = *draws[draw].model;
		const GpuUnderwater water = PackUnderwater(
		    pMaterial->water, draws[draw].renderTransform, model.m_bounds.center - model.m_halfSize,
		    model.m_bounds.center + model.m_halfSize, constants.wind.way.w);
		if (water.stops.a == 0.0f)
			continue;
		constants.underwater = water;
		m_pView->frameUnderwater = true;

		// One that fades in has holes yet.
		if (m_pView->drawFades[draw] < 1.0f)
			constants.underwater.deep.a = 0.0f;
	}
}


bool Renderer::LaysOwnAir(std::size_t draw) const
{
	const MaterialBinding *pMaterial = m_pView->drawMaterials[draw];
	return m_pView->drawBodies[draw] != 0 && pMaterial != nullptr && pMaterial->ownAir;
}


void Renderer::RecordHaze(const ViewFrame &frame, VkCommandBuffer commandBuffer) const
{
	if (!m_pView->frameHaze)
		return;
	FullscreenPass pass;
	pass.target = m_pView->targets.sceneColourView;
	pass.extent = m_pView->targets.extent;
	pass.pipeline = m_hazePipeline;
	pass.set = kPostHaze;
	pass.load = true;
	RecordFullscreen(frame, commandBuffer, pass);
}
} // namespace Jettison::Render
