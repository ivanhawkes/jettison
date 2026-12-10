// The swapchain's recreation waits for a minimized window's framebuffer to have a size
// (DeviceContext::WaitOnWindowResized), on GLFW's null platform, where the test sets the size and the
// close request itself.

#include <doctest/doctest.h>

#include <GLFW/glfw3.h>

#include "DeviceFixture.h"

using namespace Jettison::Render;


TEST_CASE("Window wait: a framebuffer with a size is not waited on, and a close ends the wait")
{
	const TestDevice device;
	if (!device.context)
	{
		MESSAGE("no Vulkan device, not run: " << device.why);
		return;
	}
	GLFWwindow *pWindow = device.window->GetGLFWWindow();
	CHECK(device.context->WaitOnWindowResized());

	// Minimized to nothing and asked to close: the wait gives up, saying so, for the frame loop to
	// leave rather than wait for a restore that is not coming.
	glfwSetWindowSize(pWindow, 0, 0);
	glfwSetWindowShouldClose(pWindow, GLFW_TRUE);
	CHECK_FALSE(device.context->WaitOnWindowResized());
}
