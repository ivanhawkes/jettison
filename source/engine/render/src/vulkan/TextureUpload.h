#pragma once

#include <vulkan/vulkan.h>

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include <jettison/core/Bytes.h>
#include <jettison/math/Integer.h>
#include <jettison/render/ColourGrade.h>
#include <jettison/render/Texture.h>

#include "vulkan/DeviceContext.h"
#include "vulkan/Owned.h"

namespace Jettison::Render
{
VkFormat ToVkFormat(TextureFormat format);

// A decoded texture made a device-local image with every level it has, and its view, through a
// staging buffer and a submission waited on, so it is ready to sample when this returns. Throws
// std::runtime_error naming the texture for one the device does not sample (BC7 without block
// compression) or one with no texels, and leaves image and view empty when it throws. For what a frame
// under way may ask for, as the overlay's textures are; materials' are staged (TextureStaging).
void UploadTexture(
    DeviceContext &deviceContext, const TextureData &data, const std::string &name, Image &image,
    Owned<VkImageView> &view);

// The copy of a staging buffer's regions into an image's levels.
struct ImageCopy
{
	VkImage image{VK_NULL_HANDLE};
	std::uint32_t levels{1};
	std::vector<VkBufferImageCopy> regions;
};

// Textures made between frames, whose levels the next frame's command buffer copies in, so that no
// texture waits for the queue. One buffer, made on first use and kept, holds an area for what a frame
// copies and one for each frame in flight.
class TextureStaging
{
  public:
	// What a frame copies at the most: a 4096 x 4096 texture in BC7 with every level is 21.3 MiB.
	static constexpr VkDeviceSize kAreaBytes = 24 * Core::kMebibyte;

	TextureStaging(DeviceContext &deviceContext, std::uint32_t framesInFlight)
	    : m_deviceContext{deviceContext}, m_areas{framesInFlight + 1}
	{
	}

	// Whether the next frame has room for a texture of so many bytes.
	bool Fits(std::size_t bytes) const
	{
		return Math::AlignUp(m_used, kAlignment) + bytes <= kAreaBytes;
	}

	bool Staged() const
	{
		return !m_copies.empty();
	}

	// UploadTexture, but the levels are in the image once a command buffer with Record has run. One the
	// next frame has no room for waits for the queue, with what is staged before it.
	void Stage(
	    const TextureData &data, const std::string &name, Image &image, Owned<VkImageView> &view);

	// Takes back an image's copy where it is not recorded yet: called before the image goes, which it
	// then may at once.
	void Drop(VkImage image);

	// The staged copies, ahead of every read of the images, and the next area taken: once a frame,
	// whose slot's fence has been waited on.
	void Record(VkCommandBuffer commandBuffer);

  private:
	// Past any alignment a device asks of a copy's offset or prefers.
	static constexpr VkDeviceSize kAlignment = 256;

	DeviceContext &m_deviceContext;
	std::uint32_t m_areas;
	std::uint32_t m_area{0};

	// Of the area.
	VkDeviceSize m_used{0};
	Buffer m_buffer;
	std::vector<ImageCopy> m_copies;
};

// A colour grade's table made a device-local 3D image of half floats, an entry a texel, and its view,
// and the staging buffer returned holding its entries. Nothing is submitted: the image holds the table
// once a command buffer with RecordGradeCopy has run, and the buffer is kept until then. Leaves image
// and view empty when it throws.
Buffer StageGrade(
    DeviceContext &deviceContext, const ColourLut &lut, const std::string &name, Image &image,
    Owned<VkImageView> &view);

// The staged entries of a table of size entries a side copied into its image, which moves from
// undefined to sampled by a shader, ordered before every later read on the queue.
void RecordGradeCopy(
    VkCommandBuffer commandBuffer, const Buffer &staging, VkImage image, std::uint32_t size);
} // namespace Jettison::Render
