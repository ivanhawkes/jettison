#pragma once

#include <glm/glm.hpp>
#include <vulkan/vulkan.h>

#include <cstdint>
#include <functional>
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

// From a picture's luma, blue difference, red difference and 1, each as an 8-bit plane sampled from 0
// to 1, to its encoded red, green and blue: the matrix screen_picture.frag multiplies by.
glm::mat4 PictureToRgb(ColourMatrix matrix, bool fullRange);

// Where a picture of that size shows on a screen of that size: as large as it fits, centred, the rest
// black. Its corner and size in pixels, x and y then width and height.
glm::vec4 FitPicture(VkExtent2D screen, std::uint32_t width, std::uint32_t height);

// The screens in the world on the device (docs/rendering.md, "A screen in the world"): an image for
// each, with every level, in an element of the material cache's texture table, drawn again from its
// overlay only in a frame whose view has it and whose revision is not the one it shows.
//
// Destroyed once no frame in flight reads what it holds, and before the material cache.
class ScreenRenderer
{
  public:
	// The images', which is encoded as it is written.
	static constexpr VkFormat kFormat = VK_FORMAT_R8G8B8A8_SRGB;

	// Asks for its pipelines, which are waited for before a frame draws (PipelineCache::Require).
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

	// Its image, whole; null for a screen that is off.
	VkImageView View(Scene::ScreenHandle screen) const;

	// After Follow: the screens that a view of the scene draws onto (docs/rendering.md, "Views"), which
	// Prepare leaves alone once they have been drawn at all. One that is no longer among them is drawn
	// again from its overlay.
	void SetViews(std::span<const Scene::ScreenHandle> screens);

	// A view is drawn onto a screen this frame, which has been drawn before: its overlay is made ready,
	// to go over the view's picture.
	void PrepareView(std::uint32_t slot, Scene::ScreenHandle screen);

	// After the frame's draws are chosen, with the elements of the screens they show: picks the screens
	// the frame draws again, and returns how many.
	std::uint32_t Prepare(std::uint32_t slot, std::span<const std::uint32_t> seen);

	// Whether the screen of that element of the texture table shows another picture than in the last
	// frame.
	bool Draws(std::uint32_t element) const;

	// Every screen's image is stale, whatever its revision: each is drawn again in the next frame whose
	// view has it.
	void DrawAgain();

	// The screens the last Prepare's view had, whether drawn again or not.
	const std::vector<Scene::ScreenHandle> &Seen() const
	{
		return m_seen;
	}

	// Outside any rendering, before anything in the frame samples them.
	void Record(VkCommandBuffer commandBuffer, std::uint32_t slot) const;

	// Outside any rendering, after everything in the frame that samples it: what `under` draws, in one
	// over the whole screen with kFormat's colour and the UI's stencil, and the overlay over it.
	void RecordView(
	    VkCommandBuffer commandBuffer, std::uint32_t slot, Scene::ScreenHandle screen,
	    const std::function<void()> &under) const;

  private:
	struct Target;
	struct Retired;
	struct Planes;
	struct PicturePrograms;

	void MakePicturePrograms();

	Target Make(const ScreenSource &source);

	// The target's picture copied into its planes' staging for the slot, the planes made at its size
	// first; throws std::runtime_error when they cannot be.
	void PreparePicture(std::uint32_t slot, Target &target);

	std::unique_ptr<Planes> MakePlanes(
	    std::uint32_t width, std::uint32_t height, const std::string &name);

	// Under the overlay, what `under` draws, or without one the target's picture, if it has one.
	void RecordOne(
	    VkCommandBuffer commandBuffer, std::uint32_t slot, const Target &target,
	    const std::function<void()> &under = {}) const;

	// Outside any rendering: the slot's staging copied into the planes, left for the fragment stage.
	void RecordUpload(VkCommandBuffer commandBuffer, std::uint32_t slot, const Planes &planes) const;

	// Inside the screen's rendering, over the black: the picture fitted.
	void RecordPicture(VkCommandBuffer commandBuffer, const Target &target, VkExtent2D extent) const;

	std::shared_ptr<DeviceContext> m_pDeviceContext;
	PipelineCache &m_pipelines;
	MaterialCache &m_materials;
	std::uint32_t m_framesInFlight{0};

	// The overlay's programs in the screens' formats, and the pictures' own: asked for at the start, so
	// that the first screen's frame waits for none.
	std::shared_ptr<const OverlayPrograms> m_pPrograms;
	std::unique_ptr<PicturePrograms> m_pPictures;
	std::vector<Target> m_targets;
	std::vector<Retired> m_retired;

	// Planes a target's pictures outgrew, by the frame they were let go in.
	std::vector<std::pair<std::uint64_t, std::unique_ptr<Planes>>> m_retiredPlanes;
	std::uint64_t m_frameNumber{0};
	std::vector<Scene::ScreenHandle> m_seen;

	// Where a picture's rows are gathered before they go to a staging buffer.
	std::vector<std::byte> m_rows;

	// The targets the frame draws again, none from Follow until Prepare.
	std::vector<std::size_t> m_drawing;
};
} // namespace Jettison::Render
