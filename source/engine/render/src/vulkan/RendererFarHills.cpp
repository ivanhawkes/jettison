#include "vulkan/Renderer.h"

#include "vulkan/PassBarriers.h"

#include <memory>
#include <span>
#include <string>
#include <utility>

#include <jettison/profile/Profile.h>
#include <jettison/render/RayTracing.h>
#include <jettison/scene/Components.h>
#include <jettison/scene/Terrain.h>

// The renderer's shadows of far hills (docs/rendering.md, "Shadows of far hills").
namespace Jettison::Render
{
void Renderer::CreateFarHills()
{
	m_farHillsImage = m_pDeviceContext->CreateArrayImage(
	    Geometry::kMostReliefSide, Geometry::kMostReliefSide, FarHills::kLayers, kFarHillsFormat,
	    VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT, "far-hills");
	m_farHillsView = m_pDeviceContext->CreateImageView(
	    m_farHillsImage.handle, kFarHillsFormat, VK_IMAGE_VIEW_TYPE_2D_ARRAY,
	    {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, FarHills::kLayers});
	m_pDeviceContext->SetDebugName(m_farHillsView, "far-hills-view");
}


void Renderer::PlaceFarHills(
    FrameUBO &constants, const entt::registry &sceneRegistry, const CameraView &camera)
{
	const glm::dvec3 towardsSun = m_pView->frameTowardsSun;
	if (towardsSun == glm::dvec3{0.0})
		return;

	// shortcut: the first terrain's alone; a map each if a scene ever has two in sight of each other.
	std::shared_ptr<const Geometry::TerrainRelief> relief;
	glm::dvec3 origin{0.0};
	const auto terrains =
	    sceneRegistry.view<const Scene::TerrainComponent, const Scene::TransformComponent>();
	if (const auto first = terrains.begin(); first != terrains.end())
	{
		relief = terrains.get<const Scene::TerrainComponent>(*first).relief;
		origin = terrains.get<const Scene::TransformComponent>(*first).translation;
	}
	if (IsWindowView())
	{
		ZoneScopedN("render.far-hills");
		m_farHillsFresh |= relief && relief.get() != m_farHills.Relief();
		m_farHillsLayer = m_farHills.Step(relief, towardsSun);
		if (m_farHillsLayer)
		{
			Buffer &staging = m_frames[m_currentFrame].farHills;
			const std::span<const std::byte> texels = m_farHills.Texels();
			if (staging.size < texels.size())
				staging = m_pDeviceContext->CreateBuffer(
				    texels.size(), VK_BUFFER_USAGE_TRANSFER_SRC_BIT, MemoryUse::Upload,
				    "far-hills-" + std::to_string(m_currentFrame));
			m_pDeviceContext->WriteBuffer(staging, texels.data(), texels.size());
		}
	}
	const double reach = m_pView->frameRayShadows ? kRayTracingRange
	                     : m_pView->frameShadows  ? double{m_shadowSettings.distance}
	                                              : 0.0;
	constants.farHills = m_farHills.Placed(origin, camera.position, reach);
}


void Renderer::RecordFarHills(const FrameData &frame, VkCommandBuffer commandBuffer)
{
	if (!m_farHillsLayer && !m_farHillsFresh)
		return;

	// Its own barriers: it is written in few frames and keeps what it holds over the rest, which a
	// declared image does not (PassList).
	constexpr VkImageSubresourceRange kWhole{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, FarHills::kLayers};
	constexpr VkPipelineStageFlags2 kReaders = VK_PIPELINE_STAGE_2_VERTEX_SHADER_BIT |
	                                           VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT |
	                                           VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT;
	const bool fresh = std::exchange(m_farHillsFresh, false);
	RecordImageBarrier(
	    commandBuffer, m_farHillsImage.handle, kWhole,
	    fresh ? VK_IMAGE_LAYOUT_UNDEFINED : VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
	    VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, kReaders, VK_ACCESS_2_NONE,
	    VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT);
	if (fresh)
	{
		// No shadow past the edge of a terrain smaller than the image.
		constexpr VkClearColorValue kNone{};
		vkCmdClearColorImage(
		    commandBuffer, m_farHillsImage.handle, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &kNone, 1,
		    &kWhole);
		RecordImageBarrier(
		    commandBuffer, m_farHillsImage.handle, kWhole, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
		    VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT,
		    VK_ACCESS_2_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT,
		    VK_ACCESS_2_TRANSFER_WRITE_BIT);
	}
	if (m_farHillsLayer)
	{
		VkBufferImageCopy copy{};
		copy.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, *m_farHillsLayer, 1};
		copy.imageExtent = {m_farHills.Relief()->columns, m_farHills.Relief()->rows, 1};
		vkCmdCopyBufferToImage(
		    commandBuffer, frame.farHills.handle, m_farHillsImage.handle,
		    VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &copy);
	}
	RecordImageBarrier(
	    commandBuffer, m_farHillsImage.handle, kWhole, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
	    VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT,
	    VK_ACCESS_2_TRANSFER_WRITE_BIT, kReaders, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
	m_farHillsLayer.reset();
}
} // namespace Jettison::Render
