#include "vulkan/Window.h"

#define GLFW_INCLUDE_VULKAN
#include <GLFW/glfw3.h>

#include <algorithm>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>

#include <jettison/core/Log.h>

#include "RenderLog.h"

namespace Jettison::Render
{
namespace
{
// Where GLFW opens windows, as it chose or was told (scripts/lib/headless.sh), for the log.
std::string_view PlatformName()
{
	switch (glfwGetPlatform())
	{
		case GLFW_PLATFORM_WAYLAND: return "on Wayland";
		case GLFW_PLATFORM_X11: return "on X11";
		default: return "on no display";
	}
}


// Wayland tells a client neither where its window is nor lets it say.
bool PlacesWindows()
{
	return glfwGetPlatform() != GLFW_PLATFORM_WAYLAND;
}


// The monitor with the most of the window on it, or the primary one where the window's place is not
// told (Wayland); null for none.
GLFWmonitor *MonitorOf(GLFWwindow *pWindow)
{
	GLFWmonitor *pMost = glfwGetPrimaryMonitor();
	if (!PlacesWindows())
		return pMost;
	int left = 0;
	int top = 0;
	int width = 0;
	int height = 0;
	glfwGetWindowPos(pWindow, &left, &top);
	glfwGetWindowSize(pWindow, &width, &height);
	int count = 0;
	GLFWmonitor **ppMonitors = glfwGetMonitors(&count);
	long most = 0;
	for (GLFWmonitor *pMonitor : std::span{ppMonitors, static_cast<std::size_t>(count)})
	{
		const GLFWvidmode *pMode = glfwGetVideoMode(pMonitor);
		if (pMode == nullptr)
			continue;
		int x = 0;
		int y = 0;
		glfwGetMonitorPos(pMonitor, &x, &y);
		const long across = std::min(left + width, x + pMode->width) - std::max(left, x);
		const long down = std::min(top + height, y + pMode->height) - std::max(top, y);
		const long covered = std::max(across, 0L) * std::max(down, 0L);
		if (covered > most)
		{
			most = covered;
			pMost = pMonitor;
		}
	}
	return pMost;
}
} // namespace


void Window::Init(bool offscreen, std::uint32_t width, std::uint32_t height, bool fullscreen)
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
	Core::Log(Core::Severity::Info, kRender, "The window is {}", PlatformName());
	glfwWindowHint(GLFW_CLIENT_API, GLFW_NO_API);

	// A fullscreen window that loses the focus stays: minimized, it would stop the frame loop, and a
	// player with two monitors could use only one.
	glfwWindowHint(GLFW_AUTO_ICONIFY, GLFW_FALSE);

	m_windowedWidth = static_cast<int>(width);
	m_windowedHeight = static_cast<int>(height);
	GLFWmonitor *pMonitor = fullscreen ? glfwGetPrimaryMonitor() : nullptr;
	const GLFWvidmode *pMode = pMonitor != nullptr ? glfwGetVideoMode(pMonitor) : nullptr;
	if (pMode != nullptr)
	{
		// Made at the monitor's size and rate, so its mode stays as it is and no resize follows.
		glfwWindowHint(GLFW_REFRESH_RATE, pMode->refreshRate);
		glfwGetMonitorPos(pMonitor, &m_windowedX, &m_windowedY);
		m_windowedX += (pMode->width - m_windowedWidth) / 2;
		m_windowedY += (pMode->height - m_windowedHeight) / 2;
		m_glfwWindow = glfwCreateWindow(pMode->width, pMode->height, "Vulkan", pMonitor, nullptr);
	}
	else
		m_glfwWindow = glfwCreateWindow(m_windowedWidth, m_windowedHeight, "Vulkan", nullptr, nullptr);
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


bool Window::IsFullscreen() const
{
	return glfwGetWindowMonitor(m_glfwWindow) != nullptr;
}


void Window::SetFullscreen(bool fullscreen)
{
	if (fullscreen == IsFullscreen())
		return;
	if (!fullscreen)
	{
		glfwSetWindowMonitor(
		    m_glfwWindow, nullptr, m_windowedX, m_windowedY, m_windowedWidth, m_windowedHeight,
		    GLFW_DONT_CARE);
		return;
	}
	GLFWmonitor *pMonitor = MonitorOf(m_glfwWindow);
	const GLFWvidmode *pMode = pMonitor != nullptr ? glfwGetVideoMode(pMonitor) : nullptr;
	if (pMode == nullptr)
		return;
	if (PlacesWindows())
		glfwGetWindowPos(m_glfwWindow, &m_windowedX, &m_windowedY);
	glfwGetWindowSize(m_glfwWindow, &m_windowedWidth, &m_windowedHeight);
	glfwSetWindowMonitor(m_glfwWindow, pMonitor, 0, 0, pMode->width, pMode->height, pMode->refreshRate);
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
