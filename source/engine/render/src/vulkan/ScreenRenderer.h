#pragma once

#include <vulkan/vulkan.h>

#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <vector>

#include <jettison/render/Screen.h>

#include "vulkan/DeviceContext.h"
#include "vulkan/Owned.h"
#include "vulkan/PipelineCache.h"

namespace Jettison::Render
{
class MaterialCache;
class OverlayRenderer;
struct OverlayPrograms;

// The screens in the world on the device (docs/rendering.md, "A screen in the world"): an image for
// each, with every level, in an element of the material cache's texture table, drawn again from its
// overlay only in a frame whose view has it and whose revision is not the one it shows.
//
// Destroyed once no frame in flight reads what it holds, and before the material cache.
class ScreenRenderer
{
  public:
	ScreenRenderer(
	    std::shared_ptr<DeviceContext> pDeviceContext, PipelineCache &pipelines,
	    MaterialCache &materials, std::uint32_t framesInFlight);

	ScreenRenderer(const ScreenRenderer &) = delete;

	ScreenRenderer &operator=(const ScreenRenderer &) = delete;

	~ScreenRenderer();

	// Once a frame, after the material cache's BeginFrame and before the frame's materials resolve: an
	// image is made for each screen new to the list, and those of the screens gone from it wait out the
	// frames in flight. One whose image cannot be made is logged, and is off.
	void Follow(std::span<const ScreenSource> sources, std::uint64_t frameNumber);

	// Its image's element of the texture table, kNoTexture for a screen that is off: gone, or with no
	// image.
	std::uint32_t Element(Scene::ScreenHandle screen) const;

	// After the frame's draws are chosen, with the elements of the screens they show: picks the screens
	// the frame draws again, and returns how many.
	std::uint32_t Prepare(std::uint32_t slot, std::span<const std::uint32_t> seen);

	// Every screen's image is stale, whatever its revision: each is drawn again in the next frame whose
	// view has it.
	void DrawAgain();

	// Outside any rendering, before anything in the frame samples them.
	void Record(VkCommandBuffer commandBuffer, std::uint32_t slot) const;

  private:
	struct Target;
	struct Retired;

	Target Make(const ScreenSource &source);

	void RecordOne(VkCommandBuffer commandBuffer, std::uint32_t slot, const Target &target) const;

	std::shared_ptr<DeviceContext> m_pDeviceContext;
	PipelineCache &m_pipelines;
	MaterialCache &m_materials;
	std::uint32_t m_framesInFlight{0};

	// Made with the first screen, so a game with none builds none of it.
	std::shared_ptr<const OverlayPrograms> m_pPrograms;
	std::vector<Target> m_targets;
	std::vector<Retired> m_retired;

	// The targets the frame draws again, none from Follow until Prepare.
	std::vector<std::size_t> m_drawing;
};
} // namespace Jettison::Render
