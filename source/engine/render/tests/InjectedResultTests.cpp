// What the renderer does when Vulkan refuses a call or answers a list short: this binary's own
// vkAllocateCommandBuffers, vkQueueSubmit, vkEnumerateDeviceExtensionProperties and vkDeviceWaitIdle
// stand in front of the loader's, which they find by RTLD_NEXT, and refuse or shorten the next call a
// test asks them to, passing every other one on.

#include <doctest/doctest.h>

#include <dlfcn.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include <jettison/render/Texture.h>

#include "DeviceFixture.h"
#include "vulkan/Enumerate.h"
#include "vulkan/TextureUpload.h"

namespace
{
VkResult refuseAllocate = VK_SUCCESS;
VkResult refuseSubmit = VK_SUCCESS;
VkResult refuseExtensionCount = VK_SUCCESS;
VkResult refuseWaitIdle = VK_SUCCESS;

// The next list of device extensions is given room for one fewer than the count said, as when the
// list grows between the two calls, and the loader answers VK_INCOMPLETE.
bool shortenExtensions = false;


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


extern "C" VKAPI_ATTR VkResult VKAPI_CALL vkEnumerateDeviceExtensionProperties(
    VkPhysicalDevice physicalDevice, const char *pLayerName, uint32_t *pPropertyCount,
    VkExtensionProperties *pProperties)
{
	static const auto next =
	    Next<PFN_vkEnumerateDeviceExtensionProperties>("vkEnumerateDeviceExtensionProperties");
	if (pProperties == nullptr)
	{
		if (const VkResult refused = std::exchange(refuseExtensionCount, VK_SUCCESS);
		    refused != VK_SUCCESS)
			return refused;
	}
	else if (std::exchange(shortenExtensions, false) && *pPropertyCount > 0)
		--*pPropertyCount;
	return next(physicalDevice, pLayerName, pPropertyCount, pProperties);
}


extern "C" VKAPI_ATTR VkResult VKAPI_CALL vkDeviceWaitIdle(VkDevice device)
{
	static const auto next = Next<PFN_vkDeviceWaitIdle>("vkDeviceWaitIdle");
	if (const VkResult refused = std::exchange(refuseWaitIdle, VK_SUCCESS); refused != VK_SUCCESS)
		return refused;
	return next(device);
}

using namespace Jettison::Render;


namespace
{
std::vector<std::string> Names(const std::vector<VkExtensionProperties> &extensions)
{
	std::vector<std::string> names;
	names.reserve(extensions.size());
	for (const VkExtensionProperties &extension : extensions)
		names.emplace_back(extension.extensionName);
	return names;
}
} // namespace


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


TEST_CASE("Device queries: a list that grew is asked for again, and a refused one throws")
{
	const TestDevice device;
	if (!device.context)
	{
		MESSAGE("no Vulkan device, not run: " << device.why);
		return;
	}
	const VkPhysicalDevice physicalDevice = device.context->GetPhysicalDevice();
	const std::vector<std::string> whole = Names(DeviceExtensions(physicalDevice));
	REQUIRE_FALSE(whole.empty());

	shortenExtensions = true;
	CHECK(Names(DeviceExtensions(physicalDevice)) == whole);
	CHECK_FALSE(shortenExtensions);

	refuseExtensionCount = VK_ERROR_OUT_OF_HOST_MEMORY;
	CHECK_THROWS_AS(DeviceExtensions(physicalDevice), std::runtime_error);
	CHECK(Names(DeviceExtensions(physicalDevice)) == whole);
}


TEST_CASE("Device queries: a list that shrank between the count and the list is cut to it")
{
	std::vector<int> list{1, 2, 3};
	const auto query = [&list](uint32_t *pCount, int *pItems)
	{
		if (pItems == nullptr)
		{
			*pCount = static_cast<uint32_t>(list.size());
			list.pop_back();
			return VK_SUCCESS;
		}
		*pCount = std::min(*pCount, static_cast<uint32_t>(list.size()));
		std::copy_n(list.begin(), *pCount, pItems);
		return VK_SUCCESS;
	};
	CHECK(Enumerate<int>("a shrinking list", query) == std::vector<int>{1, 2});
}


TEST_CASE("Window wait: a device that cannot go idle after a resize throws before any recreate")
{
	const TestDevice device;
	if (!device.context)
	{
		MESSAGE("no Vulkan device, not run: " << device.why);
		return;
	}
	refuseWaitIdle = VK_ERROR_OUT_OF_HOST_MEMORY;
	CHECK_THROWS_AS((void)device.context->WaitOnWindowResized(), std::runtime_error);
	CHECK(device.context->WaitOnWindowResized());
}
