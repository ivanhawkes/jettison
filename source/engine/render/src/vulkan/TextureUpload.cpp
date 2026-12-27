#include "vulkan/TextureUpload.h"

#include <cstdint>
#include <format>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include <glm/gtc/packing.hpp>

#include <jettison/core/Bytes.h>
#include <jettison/profile/FrameEvents.h>

#include "vulkan/PassBarriers.h"

namespace Jettison::Render
{
namespace
{
// The staging buffer's regions copied into the image, its levels from undefined to transfer and then
// to sampled by the fragment stage.
void RecordCopyToImage(
    VkCommandBuffer commandBuffer, const Buffer &staging, VkImage image, uint32_t levels,
    const std::vector<VkBufferImageCopy> &regions)
{
	RecordImageBarrier(
	    commandBuffer, image, {VK_IMAGE_ASPECT_COLOR_BIT, 0, levels, 0, 1}, VK_IMAGE_LAYOUT_UNDEFINED,
	    VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_PIPELINE_STAGE_2_NONE, VK_ACCESS_2_NONE,
	    VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT);

	vkCmdCopyBufferToImage(
	    commandBuffer, staging.handle, image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
	    static_cast<uint32_t>(regions.size()), regions.data());

	RecordImageBarrier(
	    commandBuffer, image, {VK_IMAGE_ASPECT_COLOR_BIT, 0, levels, 0, 1},
	    VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
	    VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT,
	    VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
}


// As RecordCopyToImage, in one submission waited on.
void CopyToImage(
    DeviceContext &deviceContext, const Buffer &staging, const Image &image, uint32_t levels,
    const std::vector<VkBufferImageCopy> &regions)
{
	Owned<VkCommandBuffer> commandBuffer = deviceContext.BeginSingleTimeCommands();
	RecordCopyToImage(commandBuffer, staging, image.handle, levels, regions);

	// Waits for the queue, so the staging buffer is free to go after it.
	deviceContext.EndSingleTimeCommands(std::move(commandBuffer));
}
} // namespace


VkFormat ToVkFormat(TextureFormat format)
{
	switch (format)
	{
		case TextureFormat::Rgba8Unorm: return VK_FORMAT_R8G8B8A8_UNORM;
		case TextureFormat::Rgba8Srgb: return VK_FORMAT_R8G8B8A8_SRGB;
		case TextureFormat::Bc7Unorm: return VK_FORMAT_BC7_UNORM_BLOCK;
		case TextureFormat::Bc7Srgb: return VK_FORMAT_BC7_SRGB_BLOCK;
		case TextureFormat::Rgba16Float: return VK_FORMAT_R16G16B16A16_SFLOAT;
	}
	return VK_FORMAT_UNDEFINED;
}


void UploadTexture(
    DeviceContext &deviceContext, const TextureData &data, const std::string &name, Image &image,
    Owned<VkImageView> &view)
{
	const VkFormat format = ToVkFormat(data.format);
	if (IsBlockCompressed(data.format) && !deviceContext.HasBlockCompression())
		throw std::runtime_error("Texture '" + name + "' is BC7, which the device does not sample");
	const auto levels = static_cast<uint32_t>(data.levels.size());
	if (levels == 0 || data.bytes.empty())
		throw std::runtime_error("Texture '" + name + "' has no texels to upload");
	const std::string what = std::format(
	    "{} [{:.1f} MiB]", name,
	    static_cast<double>(data.bytes.size()) / static_cast<double>(Core::kMebibyte));
	const Profile::ScopedEvent event{"textures", what};

	Buffer staging = deviceContext.CreateBuffer(
	    data.bytes.size(), VK_BUFFER_USAGE_TRANSFER_SRC_BIT, MemoryUse::Upload, name + "-staging");
	try
	{
		deviceContext.WriteBuffer(staging, data.bytes.data(), data.bytes.size());
		image = deviceContext.CreateImage(
		    data.width, data.height, levels, format, VK_IMAGE_TILING_OPTIMAL,
		    VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT, name);

		std::vector<VkBufferImageCopy> regions;
		regions.reserve(levels);
		for (uint32_t level = 0; level < levels; ++level)
		{
			VkBufferImageCopy region{};
			region.bufferOffset = data.levels[level].offset;
			region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, level, 0, 1};
			region.imageExtent = {data.levels[level].width, data.levels[level].height, 1};
			regions.push_back(region);
		}
		CopyToImage(deviceContext, staging, image, levels, regions);

		view = deviceContext.CreateImageView(image.handle, format, VK_IMAGE_ASPECT_COLOR_BIT, levels);
		deviceContext.SetDebugName(view, name + "-view");
	}
	catch (...)
	{
		view = {};
		image = {};
		throw;
	}
}


Buffer StageGrade(
    DeviceContext &deviceContext, const ColourLut &lut, const std::string &name, Image &image,
    Owned<VkImageView> &view)
{
	constexpr VkFormat kFormat = VK_FORMAT_R16G16B16A16_SFLOAT;
	std::vector<std::uint16_t> texels;
	texels.reserve(lut.values.size() * 4);
	for (const glm::vec3 &value : lut.values)
		for (const float channel : {value.x, value.y, value.z, 1.0f})
			texels.push_back(glm::packHalf1x16(channel));
	const VkDeviceSize bytes = texels.size() * sizeof(std::uint16_t);

	Buffer staging = deviceContext.CreateBuffer(
	    bytes, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, MemoryUse::Upload, name + "-staging");
	try
	{
		deviceContext.WriteBuffer(staging, texels.data(), bytes);
		image = deviceContext.CreateVolumeImage(
		    lut.size, kFormat, VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT, name);
		view = deviceContext.CreateImageView(
		    image.handle, kFormat, VK_IMAGE_VIEW_TYPE_3D, {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1});
		deviceContext.SetDebugName(view, name + "-view");
	}
	catch (...)
	{
		view = {};
		image = {};
		throw;
	}
	return staging;
}


void RecordGradeCopy(
    VkCommandBuffer commandBuffer, const Buffer &staging, VkImage image, std::uint32_t size)
{
	VkBufferImageCopy region{};
	region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
	region.imageExtent = {size, size, size};
	RecordCopyToImage(commandBuffer, staging, image, 1, {region});
}
} // namespace Jettison::Render
