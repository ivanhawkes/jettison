#include "vulkan/TextureUpload.h"

#include <cstdint>
#include <format>
#include <span>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include <glm/gtc/packing.hpp>

#include <jettison/core/Bytes.h>
#include <jettison/profile/FrameEvents.h>

namespace Jettison::Render
{
namespace
{
// The stages that sample a texture: those the texture table is bound for, and the output pass's.
constexpr VkPipelineStageFlags2 kSampledBy = VK_PIPELINE_STAGE_2_VERTEX_SHADER_BIT |
                                             VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT |
                                             VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT;


VkImageMemoryBarrier2 WholeImage(const ImageCopy &copy, VkImageLayout from, VkImageLayout to)
{
	VkImageMemoryBarrier2 barrier{};
	barrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2;
	barrier.oldLayout = from;
	barrier.newLayout = to;
	barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
	barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
	barrier.image = copy.image;
	barrier.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, copy.levels, 0, 1};
	return barrier;
}


void RecordBarriers(VkCommandBuffer commandBuffer, std::span<const VkImageMemoryBarrier2> barriers)
{
	VkDependencyInfo dependency{};
	dependency.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO;
	dependency.imageMemoryBarrierCount = static_cast<std::uint32_t>(barriers.size());
	dependency.pImageMemoryBarriers = barriers.data();
	vkCmdPipelineBarrier2(commandBuffer, &dependency);
}


// The staging buffer's regions copied into the images, their levels from undefined to transfer and then
// to sampled. The barriers are the images' together, so the copies run beside each other.
void RecordCopiesToImages(
    VkCommandBuffer commandBuffer, VkBuffer staging, std::span<const ImageCopy> copies)
{
	std::vector<VkImageMemoryBarrier2> barriers;
	barriers.reserve(copies.size());
	for (const ImageCopy &copy : copies)
	{
		VkImageMemoryBarrier2 &barrier = barriers.emplace_back(
		    WholeImage(copy, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL));
		barrier.dstStageMask = VK_PIPELINE_STAGE_2_COPY_BIT;
		barrier.dstAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
	}
	RecordBarriers(commandBuffer, barriers);
	for (const ImageCopy &copy : copies)
		vkCmdCopyBufferToImage(
		    commandBuffer, staging, copy.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
		    static_cast<std::uint32_t>(copy.regions.size()), copy.regions.data());
	barriers.clear();
	for (const ImageCopy &copy : copies)
	{
		VkImageMemoryBarrier2 &barrier = barriers.emplace_back(WholeImage(
		    copy, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL));
		barrier.srcStageMask = VK_PIPELINE_STAGE_2_COPY_BIT;
		barrier.srcAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
		barrier.dstStageMask = kSampledBy;
		barrier.dstAccessMask = VK_ACCESS_2_SHADER_SAMPLED_READ_BIT;
	}
	RecordBarriers(commandBuffer, barriers);
}


// As RecordCopiesToImages, in one submission waited on, so the staging buffer is free to go after it.
void CopyToImages(DeviceContext &deviceContext, VkBuffer staging, std::span<const ImageCopy> copies)
{
	Owned<VkCommandBuffer> commandBuffer = deviceContext.BeginSingleTimeCommands();
	RecordCopiesToImages(commandBuffer, staging, copies);
	deviceContext.EndSingleTimeCommands(std::move(commandBuffer));
}


std::string EventName(const TextureData &data, const std::string &name)
{
	return std::format(
	    "{} [{:.1f} MiB]", name,
	    static_cast<double>(data.bytes.size()) / static_cast<double>(Core::kMebibyte));
}


// The texture's image and view, with nothing in them, and the copy that fills them from a staging
// buffer that holds its bytes from offset on. Throws as UploadTexture does.
ImageCopy MakeTexture(
    DeviceContext &deviceContext, const TextureData &data, const std::string &name, VkDeviceSize offset,
    Image &image, Owned<VkImageView> &view)
{
	const VkFormat format = ToVkFormat(data.format);
	if (IsBlockCompressed(data.format) && !deviceContext.HasBlockCompression())
		throw std::runtime_error("Texture '" + name + "' is BC7, which the device does not sample");
	ImageCopy copy;
	copy.levels = static_cast<std::uint32_t>(data.levels.size());
	if (copy.levels == 0 || data.bytes.empty())
		throw std::runtime_error("Texture '" + name + "' has no texels to upload");
	copy.regions.reserve(copy.levels);
	for (std::uint32_t level = 0; level < copy.levels; ++level)
	{
		VkBufferImageCopy region{};
		region.bufferOffset = offset + data.levels[level].offset;
		region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, level, 0, 1};
		region.imageExtent = {data.levels[level].width, data.levels[level].height, 1};
		copy.regions.push_back(region);
	}
	image = deviceContext.CreateImage(
	    data.width, data.height, copy.levels, format, VK_IMAGE_TILING_OPTIMAL,
	    VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT, name);
	copy.image = image.handle;
	try
	{
		view =
		    deviceContext.CreateImageView(image.handle, format, VK_IMAGE_ASPECT_COLOR_BIT, copy.levels);
	}
	catch (...)
	{
		image = {};
		throw;
	}
	deviceContext.SetDebugName(view, name + "-view");
	return copy;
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
	const std::string what = EventName(data, name);
	const Profile::ScopedEvent event{"textures", what};
	const ImageCopy copy = MakeTexture(deviceContext, data, name, 0, image, view);
	try
	{
		const Buffer staging = deviceContext.CreateBuffer(
		    data.bytes.size(), VK_BUFFER_USAGE_TRANSFER_SRC_BIT, MemoryUse::Upload, name + "-staging");
		deviceContext.WriteBuffer(staging, data.bytes.data(), data.bytes.size());
		CopyToImages(deviceContext, staging.handle, std::span{&copy, 1});
	}
	catch (...)
	{
		view = {};
		image = {};
		throw;
	}
}


void TextureStaging::Stage(
    const TextureData &data, const std::string &name, Image &image, Owned<VkImageView> &view)
{
	if (data.bytes.size() > kAreaBytes)
		return UploadTexture(m_deviceContext, data, name, image, view);
	const std::string what = EventName(data, name);
	const Profile::ScopedEvent event{"textures", what};
	if (m_buffer.handle == VK_NULL_HANDLE)
		m_buffer = m_deviceContext.CreateBuffer(
		    m_areas * kAreaBytes, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, MemoryUse::Upload,
		    "texture-staging");
	if (!Fits(data.bytes.size()))
	{
		if (!m_copies.empty())
			CopyToImages(m_deviceContext, m_buffer.handle, m_copies);
		m_copies.clear();
		m_used = 0;
	}
	const VkDeviceSize start = Math::AlignUp(m_used, kAlignment);
	const VkDeviceSize offset = (m_area * kAreaBytes) + start;
	m_deviceContext.WriteBuffer(m_buffer, data.bytes.data(), data.bytes.size(), offset);
	m_copies.push_back(MakeTexture(m_deviceContext, data, name, offset, image, view));
	m_used = start + data.bytes.size();
}


void TextureStaging::Drop(VkImage image)
{
	std::erase_if(m_copies, [image](const ImageCopy &copy) { return copy.image == image; });
}


void TextureStaging::Record(VkCommandBuffer commandBuffer)
{
	if (!m_copies.empty())
		RecordCopiesToImages(commandBuffer, m_buffer.handle, m_copies);
	m_copies.clear();
	m_used = 0;
	m_area = (m_area + 1) % m_areas;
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
		    {lut.size, lut.size, lut.size}, kFormat,
		    VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT, name);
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
	const ImageCopy copy{image, 1, {region}};
	RecordCopiesToImages(commandBuffer, staging.handle, std::span{&copy, 1});
}
} // namespace Jettison::Render
