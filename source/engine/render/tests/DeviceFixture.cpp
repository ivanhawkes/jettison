#include "DeviceFixture.h"

#include <GLFW/glfw3.h>

#include <doctest/doctest.h>

#include <cstdint>
#include <cstdlib>
#include <exception>
#include <format>
#include <stdexcept>
#include <utility>

// In place of the one the module calls (the target's link options).
extern "C" void __real_glfwInitHint(int hint, int value);
extern "C" void __wrap_glfwInitHint(int hint, int value);


extern "C" void __wrap_glfwInitHint(int hint, int value)
{
	__real_glfwInitHint(hint, hint == GLFW_PLATFORM ? GLFW_PLATFORM_NULL : value);
}


namespace Jettison::Render
{
namespace
{
// Before main, and so before the first instance: the loader opens lavapipe's driver alone, by its
// manifest's file name, since a driver it only lists holds its cards open all the same. A machine
// without lavapipe has no driver then, and its tests are not run.
[[maybe_unused]] const bool kLavapipeAlone =
    std::getenv(kProbeCard) == nullptr && ::setenv("VK_LOADER_DRIVERS_SELECT", "*lvp*", 0) == 0;
} // namespace


TestDevice::TestDevice(const char *requested)
    : window{std::make_shared<Window>()}, context{std::make_shared<DeviceContext>(window)}
{
	context->SetRequestedDevice(requested);
	try
	{
		window->Init(true, kDefaultWindowWidth, kDefaultWindowHeight);
		context->Init();
		return;
	}
	catch (const std::exception &error)
	{
		why = error.what();
		context.reset();
		window.reset();
	}

	const char *required = std::getenv(kRequireDevice);
	if (required != nullptr && *required != '\0')
		throw std::runtime_error(
		    std::format("no Vulkan device, and {} asks for one: {}", kRequireDevice, why));
}


std::unique_ptr<IRenderer> OffscreenRenderer(
    const Vfs::FileSystem &assets, Resource::ResourceManager &resources, Jobs::WorkerPool &workers,
    RendererOptions options, bool settled, bool presented)
{
	options.drawEveryFrame = settled;
	static const std::string kNoDevice = TestDevice{}.why;
	if (!kNoDevice.empty())
	{
		MESSAGE("no Vulkan device, not run: " << kNoDevice);
		return nullptr;
	}
	options.offscreen = !presented;
	options.gpu = kTestDevice;
	std::unique_ptr<IRenderer> pRenderer =
	    CreateRenderer(assets, resources, workers, std::move(options));
	pRenderer->Init();
	if (settled)
		pRenderer->SetFadeInSeconds(0.0f);
	return pRenderer;
}


void ReleaseModel(DeviceContext &context, Model &model)
{
	context.Finish();
	Buffer vertices;
	Buffer indices;
	Buffer streams;
	Buffer meshlets;
	std::uint64_t stream = 0;
	model.TakeBuffers(vertices, indices, streams, meshlets, stream);
}


// The device before the window, which its surface, where it has one, is made on.
TestDevice::~TestDevice()
{
	if (context)
		check_vk_result(context->WaitIdle());
	context.reset();
}
} // namespace Jettison::Render
