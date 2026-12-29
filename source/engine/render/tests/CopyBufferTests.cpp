// What DeviceContext copies into a buffer that something wrote before, under the validation layer's
// synchronisation checks.

#include <doctest/doctest.h>

#include <array>
#include <cstdint>
#include <utility>

#include "DeviceFixture.h"

using namespace Jettison::Render;

namespace
{
VKAPI_ATTR VkBool32 VKAPI_CALL CountError(
    VkDebugUtilsMessageSeverityFlagBitsEXT, VkDebugUtilsMessageTypeFlagsEXT,
    const VkDebugUtilsMessengerCallbackDataEXT *, void *pErrors)
{
	++*static_cast<int *>(pErrors);
	return VK_FALSE;
}
} // namespace


// As a meshlet group table is, which a frame copied in and a model added after it marks again.
TEST_CASE("Copies: bytes copied over others are written after them")
{
	const TestDevice device;
	if (!device.context)
	{
		MESSAGE("no Vulkan device, not run: " << device.why);
		return;
	}
	DeviceContext &context = *device.context;
	const VkInstance instance = context.GetInstance();
	const auto create = reinterpret_cast<PFN_vkCreateDebugUtilsMessengerEXT>(
	    vkGetInstanceProcAddr(instance, "vkCreateDebugUtilsMessengerEXT"));
	const auto destroy = reinterpret_cast<PFN_vkDestroyDebugUtilsMessengerEXT>(
	    vkGetInstanceProcAddr(instance, "vkDestroyDebugUtilsMessengerEXT"));
	if (create == nullptr || destroy == nullptr)
	{
		MESSAGE("no validation layer in this build, not run");
		return;
	}
	int errors = 0;
	VkDebugUtilsMessengerCreateInfoEXT info{};
	info.sType = VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT;
	info.messageSeverity = VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT;
	info.messageType = VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT;
	info.pfnUserCallback = CountError;
	info.pUserData = &errors;
	VkDebugUtilsMessengerEXT messenger = VK_NULL_HANDLE;
	REQUIRE(create(instance, &info, nullptr, &messenger) == VK_SUCCESS);

	const std::array<std::uint32_t, 64> words{};
	const Buffer written = context.CreateBuffer(
	    sizeof words, VK_BUFFER_USAGE_TRANSFER_DST_BIT, MemoryUse::Device, "written-twice");
	for (int copy = 0; copy < 2; ++copy)
	{
		Buffer staging = context.CreateBuffer(
		    sizeof words, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, MemoryUse::Upload, "staging");
		context.WriteBuffer(staging, words.data(), sizeof words);
		const VkBufferCopy region{0, 0, sizeof words};
		context.CopyBuffer(std::move(staging), written.handle, {&region, 1});
	}
	context.Finish();
	destroy(instance, messenger, nullptr);

	CHECK(errors == 0);
}
