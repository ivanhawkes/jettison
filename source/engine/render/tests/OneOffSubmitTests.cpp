// The one-off submissions that upload buffers and textures (DeviceContext::BeginSingleTimeCommands and
// EndSingleTimeCommands) when the device refuses one: this binary's own vkAllocateCommandBuffers and
// vkQueueSubmit stand in front of the loader's, which they find by RTLD_NEXT, and refuse the next call
// a test asks them to, passing every other one on.

#include <doctest/doctest.h>

#include <dlfcn.h>

#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <utility>
#include <vector>

#include <jettison/render/Texture.h>

#include "DeviceFixture.h"
#include "vulkan/TextureUpload.h"

namespace
{
VkResult refuseAllocate = VK_SUCCESS;
VkResult refuseSubmit = VK_SUCCESS;


template <typename Function> Function Next(const char *name)
{
	return reinterpret_cast<Function>(dlsym(RTLD_NEXT, name));
}
} // namespace


extern "C" VKAPI_ATTR VkResult VKAPI_CALL vkAllocateCommandBuffers(
    VkDevice device, const VkCommandBufferAllocateInfo *pAllocateInfo, VkCommandBuffer *pCommandBuffers)
{
	static const auto next = Next<PFN_vkAllocateCommandBuffers>("vkAllocateCommandBuffers");
	if (const VkResult refused = std::exchange(refuseAllocate, VK_SUCCESS); refused != VK_SUCCESS)
		return refused;
	return next(device, pAllocateInfo, pCommandBuffers);
}


extern "C" VKAPI_ATTR VkResult VKAPI_CALL
vkQueueSubmit(VkQueue queue, uint32_t submitCount, const VkSubmitInfo *pSubmits, VkFence fence)
{
	static const auto next = Next<PFN_vkQueueSubmit>("vkQueueSubmit");
	if (const VkResult refused = std::exchange(refuseSubmit, VK_SUCCESS); refused != VK_SUCCESS)
		return refused;
	return next(queue, submitCount, pSubmits, fence);
}

using namespace Jettison::Render;


TEST_CASE(
    "One-off submissions: a buffer or texture the device refuses to upload throws, leaving nothing")
{
	const TestDevice device;
	if (!device.context)
	{
		MESSAGE("no Vulkan device, not run: " << device.why);
		return;
	}
	DeviceContext &context = *device.context;
	const std::uint32_t before = context.LiveAllocations();
	const std::uint32_t bytes = 64;
	const std::vector<std::uint8_t> data(bytes, 7);

	refuseSubmit = VK_ERROR_OUT_OF_DEVICE_MEMORY;
	CHECK_THROWS_AS(
	    context.CreateDeviceBuffer(data.data(), bytes, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, "refused"),
	    std::runtime_error);
	CHECK(context.LiveAllocations() == before);

	refuseAllocate = VK_ERROR_OUT_OF_HOST_MEMORY;
	CHECK_THROWS_AS(
	    context.CreateDeviceBuffer(data.data(), bytes, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, "refused"),
	    std::runtime_error);
	CHECK(context.LiveAllocations() == before);

	// A texture of one 4 x 4 level.
	TextureData texture;
	texture.width = 4;
	texture.height = 4;
	texture.format = TextureFormat::Rgba8Unorm;
	texture.bytes.assign(std::size_t{4} * 4 * 4, std::byte{255});
	texture.levels.push_back({4, 4, 0, texture.bytes.size()});
	refuseSubmit = VK_ERROR_OUT_OF_DEVICE_MEMORY;
	Image image;
	VkImageView view = VK_NULL_HANDLE;
	CHECK_THROWS_AS(UploadTexture(context, texture, "refused", image, view), std::runtime_error);
	CHECK(view == VK_NULL_HANDLE);
	CHECK(context.LiveAllocations() == before);

	// Nothing is left refused: the next upload goes through.
	Buffer buffer =
	    context.CreateDeviceBuffer(data.data(), bytes, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, "kept");
	CHECK(buffer.handle != VK_NULL_HANDLE);
	context.DestroyBuffer(buffer);
}
