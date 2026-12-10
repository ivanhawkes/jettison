// DeviceContext's memory: the Vulkan Memory Allocator, and the buffers and images made through it.
// The one translation unit that compiles VMA's implementation.
#include "vulkan/DeviceContext.h"

#define VMA_IMPLEMENTATION
#include <vk_mem_alloc.h>

#include <cstddef>
#include <cstdio>
#include <cstring>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace Jettison::Render
{
void DeviceContext::CreateAllocator()
{
	VmaAllocatorCreateInfo createInfo{};
	createInfo.vulkanApiVersion = kApiVersion;
	createInfo.instance = m_instance;
	createInfo.physicalDevice = m_physicalDevice;
	createInfo.device = m_logicalDevice;

	// The model streams are read by address (Model.h), which their memory has to allow.
	createInfo.flags = VMA_ALLOCATOR_CREATE_BUFFER_DEVICE_ADDRESS_BIT;
	VmaAllocator allocator = nullptr;
	if (vmaCreateAllocator(&createInfo, &allocator) != VK_SUCCESS)
		throw std::runtime_error("failed to create the Vulkan Memory Allocator");
	m_allocator = {nullptr, allocator};
}


void OwnedFree::Free(std::nullptr_t, VmaAllocator_T *allocator)
{
	VmaTotalStatistics statistics{};
	vmaCalculateStatistics(allocator, &statistics);
	if (const auto live = statistics.total.statistics.allocationCount; live != 0)
	{
		// The detailed map lists each live allocation with the name CreateBuffer or CreateImage
		// gave it. VMA asserts on destroying an allocator with allocations left, which ends a
		// Debug run here, so the report is written first, where the render test reads it.
		char *map = nullptr;
		vmaBuildStatsString(allocator, &map, VK_TRUE);
		std::fprintf(
		    stderr, "[vulkan:error] VMA: %u allocation(s) still live at teardown: %s\n", live, map);
		vmaFreeStatsString(allocator, map);
	}
	vmaDestroyAllocator(allocator);
}


std::uint32_t DeviceContext::LiveAllocations() const
{
	VmaTotalStatistics statistics{};
	vmaCalculateStatistics(m_allocator, &statistics);
	return statistics.total.statistics.allocationCount;
}


Buffer DeviceContext::CreateBuffer(
    VkDeviceSize size, VkBufferUsageFlags usage, MemoryUse memory, const std::string &name,
    VkDeviceSize minAlignment)
{
	VkBufferCreateInfo bufferInfo{};
	bufferInfo.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
	bufferInfo.size = size;
	bufferInfo.usage = usage;
	bufferInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;

	VmaAllocationCreateInfo allocationInfo{};
	allocationInfo.usage = VMA_MEMORY_USAGE_AUTO;
	allocationInfo.minAlignment = minAlignment;
	if (memory == MemoryUse::Upload)
		allocationInfo.flags =
		    VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT;
	else if (memory == MemoryUse::Readback)
		allocationInfo.flags =
		    VMA_ALLOCATION_CREATE_HOST_ACCESS_RANDOM_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT;

	Buffer buffer;
	buffer.allocator = m_allocator;
	VmaAllocationInfo allocated{};
	if (vmaCreateBuffer(
	        m_allocator, &bufferInfo, &allocationInfo, &buffer.handle, &buffer.allocation,
	        &allocated) != VK_SUCCESS)
		throw std::runtime_error("failed to create buffer '" + name + "'");
	buffer.size = size;
	buffer.mapped = allocated.pMappedData;
	vmaSetAllocationName(m_allocator, buffer.allocation, name.c_str());
	SetDebugName(buffer.handle, name);
	return buffer;
}


Buffer::Buffer(Buffer &&other) noexcept
    : handle{std::exchange(other.handle, VK_NULL_HANDLE)},
      allocation{std::exchange(other.allocation, nullptr)}, size{std::exchange(other.size, 0)},
      mapped{std::exchange(other.mapped, nullptr)}, allocator{other.allocator}
{
}


// What this held goes to taken, which frees it; a buffer moved into itself is taken and given back.
Buffer &Buffer::operator=(Buffer &&other) noexcept
{
	Buffer taken{std::move(other)};
	std::swap(handle, taken.handle);
	std::swap(allocation, taken.allocation);
	std::swap(size, taken.size);
	std::swap(mapped, taken.mapped);
	std::swap(allocator, taken.allocator);
	return *this;
}


Buffer::~Buffer()
{
	if (handle != VK_NULL_HANDLE)
		vmaDestroyBuffer(allocator, handle, allocation);
}


Image::Image(Image &&other) noexcept
    : handle{std::exchange(other.handle, VK_NULL_HANDLE)},
      allocation{std::exchange(other.allocation, nullptr)}, allocator{other.allocator}
{
}


Image &Image::operator=(Image &&other) noexcept
{
	Image taken{std::move(other)};
	std::swap(handle, taken.handle);
	std::swap(allocation, taken.allocation);
	std::swap(allocator, taken.allocator);
	return *this;
}


Image::~Image()
{
	if (handle != VK_NULL_HANDLE)
		vmaDestroyImage(allocator, handle, allocation);
}


void DeviceContext::WriteBuffer(
    const Buffer &buffer, const void *data, VkDeviceSize size, VkDeviceSize offset)
{
	if (buffer.mapped == nullptr)
		throw std::logic_error("WriteBuffer: the buffer is not an upload buffer");
	if (offset + size > buffer.size)
		throw std::logic_error("WriteBuffer: the write runs past the end of the buffer");
	// An empty vector's data() may be null, which memcpy may not take even for no bytes.
	if (size == 0)
		return;
	std::memcpy(static_cast<std::byte *>(buffer.mapped) + offset, data, static_cast<std::size_t>(size));
	if (vmaFlushAllocation(m_allocator, buffer.allocation, offset, size) != VK_SUCCESS)
		throw std::runtime_error("failed to flush an upload buffer");
}


void DeviceContext::ReadBuffer(const Buffer &buffer, void *data, VkDeviceSize size, VkDeviceSize offset)
{
	if (buffer.mapped == nullptr)
		throw std::logic_error("ReadBuffer: the buffer is not mapped");
	if (offset + size > buffer.size)
		throw std::logic_error("ReadBuffer: the read runs past the end of the buffer");
	if (vmaInvalidateAllocation(m_allocator, buffer.allocation, offset, size) != VK_SUCCESS)
		throw std::runtime_error("failed to invalidate a readback buffer");
	std::memcpy(
	    data, static_cast<const std::byte *>(buffer.mapped) + offset, static_cast<std::size_t>(size));
}


Buffer DeviceContext::CreateDeviceBuffer(
    const void *data, VkDeviceSize size, VkBufferUsageFlags usage, const std::string &name,
    VkDeviceSize minAlignment)
{
	const DeviceBufferData buffer{data, size, usage, name, minAlignment};
	return std::move(CreateDeviceBuffers(std::span{&buffer, 1}).front());
}


std::vector<Buffer> DeviceContext::CreateDeviceBuffers(std::span<const DeviceBufferData> buffers)
{
	// One after another in the staging buffer: a copy's source offset needs no alignment.
	std::vector<std::pair<VkBuffer, VkBufferCopy>> copies;
	VkDeviceSize total = 0;
	for (const DeviceBufferData &buffer : buffers)
	{
		copies.push_back({VK_NULL_HANDLE, {total, 0, buffer.size}});
		total += buffer.size;
	}
	Buffer staging = CreateBuffer(
	    total, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, MemoryUse::Upload, buffers.front().name + "-staging");
	std::vector<Buffer> made;
	made.reserve(buffers.size());
	for (std::size_t index = 0; index < buffers.size(); ++index)
	{
		const DeviceBufferData &buffer = buffers[index];
		WriteBuffer(staging, buffer.data, buffer.size, copies[index].second.srcOffset);
		made.push_back(CreateBuffer(
		    buffer.size, buffer.usage | VK_BUFFER_USAGE_TRANSFER_DST_BIT, MemoryUse::Device,
		    buffer.name, buffer.minAlignment));
		copies[index].first = made.back().handle;
	}

	// CopyBuffers waits for the queue, so the staging buffer is free to go when it returns.
	CopyBuffers(staging.handle, copies);
	return made;
}


VkDeviceAddress DeviceContext::GetBufferAddress(const Buffer &buffer) const
{
	VkBufferDeviceAddressInfo info{};
	info.sType = VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO;
	info.buffer = buffer.handle;
	return vkGetBufferDeviceAddress(m_logicalDevice, &info);
}


namespace
{
Image CreateDeviceImage(
    VmaAllocator allocator, const VkImageCreateInfo &imageInfo, const std::string &name)
{
	VmaAllocationCreateInfo allocationInfo{};
	allocationInfo.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;
	if ((imageInfo.usage &
	     (VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT)) != 0)
		allocationInfo.flags = VMA_ALLOCATION_CREATE_DEDICATED_MEMORY_BIT;

	Image image;
	image.allocator = allocator;
	if (vmaCreateImage(
	        allocator, &imageInfo, &allocationInfo, &image.handle, &image.allocation, nullptr) !=
	    VK_SUCCESS)
		throw std::runtime_error("failed to create image '" + name + "'");
	vmaSetAllocationName(allocator, image.allocation, name.c_str());
	return image;
}
} // namespace


Image DeviceContext::CreateImage(
    uint32_t width, uint32_t height, uint32_t mipLevels, VkSampleCountFlagBits numSamples,
    VkFormat format, VkImageTiling tiling, VkImageUsageFlags usage, const std::string &name)
{
	VkImageCreateInfo imageInfo{};
	imageInfo.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
	imageInfo.imageType = VK_IMAGE_TYPE_2D;
	imageInfo.extent.width = width;
	imageInfo.extent.height = height;
	imageInfo.extent.depth = 1;
	imageInfo.mipLevels = mipLevels;
	imageInfo.arrayLayers = 1;
	imageInfo.format = format;
	imageInfo.tiling = tiling;
	imageInfo.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
	imageInfo.usage = usage;
	imageInfo.samples = numSamples;
	imageInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;

	Image image = CreateDeviceImage(m_allocator, imageInfo, name);
	SetDebugName(image.handle, name);
	return image;
}


Image DeviceContext::CreateArrayImage(
    uint32_t width, uint32_t height, uint32_t layers, VkFormat format, VkImageUsageFlags usage,
    const std::string &name)
{
	VkImageCreateInfo imageInfo{};
	imageInfo.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
	imageInfo.imageType = VK_IMAGE_TYPE_2D;
	imageInfo.extent = {width, height, 1};
	imageInfo.mipLevels = 1;
	imageInfo.arrayLayers = layers;
	imageInfo.format = format;
	imageInfo.tiling = VK_IMAGE_TILING_OPTIMAL;
	imageInfo.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
	imageInfo.usage = usage;
	imageInfo.samples = VK_SAMPLE_COUNT_1_BIT;
	imageInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;

	Image image = CreateDeviceImage(m_allocator, imageInfo, name);
	SetDebugName(image.handle, name);
	return image;
}


Image DeviceContext::CreateCubeImage(
    uint32_t size, uint32_t mipLevels, VkFormat format, VkImageUsageFlags usage,
    const std::string &name)
{
	VkImageCreateInfo imageInfo{};
	imageInfo.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
	imageInfo.flags = VK_IMAGE_CREATE_CUBE_COMPATIBLE_BIT;
	imageInfo.imageType = VK_IMAGE_TYPE_2D;
	imageInfo.extent = {size, size, 1};
	imageInfo.mipLevels = mipLevels;
	imageInfo.arrayLayers = 6;
	imageInfo.format = format;
	imageInfo.tiling = VK_IMAGE_TILING_OPTIMAL;
	imageInfo.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
	imageInfo.usage = usage;
	imageInfo.samples = VK_SAMPLE_COUNT_1_BIT;
	imageInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;

	Image image = CreateDeviceImage(m_allocator, imageInfo, name);
	SetDebugName(image.handle, name);
	return image;
}


Image DeviceContext::CreateVolumeImage(
    uint32_t size, VkFormat format, VkImageUsageFlags usage, const std::string &name)
{
	VkImageCreateInfo imageInfo{};
	imageInfo.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
	imageInfo.imageType = VK_IMAGE_TYPE_3D;
	imageInfo.extent = {size, size, size};
	imageInfo.mipLevels = 1;
	imageInfo.arrayLayers = 1;
	imageInfo.format = format;
	imageInfo.tiling = VK_IMAGE_TILING_OPTIMAL;
	imageInfo.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
	imageInfo.usage = usage;
	imageInfo.samples = VK_SAMPLE_COUNT_1_BIT;
	imageInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;

	Image image = CreateDeviceImage(m_allocator, imageInfo, name);
	SetDebugName(image.handle, name);
	return image;
}
} // namespace Jettison::Render
