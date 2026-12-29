#include "vulkan/Renderer.h"

#include "vulkan/MaterialCache.h"

#include <algorithm>
#include <ranges>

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
