#pragma once

#include <vulkan/vulkan.h>

#include <cstddef>
#include <memory>
#include <utility>
#include <vector>

#include "vulkan/DeviceContext.h"
#include "vulkan/imgui/FontFaces.h"

struct GLFWwindow;

namespace Jettison::Vfs
{
class FileSystem;
}


namespace Jettison::Render
{
class ImGuiRenderer
{
  public:
	// The fonts are read through the assets' mounts, so they come from a pack as from a directory.
	ImGuiRenderer(std::shared_ptr<DeviceContext> pDeviceContext, const Vfs::FileSystem &assets)
	    : m_pDeviceContext{std::move(pDeviceContext)}, m_pAssets{&assets}
	{
	}

	ImGuiRenderer(const ImGuiRenderer &) = delete;

	ImGuiRenderer &operator=(const ImGuiRenderer &) = delete;

	// The UI is drawn with dynamic rendering into the output pass's attachments: one single-sampled
	// colour attachment of colorFormat, and the game UI's stencil of stencilFormat, which the
	// pipeline declares and does not test. Nothing about it depends on the swapchain's size or image
	// count, so a resize leaves the backend alone. frameCount is how many frames may be in flight,
	// which is how many sets of vertex buffers the backend cycles through.
	void Init(GLFWwindow *window, VkFormat colorFormat, VkFormat stencilFormat, uint32_t frameCount);

	// The Vulkan backend made again for attachments of another colour format, with the device idle.
	// What ImGui has drawn of a frame is kept: its textures are uploaded again as it is recorded.
	void SetColorFormat(VkFormat colorFormat, VkFormat stencilFormat, uint32_t frameCount);

	// The size the UI's fonts are rasterised at, and the size the theme's spacing and radii are set
	// against: the two have to agree, so one number is stated here and Theme.cpp says why 16 px.
	static constexpr float kFontSize = 16.0f;

	// Once no frame in flight draws the UI: its owner waits for the device first.
	~ImGuiRenderer();

	// The dev tools' mono face, the console's; null where the assets have none.
	ImFont *MonoFace() const
	{
		return m_faces.m_pMono;
	}

  private:
	void InitVulkanBackend(VkFormat colorFormat, VkFormat stencilFormat, uint32_t frameCount);

	std::shared_ptr<DeviceContext> m_pDeviceContext;
	const Vfs::FileSystem *m_pAssets{nullptr};

	// The dev tools' faces, which ImGui reads glyphs from as it draws them, for as long as its
	// context, and the faces themselves (vulkan/imgui/FontFaces.h).
	DevToolFaces m_faces;

	// The fragment stage that decodes the vertex colour, for an attachment that encodes sRGB itself:
	// the backend reads the code as long as it lives.
	std::vector<std::byte> m_decodingShader;
	bool m_contextCreated{false};
	bool m_glfwBackendInitialized{false};
	bool m_vulkanBackendInitialized{false};
};

} // namespace Jettison::Render