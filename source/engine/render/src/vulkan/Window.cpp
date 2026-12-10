#include "vulkan/Window.h"

#define GLFW_INCLUDE_VULKAN
#include <GLFW/glfw3.h>

#include <stdexcept>
#include <string>


namespace Jettison::Render
{
constexpr uint32_t kWindowWidth = 1920;
constexpr uint32_t kWindowHeight = 1080;


void Window::Init(bool offscreen)
{
	m_offscreen = offscreen;

	// Init hints outlive glfwTerminate, so a window after an offscreen one must reset the platform.
	glfwInitHint(GLFW_PLATFORM, offscreen ? GLFW_PLATFORM_NULL : GLFW_ANY_PLATFORM);
	if (!glfwInit())
	{
		const char *description = nullptr;
		glfwGetError(&description);
		throw std::runtime_error(
		    std::string("Failed to initialize GLFW: ") + (description ? description : "unknown error"));
	}
	glfwWindowHint(GLFW_CLIENT_API, GLFW_NO_API);

	m_glfwWindow = glfwCreateWindow(kWindowWidth, kWindowHeight, "Vulkan", nullptr, nullptr);
	if (!m_glfwWindow)
	{
		const char *description = nullptr;
		glfwGetError(&description);
		std::string message = std::string("Failed to create GLFW window: ") +
		                      (description ? description : "unknown error");
		glfwTerminate();
		throw std::runtime_error(message);
	}
	glfwSetWindowUserPointer(m_glfwWindow, this);
	glfwSetFramebufferSizeCallback(m_glfwWindow, OnFramebufferResize);
}


Window::~Window()
{
	// Init leaves GLFW terminated where it made no window.
	if (m_glfwWindow == nullptr)
		return;
	glfwDestroyWindow(m_glfwWindow);
	glfwTerminate();
}


VkExtent2D Window::GetWindowExtents() const
{
	int width;
	int height;

	glfwGetFramebufferSize(m_glfwWindow, &width, &height);

	return VkExtent2D{static_cast<uint32_t>(width), static_cast<uint32_t>(height)};
}


// The callback's arguments say what the framebuffer became; the renderer only needs to
// know that a resize happened, and it re-reads the extents from the window.
void Window::OnFramebufferResize(GLFWwindow *m_glfwWindow, int /*width*/, int /*height*/)
{
	auto window = reinterpret_cast<Window *>(glfwGetWindowUserPointer(m_glfwWindow));
	window->m_hasBeenResized = true;
}
} // namespace Jettison::Render
