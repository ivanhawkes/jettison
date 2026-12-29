#include "vulkan/Renderer.h"

#include <algorithm>
#include <ranges>
#include <tuple>

#include <jettison/math/Integer.h>
#include <jettison/math/Intersect.h>
#include <jettison/render/RayTracing.h>
#include <jettison/scene/Components.h>

#include "vulkan/MaterialCache.h"
#include "vulkan/PipelineCache.h"

// The renderer's decals (docs/rendering.md, "Decals").
namespace Jettison::Render
{
void Renderer::ResolveDecals(const entt::registry &registry, double time)
{
	// Each material placed once a frame, in view or not, so that one the camera turns to is in.
	m_decalMaterials.clear();
	for (const auto [entity, decal] :
	     registry.view<const Scene::DecalComponent>(entt::exclude<Scene::HiddenComponent>).each())
		if (!m_decalMaterials.contains(decal.material))
			m_decalMaterials.emplace(
			    decal.material, m_pMaterials->ResolveDecal(decal.material, time, m_materialParameters));
}


void Renderer::WriteDecals(ViewFrame &frame, const entt::registry &registry, const CameraView &camera)
{
	m_decalsSeen.clear();
	// What light a probe's ray brings back is by the decals too, whether or not mirrors are by rays.
	const bool hits = m_paths.rayReflections.enabled || m_frameTracesProbes;
	for (const auto [entity, decal, world] :
	     registry
	         .view<const Scene::DecalComponent, const Scene::WorldTransformComponent>(
	             entt::exclude<Scene::HiddenComponent>)
	         .each())
	{
		// Loading, or refused, which was logged.
		const auto material = m_decalMaterials.find(decal.material);
		if (material == m_decalMaterials.end() || !material->second)
			continue;
		const glm::dmat3 half{world.matrix};
		if (glm::determinant(half) == 0.0)
			continue;
		const glm::dvec3 lengths{glm::length(half[0]), glm::length(half[1]), glm::length(half[2])};
		const Math::DSphere reach{glm::dvec3{world.matrix[3]} - camera.position, glm::length(lengths)};

		// Nor is it seen in a flat mirror, to which and back is no shorter a way.
		if (!m_frameTracesProbes &&
		    TooSmallToSee(std::min(lengths.x, lengths.y), reach, m_pView->frameLods, kDetailPixels))
			continue;
		DecalSeen seen;
		seen.inView = !BeyondClusters(
		                  reach.centre, reach.radius, glm::dvec3{m_pView->frameFrustum.planes[0]},
		                  double{m_pView->frameClusterView.range}) &&
		              Intersects(m_pView->frameFrustum, reach) &&
		              std::ranges::none_of(
		                  m_pView->occluders,
		                  [&](const HorizonOccluder &occluder) { return Occludes(occluder, reach); });
		seen.mirrored = hits && glm::length(reach.centre) - reach.radius < kRayTracingRange;
		if (!seen.inView && !seen.mirrored)
			continue;
		const auto *pLaid = registry.try_get<const Scene::LaidDecalComponent>(entity);
		seen.order = {decal.order, pLaid != nullptr ? pLaid->number : 0, entt::to_entity(entity)};
		seen.gpu = PackDecal(world.matrix, camera.position);
		seen.gpu.laid = {decal.repeats, pLaid != nullptr ? pLaid->shows : 1.0f, 0.0f};
		seen.gpu.material.x = *material->second;
		seen.reach.centre = glm::vec3{reach.centre};
		seen.reach.extent = glm::vec3{glm::abs(half[0]) + glm::abs(half[1]) + glm::abs(half[2])};
		m_decalsSeen.push_back(seen);
	}
	std::ranges::sort(m_decalsSeen, {}, &DecalSeen::order);

	m_decalScratch.clear();
	for (const DecalSeen &seen : m_decalsSeen | std::views::filter(&DecalSeen::inView))
		m_decalScratch.push_back(seen.gpu);
	m_pView->frameDecals = static_cast<std::uint32_t>(m_decalScratch.size());
	m_decalReaches.clear();
	for (const DecalSeen &seen : m_decalsSeen | std::views::filter(&DecalSeen::mirrored))
	{
		m_decalScratch.push_back(seen.gpu);
		m_decalReaches.push_back(seen.reach);
	}
	const GpuDecalHead head{
	    .inView = m_pView->frameDecals,
	    .mirrored = static_cast<std::uint32_t>(m_decalScratch.size()) - m_pView->frameDecals};
	const VkDeviceSize bytes = m_decalScratch.size() * sizeof(GpuDecal);
	EnsureCapacity(frame.decals, sizeof(head) + bytes, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, "decals");
	m_pDeviceContext->WriteBuffer(frame.decals, &head, sizeof(head));
	if (bytes != 0)
		m_pDeviceContext->WriteBuffer(frame.decals, m_decalScratch.data(), bytes, sizeof(head));
	m_frameStats.decals = m_pView->frameDecals;
	if (m_decalReaches.empty())
		return;
	const GpuDecalSlabs slabs = SlabDecals(m_decalReaches, m_decalSlabBits);
	const VkDeviceSize bits = m_decalSlabBits.size() * sizeof(std::uint32_t);
	EnsureCapacity(
	    frame.decalSlabs, sizeof(slabs) + bits, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, "decal-slabs");
	m_pDeviceContext->WriteBuffer(frame.decalSlabs, &slabs, sizeof(slabs));
	m_pDeviceContext->WriteBuffer(frame.decalSlabs, m_decalSlabBits.data(), bits, sizeof(slabs));
}


void Renderer::RecordClusterDecals(const ViewFrame &frame, VkCommandBuffer commandBuffer) const
{
	if (m_pView->frameDecals == 0)
		return;
	vkCmdBindPipeline(commandBuffer, VK_PIPELINE_BIND_POINT_COMPUTE, m_clusterDecalsPipeline);
	vkCmdBindDescriptorSets(
	    commandBuffer, VK_PIPELINE_BIND_POINT_COMPUTE, m_clusterLayout, 0, 1, &frame.frameSet, 0,
	    nullptr);
	vkCmdDispatch(commandBuffer, Math::DivideUp<std::uint32_t>(kClusterCount, kClusterGroupSize), 1, 1);
}
} // namespace Jettison::Render
