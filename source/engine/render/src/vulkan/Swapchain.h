#pragma once

#include <vulkan/vulkan.h>

#include <optional>
#include <string>
#include <vector>

#include <jettison/render/DisplayState.h>

#include "vulkan/DeviceContext.h"
#include "vulkan/Owned.h"


namespace Jettison::Render
{
// Whether a format stores the linear values written to it sRGB-encoded, in hardware.
inline bool IsSrgbFormat(VkFormat format)
{
	return format == VK_FORMAT_B8G8R8A8_SRGB || format == VK_FORMAT_R8G8B8A8_SRGB;
}


// Destroyed once no frame in flight draws into its images: its owner waits for the device first.
class Swapchain
{
  public:
	Swapchain(std::shared_ptr<DeviceContext> pDeviceContext) : m_pDeviceContext{pDeviceContext}
	{
	}

	Swapchain() = default;

	Swapchain(const Swapchain &) = delete;

	Swapchain &operator=(const Swapchain &) = delete;

	void Init();

	// Made again for the window's size, once its framebuffer has one (DeviceContext::
	// WaitOnWindowResized); false, the swapchain left as it was, when the window was asked to close
	// while it had none.
	bool Recreate();

	// How frames are to be presented; without a word, RendererOptions::vsync's choice. Before Init, or
	// after it, when the swapchain is stale until it is made again.
	void SetVsync(std::optional<Vsync> vsync)
	{
		m_vsync = vsync;
	}

	// The mode the swapchain has, or is to be made again with.
	Vsync GetVsync() const;

	// The modes the surface has, none without one.
	std::vector<Vsync> OfferedVsync() const;

	bool IsStale() const
	{
		return !IsOffscreen() && ChooseSwapPresentMode() != m_presentMode;
	}

	inline VkSwapchainKHR GetVkSwapchainHandle() const
	{
		return m_vkSwapchainHandle;
	}

	inline VkExtent2D GetExtents() const
	{
		return m_extents;
	}

	inline uint32_t GetImageCount() const
	{
		return m_imageCount;
	}

	inline VkFormat GetImageFormat() const
	{
		return m_imageFormat;
	}

	// Whether writing linear values to the images stores them sRGB-encoded, which an *_SRGB
	// format does in hardware. When the surface offered only UNORM formats in the sRGB colour
	// space, the output pass encodes instead.
	bool EncodesSrgb() const
	{
		return m_encodesSrgb;
	}

	// Whether the images can be copied from, which a screenshot needs (render/Screenshot.h). Every
	// surface measured offers it; one that does not leaves the screenshot pass out of the plan.
	bool CanReadBack() const
	{
		return m_canReadBack;
	}

	VkImage GetImage(uint32_t index) const
	{
		return m_images.at(index);
	}

	VkImageView GetImageView(uint32_t index) const
	{
		return m_imageViews.at(index);
	}

	// Without a surface (Window::Init's offscreen), the images are the swapchain's own, drawn into
	// in turn and never presented: there is no VkSwapchainKHR, and nothing to acquire.
	bool IsOffscreen() const
	{
		return m_pDeviceContext->GetSurface() == VK_NULL_HANDLE;
	}

	// The offscreen image the next frame draws into, the one after the last. A frame slot waits on
	// the fence of the frame that last drew into it, as it does on a swapchain image.
	uint32_t NextOffscreenImage()
	{
		m_nextImage = (m_nextImage + 1) % m_imageCount;
		return m_nextImage;
	}

  private:
	void Create();

	void CreateOffscreen();

	VkSurfaceFormatKHR ChooseSwapSurfaceFormat(const std::vector<VkSurfaceFormatKHR> &availableFormats);

	VkPresentModeKHR ChooseSwapPresentMode() const;

	VkExtent2D ChooseSwapExtent(const VkSurfaceCapabilitiesKHR &capabilities);

	std::shared_ptr<DeviceContext> m_pDeviceContext;

	// Freed after the images and views below, which are its own or drawn into in its place.
	Owned<VkSwapchainKHR> m_vkSwapchainHandle;

	uint32_t m_imageCount{0};
	VkFormat m_imageFormat{VK_FORMAT_UNDEFINED};
	std::optional<Vsync> m_vsync;
	std::vector<VkPresentModeKHR> m_presentModes;
	VkPresentModeKHR m_presentMode{VK_PRESENT_MODE_FIFO_KHR};
	bool m_encodesSrgb{false};
	bool m_canReadBack{false};
	VkExtent2D m_extents{0, 0};
	std::vector<VkImage> m_images;
	std::vector<Owned<VkImageView>> m_imageViews;

	// The images when offscreen, which m_images then lists the handles of.
	std::vector<Image> m_offscreenImages;
	uint32_t m_nextImage{0};
};
} // namespace Jettison::Render
