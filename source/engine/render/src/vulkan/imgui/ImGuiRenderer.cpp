#include "vulkan/imgui/ImGuiRenderer.h"

#include <GLFW/glfw3.h>

#include <imgui.h>
#include <imgui_impl_glfw.h>
#include <imgui_impl_vulkan.h>

#include <algorithm>
#include <optional>
#include <stdexcept>
#include <string>

#include <jettison/vfs/FileSystem.h>

#include "vulkan/Swapchain.h"


namespace Jettison::Render
{
namespace
{
constexpr const char *kDecodingShader = "shaders/imgui.frag.spv";
} // namespace


void ImGuiRenderer::Init(
    GLFWwindow *window, VkFormat colorFormat, VkFormat stencilFormat, uint32_t frameCount)
{
	IMGUI_CHECKVERSION();
	ImGui::CreateContext();
	m_contextCreated = true;

	ImGuiIO &io = ImGui::GetIO();
	io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;

	// Kept nowhere unless the shell says where: ImGui's own is imgui.ini in whatever directory the
	// program was started from.
	io.IniFilename = nullptr;
	m_faces = LoadDevToolFaces(*m_pAssets, kFontSize);

	// No style is set here. The shell applies the dev tools' theme once the renderer is made
	// (devtools/Theme.h, Application::DrawUI), because the palette is presentation's to choose and
	// the renderer's to report the attachment for, not the backend's to fix.

	if (!ImGui_ImplGlfw_InitForVulkan(window, true))
		throw std::runtime_error("failed to initialize ImGui GLFW backend");
	m_glfwBackendInitialized = true;

	InitVulkanBackend(colorFormat, stencilFormat, frameCount);
}


void ImGuiRenderer::SetColorFormat(VkFormat colorFormat, VkFormat stencilFormat, uint32_t frameCount)
{
	ImGui_ImplVulkan_Shutdown();
	m_vulkanBackendInitialized = false;
	InitVulkanBackend(colorFormat, stencilFormat, frameCount);
}


void ImGuiRenderer::InitVulkanBackend(VkFormat colorFormat, VkFormat stencilFormat, uint32_t frameCount)
{
	ImGui_ImplVulkan_InitInfo initInfo{};
	initInfo.ApiVersion = DeviceContext::kApiVersion;
	initInfo.Instance = m_pDeviceContext->GetInstance();
	initInfo.PhysicalDevice = m_pDeviceContext->GetPhysicalDevice();
	initInfo.Device = m_pDeviceContext->GetLogicalDevice();
	initInfo.QueueFamily = m_pDeviceContext->QueueFamilies().graphicsFamily.value();
	initInfo.Queue = m_pDeviceContext->GetGraphicsQueue();

	// The backend makes its own pool, of the least it needs: the font atlas is its only texture.
	initInfo.DescriptorPoolSize = IMGUI_IMPL_VULKAN_MINIMUM_SAMPLED_IMAGE_POOL_SIZE;

	// The backend asks for at least two; its vertex buffers are cycled one set per frame.
	initInfo.MinImageCount = std::max(frameCount, 2u);
	initInfo.ImageCount = initInfo.MinImageCount;
	initInfo.UseDynamicRendering = true;
	initInfo.PipelineInfoMain.MSAASamples = VK_SAMPLE_COUNT_1_BIT;
	VkPipelineRenderingCreateInfo &rendering = initInfo.PipelineInfoMain.PipelineRenderingCreateInfo;
	rendering.sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO;
	rendering.colorAttachmentCount = 1;
	rendering.pColorAttachmentFormats = &colorFormat;
	rendering.stencilAttachmentFormat = stencilFormat;
	initInfo.CheckVkResultFn = [](VkResult result) { check_vk_result(result, "a call of ImGui's"); };

	// The style hands ImGui the palette's own bytes (devtools/Theme.h), and ImGui packs a vertex
	// colour into 8-bit bytes. An sRGB attachment encodes what it is given, so the colour is decoded
	// after the packing, in the fragment stage: decoded before it, as the style once was, the darkest
	// tones landed up to four steps off (#1e1e2e as #1c1c2e). A UNORM attachment stores the bytes as
	// they are, which is ImGui's own stage.
	if (IsSrgbFormat(colorFormat))
	{
		std::optional<std::vector<std::byte>> code = m_pAssets->Read(kDecodingShader);
		if (!code)
			throw std::runtime_error(
			    std::string{"failed to open file: "} + kDecodingShader + " (no asset mount has it)");
		m_decodingShader = std::move(*code);
		VkShaderModuleCreateInfo &fragment = initInfo.CustomShaderFragCreateInfo;
		fragment.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
		fragment.codeSize = m_decodingShader.size();
		fragment.pCode = reinterpret_cast<const uint32_t *>(m_decodingShader.data());
	}
	if (!ImGui_ImplVulkan_Init(&initInfo))
		throw std::runtime_error("failed to initialize ImGui Vulkan backend");
	m_vulkanBackendInitialized = true;
}


ImGuiRenderer::~ImGuiRenderer()
{
	if (m_vulkanBackendInitialized)
		ImGui_ImplVulkan_Shutdown();
	if (m_glfwBackendInitialized)
		ImGui_ImplGlfw_Shutdown();

	// The faces' bytes, a member, go after the context (FontFaces.h).
	if (m_contextCreated)
		ImGui::DestroyContext();
}
} // namespace Jettison::Render
