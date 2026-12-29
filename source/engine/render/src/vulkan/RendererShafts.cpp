#include "vulkan/Renderer.h"

#include "vulkan/MaterialCache.h"
#include "vulkan/RayScene.h"
#include "vulkan/ShaftGrid.h"

#include <optional>
#include <utility>

#include <jettison/render/Camera.h>
#include <jettison/render/LightShafts.h>
#include <jettison/render/RayTracing.h>
#include <jettison/scene/Components.h>

// The renderer's light shafts (docs/rendering.md, "Light shafts").
namespace Jettison::Render
{
namespace
{
// What the grid's history goes by, so that a room's goes with what the room is in: an entity's space,
// or the world's for null.
struct Reference
{
	entt::entity entity{entt::null};
	glm::dmat4 world{1.0};
};


// The lit haze's own; else what the first of the lit fogs is under, for a fog itself may drift and
// swell among walls that stand still. None with nothing to light.
std::optional<Reference> ReferenceOf(const entt::registry &registry)
{
	const auto hazes = registry.view<const Scene::HazeComponent, const Scene::WorldTransformComponent>(
	    entt::exclude<Scene::HiddenComponent>);
	for (const auto [entity, haze, world] : hazes.each())
		if (haze.density > 0.0f && haze.albedo != glm::vec3{0.0f})
			return Reference{entity, world.matrix};
	entt::entity first = entt::null;
	const auto fogs = registry.view<const Scene::FogComponent, const Scene::WorldTransformComponent>(
	    entt::exclude<Scene::HiddenComponent>);
	for (const auto [entity, fog, world] : fogs.each())
		if (fog.density > 0.0f && fog.albedo != glm::vec3{0.0f} &&
		    (first == entt::null || entity < first))
			first = entity;
	if (first == entt::null)
		return std::nullopt;
	entt::entity under = first;
	while (const auto *pParent = registry.try_get<const Scene::ParentComponent>(under))
		under = pParent->entity;
	const auto *pWorld = registry.try_get<const Scene::WorldTransformComponent>(under);
	return under == first || pWorld == nullptr ? Reference{} : Reference{under, pWorld->matrix};
}
} // namespace


bool Renderer::WantsShafts(const entt::registry &registry) const
{
	if (m_lightShafts == LightShafts::Off)
		return false;
	for (const auto [entity, haze] : registry.view<const Scene::HazeComponent>().each())
		if (haze.density > 0.0f && haze.albedo != glm::vec3{0.0f})
			return true;
	for (const auto [entity, fog] : registry.view<const Scene::FogComponent>().each())
		if (fog.density > 0.0f && fog.albedo != glm::vec3{0.0f})
			return true;
	return false;
}


void Renderer::PlaceShafts(const entt::registry &registry)
{
	// The window's two halves each have a grid. A camera's picture on a screen has none, which would
	// cost what the window's does for a few pixels: its haze is seen by its own light.
	const bool wants =
	    (IsWindowView() || m_pView->half) && m_pShaftPrograms->Made() && WantsShafts(registry);
	const glm::uvec3 cells = wants ? ShaftCellsOf(m_lightShafts) : glm::uvec3{0};
	if (cells == (m_pView->pShafts ? m_pView->pShafts->Cells() : glm::uvec3{0}))
		return;
	if (m_pDeviceContext->WaitIdle() != VK_SUCCESS)
		throw std::runtime_error(
		    "failed to wait for the device before its light shafts are made again");
	m_pView->pShafts.reset();
	if (wants)
		m_pView->pShafts = std::make_unique<ShaftGrid>(*m_pShaftPrograms, cells);
	m_pView->frameShafts = false;
	for (ViewFrame &frame : m_pView->frames)
		WriteFrameSet(frame);
}


void Renderer::PlanShafts(FrameUBO &constants, const entt::registry &registry)
{
	const bool lastShafts = std::exchange(m_pView->frameShafts, false);
	if (!m_pView->pShafts || !m_pView->frameHaze)
		return;
	for (const auto [entity, sun] : registry.view<const Scene::SunComponent>().each())
		constants.haze.air.z = sun.haze;
	const std::optional<Reference> reference = ReferenceOf(registry);
	if (!reference)
		return;
	glm::dmat4 toReference{1.0};
	if (glm::determinant(reference->world) != 0.0)
		toReference = glm::inverse(reference->world);
	const CameraView &camera = m_pView->frameView.camera;
	const glm::dmat4 render = glm::translate(glm::dmat4{1.0}, camera.position);
	const bool same = std::exchange(m_pView->shaftsGoBy, reference->entity) == reference->entity;
	const bool goesOn = lastShafts && m_pView->frameHistory && same;
	m_pView->shaftsPush = {
	    glm::mat4{m_pView->shaftsClip * toReference * render}, glm::vec4{goesOn ? 1.0f : 0.0f}};
	m_pView->shaftsClip = glm::dmat4{m_pView->frameView.projection} *
	                      glm::dmat4{RenderViewMatrix(camera)} * glm::inverse(render) *
	                      glm::inverse(toReference);
	constants.haze.albedo.a = 1.0f;
	constants.haze.cells = glm::vec4{
	    glm::vec3{m_pView->pShafts->Cells()}, static_cast<float>(m_pView->jitterIndex % kShaftsTurns)};
	m_pView->frameShafts = true;
}


void Renderer::RecordShafts(const ViewFrame &frame, VkCommandBuffer commandBuffer)
{
	if (!m_pView->frameShafts)
		return;
	m_pView->pShafts->Record(
	    commandBuffer, frame.frameSet, m_pMaterials->GetTextureSet(),
	    m_pView->frameRayShadows ? m_pRays->Set(m_currentFrame) : VK_NULL_HANDLE, m_pView->turn,
	    m_pView->shaftsPush);
}
} // namespace Jettison::Render
