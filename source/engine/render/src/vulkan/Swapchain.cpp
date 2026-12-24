#include "vulkan/Swapchain.h"

#define GLFW_INCLUDE_VULKAN
#include <GLFW/glfw3.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <set>
#include <stdexcept>
#include <string>
#include <utility>

#include <jettison/core/Log.h>

#include "vulkan/Enumerate.h"


namespace Jettison::Render
{
namespace
{
constexpr Core::Category kRender{"render"};

constexpr std::array<std::pair<Vsync, VkPresentModeKHR>, 3> kPresentModes{
    {{Vsync::On, VK_PRESENT_MODE_FIFO_KHR},
     {Vsync::Mailbox, VK_PRESENT_MODE_MAILBOX_KHR},
     {Vsync::Off, VK_PRESENT_MODE_IMMEDIATE_KHR}}};
} // namespace


void Swapchain::Init()
{
	Create();
}


void Swapchain::Create()
{
	if (IsOffscreen())
	{
		CreateOffscreen();
		return;
	}
	SwapChainSupportDetails swapChainSupport =
	    m_pDeviceContext->QuerySwapChainSupport(m_pDeviceContext->GetPhysicalDevice());

	VkSurfaceFormatKHR surfaceFormat = ChooseSwapSurfaceFormat(swapChainSupport.formats);
	const bool first = m_presentModes.empty();
	m_presentModes = swapChainSupport.presentModes;
	if (const VkPresentModeKHR mode = ChooseSwapPresentMode(); first || mode != m_presentMode)
	{
		m_presentMode = mode;
		Core::Log(
		    Core::Severity::Info, kRender, "Vertical sync: {}",
		    mode == VK_PRESENT_MODE_FIFO_KHR      ? "on"
		    : mode == VK_PRESENT_MODE_MAILBOX_KHR ? "on, with the latest frame (mailbox)"
		                                          : "off");
	}
	VkExtent2D extent = ChooseSwapExtent(swapChainSupport.capabilities);

	// A surface that is not mapped reports no extent, which is what a minimized window looks
	// like to the loader on Wayland, and vkCreateSwapchainKHR requires width and height of at
	// least 1 (VUID-VkSwapchainCreateInfoKHR-imageExtent-01274). The recreate path is guarded by
	// DeviceContext::WaitOnWindowResized, which parks until the framebuffer has a size; the
	// first create has no such guard, so a window that starts out minimized reaches here. The
	// clamp keeps the create legal, and the frame loop presents to a 1x1 swapchain until the
	// compositor gives the surface a size, which is what the projection division expects too.
	extent.width = std::max(extent.width, 1u);
	extent.height = std::max(extent.height, 1u);

	// One more than the minimum, so an acquire need not wait for the driver to release an image; a
	// maximum of 0 is no limit.
	const VkSurfaceCapabilitiesKHR &limits = swapChainSupport.capabilities;
	std::uint32_t wantedImages = limits.minImageCount + 1;
	if (limits.maxImageCount > 0)
		wantedImages = std::min(wantedImages, limits.maxImageCount);

	VkSwapchainCreateInfoKHR createInfo{};
	createInfo.sType = VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR;
	createInfo.surface = m_pDeviceContext->GetSurface();
	createInfo.minImageCount = wantedImages;
	createInfo.imageFormat = surfaceFormat.format;
	createInfo.imageColorSpace = surfaceFormat.colorSpace;
	createInfo.imageExtent = extent;
	createInfo.imageArrayLayers = 1;
	createInfo.imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
	m_canReadBack =
	    (swapChainSupport.capabilities.supportedUsageFlags & VK_IMAGE_USAGE_TRANSFER_SRC_BIT) != 0;
	if (m_canReadBack)
		createInfo.imageUsage |= VK_IMAGE_USAGE_TRANSFER_SRC_BIT;

	const QueueFamilyIndices &indices = m_pDeviceContext->QueueFamilies();
	uint32_t queueFamilyIndices[] = {indices.graphicsFamily.value(), indices.presentFamily.value()};

	if (indices.graphicsFamily != indices.presentFamily)
	{
		createInfo.imageSharingMode = VK_SHARING_MODE_CONCURRENT;
		createInfo.queueFamilyIndexCount = 2;
		createInfo.pQueueFamilyIndices = queueFamilyIndices;
	}
	else
	{
		createInfo.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
		createInfo.queueFamilyIndexCount = 0;
		createInfo.pQueueFamilyIndices = nullptr;
	}

	createInfo.preTransform = swapChainSupport.capabilities.currentTransform;

	createInfo.compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;

	createInfo.presentMode = m_presentMode;
	createInfo.clipped = VK_TRUE;

	createInfo.oldSwapchain = VK_NULL_HANDLE;

	const VkDevice device = m_pDeviceContext->GetLogicalDevice();
	VkSwapchainKHR swapchain = VK_NULL_HANDLE;
	if (vkCreateSwapchainKHR(device, &createInfo, nullptr, &swapchain) != VK_SUCCESS)
	{
		throw std::runtime_error("failed to create swap chain");
	}
	m_vkSwapchainHandle = {device, swapchain};
	m_images = Enumerate<VkImage>(
	    "vkGetSwapchainImagesKHR",
	    [this](uint32_t *pCount, VkImage *pImages)
	    {
		    return vkGetSwapchainImagesKHR(
		        m_pDeviceContext->GetLogicalDevice(), m_vkSwapchainHandle, pCount, pImages);
	    });
	m_imageCount = static_cast<uint32_t>(m_images.size());

	m_imageFormat = surfaceFormat.format;
	m_encodesSrgb = IsSrgbFormat(surfaceFormat.format);
	m_extents = extent;

	m_imageViews.resize(m_imageCount);
	for (uint32_t i = 0; i < m_imageCount; ++i)
	{
		m_imageViews[i] =
		    m_pDeviceContext->CreateImageView(m_images[i], m_imageFormat, VK_IMAGE_ASPECT_COLOR_BIT, 1);
		m_pDeviceContext->SetDebugName(m_images[i], "swapchain-image-" + std::to_string(i));
		m_pDeviceContext->SetDebugName(m_imageViews[i], "swapchain-view-" + std::to_string(i));
	}
}


// The format lavapipe's swapchain has under Xvfb, so a frame drawn offscreen is the swapchain's to
// the byte (the orbit-offscreen reference frame holds it), and every device can render into it and
// copy from it.
void Swapchain::CreateOffscreen()
{
	const VkExtent2D window = m_pDeviceContext->GetWindow()->GetWindowExtents();
	m_extents = {std::max(window.width, 1u), std::max(window.height, 1u)};
	m_imageFormat = VK_FORMAT_B8G8R8A8_SRGB;
	m_encodesSrgb = true;
	m_canReadBack = true;
	m_imageCount = 2;
	m_nextImage = 0;
	for (uint32_t i = 0; i < m_imageCount; ++i)
	{
		const std::string name = "offscreen-image-" + std::to_string(i);
		m_offscreenImages.push_back(m_pDeviceContext->CreateImage(
		    m_extents.width, m_extents.height, 1, VK_SAMPLE_COUNT_1_BIT, m_imageFormat,
		    VK_IMAGE_TILING_OPTIMAL,
		    VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT, name));
		m_images.push_back(m_offscreenImages.back().handle);
		m_imageViews.push_back(m_pDeviceContext->CreateImageView(
		    m_images[i], m_imageFormat, VK_IMAGE_ASPECT_COLOR_BIT, 1));
		m_pDeviceContext->SetDebugName(m_imageViews[i], name + "-view");
	}
}


bool Swapchain::Recreate()
{
	if (!m_pDeviceContext->WaitOnWindowResized())
		return false;

	// The old swapchain goes before the new one is made (no oldSwapchain is passed), its views first.
	m_imageViews.clear();
	m_images.clear();
	m_offscreenImages.clear();
	m_vkSwapchainHandle = {};
	Create();
	return true;
}


VkSurfaceFormatKHR Swapchain::ChooseSwapSurfaceFormat(
    const std::vector<VkSurfaceFormatKHR> &availableFormats)
{
	// The pipeline is linear up to the swapchain, so the swapchain should encode: an sRGB format
	// in the sRGB colour space first, whatever order the surface lists them in, then a UNORM one
	// in that colour space, which the output pass encodes for (EncodesSrgb).
	for (const VkFormat wanted :
	     {VK_FORMAT_B8G8R8A8_SRGB, VK_FORMAT_R8G8B8A8_SRGB, VK_FORMAT_B8G8R8A8_UNORM,
	      VK_FORMAT_R8G8B8A8_UNORM})
		for (const auto &availableFormat : availableFormats)
			if (availableFormat.format == wanted &&
			    availableFormat.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR)
				return availableFormat;

	return availableFormats[0];
}


VkPresentModeKHR Swapchain::ChooseSwapPresentMode() const
{
	const VkPresentModeKHR wanted =
	    std::ranges::find(
	        kPresentModes, m_vsync.value_or(Vsync::Mailbox), &std::pair<Vsync, VkPresentModeKHR>::first)
	        ->second;

	// FIFO is the one mode every surface has.
	return std::ranges::find(m_presentModes, wanted) != m_presentModes.end() ? wanted
	                                                                         : VK_PRESENT_MODE_FIFO_KHR;
}


Vsync Swapchain::GetVsync() const
{
	return std::ranges::find(
	           kPresentModes, ChooseSwapPresentMode(), &std::pair<Vsync, VkPresentModeKHR>::second)
	    ->first;
}


std::vector<Vsync> Swapchain::OfferedVsync() const
{
	std::vector<Vsync> offered;
	for (const auto &[vsync, mode] : kPresentModes)
		if (std::ranges::find(m_presentModes, mode) != m_presentModes.end())
			offered.push_back(vsync);
	return offered;
}


VkExtent2D Swapchain::ChooseSwapExtent(const VkSurfaceCapabilitiesKHR &capabilities)
{
	if (capabilities.currentExtent.width != UINT32_MAX)
	{
		return capabilities.currentExtent;
	}
	else
	{
		int width;
		int height;

		glfwGetFramebufferSize(m_pDeviceContext->GetWindow()->GetGLFWWindow(), &width, &height);

		VkExtent2D actualExtent = {static_cast<uint32_t>(width), static_cast<uint32_t>(height)};

		actualExtent.width = std::max(
		    capabilities.minImageExtent.width,
		    std::min(capabilities.maxImageExtent.width, actualExtent.width));
		actualExtent.height = std::max(
		    capabilities.minImageExtent.height,
		    std::min(capabilities.maxImageExtent.height, actualExtent.height));

		return actualExtent;
	}
}
} // namespace Jettison::Render
