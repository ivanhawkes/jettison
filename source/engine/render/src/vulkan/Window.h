#pragma once

#include <vulkan/vulkan.h>

#include <cstdint>

struct GLFWwindow;


namespace Jettison::Render
{
class Window
{
  public:
	Window() = default;

	Window(const Window &) = delete;

	Window &operator=(const Window &) = delete;

	// Offscreen, on GLFW's null platform: a window with a size, input callbacks and iconify, and no
	// display, so nothing appears on any desktop and the renderer draws with no surface. The null
	// platform has no surface any NVIDIA driver can make (it would need VK_EXT_headless_surface).
	//
	// Fullscreen, over the whole of the primary monitor at the size it is at, with the size given kept
	// for when it is a window again; a window where there is no monitor.
	void Init(bool offscreen, std::uint32_t width, std::uint32_t height, bool fullscreen = false);

	// Over the whole of the monitor the window is on, or back where and as large as it was.
	void SetFullscreen(bool fullscreen);

	bool IsFullscreen() const;

	// The window, and GLFW with it: one window a process at a time.
	~Window();

	GLFWwindow *GetGLFWWindow() const
	{
		return m_glfwWindow;
	}

	bool HasBeenResized() const
	{
		return m_hasBeenResized;
	}

	void HasBeenResized(bool hasBeenResized)
	{
		m_hasBeenResized = hasBeenResized;
	}

	VkExtent2D GetWindowExtents() const;

	bool IsOffscreen() const
	{
		return m_offscreen;
	}

  private:
	static void OnFramebufferResize(GLFWwindow *m_glfwWindow, int width, int height);

	GLFWwindow *m_glfwWindow{nullptr};

	// Where the window was, and how large, when it last was one, in screen coordinates.
	int m_windowedX{0};
	int m_windowedY{0};
	int m_windowedWidth{0};
	int m_windowedHeight{0};

	bool m_hasBeenResized{false};
	bool m_offscreen{false};
};
} // namespace Jettison::Render
