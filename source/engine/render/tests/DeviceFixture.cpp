#include "DeviceFixture.h"

#include <GLFW/glfw3.h>

#include <doctest/doctest.h>

#include <cstdint>
#include <cstdlib>
#include <exception>
#include <format>
#include <fstream>
#include <set>
#include <stdexcept>
#include <string>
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
// Before main, and so before the first instance: the loader opens lavapipe's driver alone, since a
// driver it only lists holds its cards open all the same. It is the shell's, where that names one, as
// two of them in a process break each other (docs/faults-of-others.md); or any, by its manifest's file
// name. A machine without lavapipe has no driver then, and its tests are not run.
[[maybe_unused]] const bool kLavapipeAlone = []
{
	if (std::getenv(kProbeCard) != nullptr)
		return false;
	const char *pManifest = std::getenv("JETTISON_LAVAPIPE_ICD");
	return pManifest != nullptr ? ::setenv("VK_DRIVER_FILES", pManifest, 0) == 0
	                            : ::setenv("VK_LOADER_DRIVERS_SELECT", "*lvp*", 0) == 0;
}();


// Two lavapipes, each on an LLVM of its own, break each other with no word of it.
void CheckOneCompiler()
{
	std::ifstream maps{"/proc/self/maps"};
	std::set<std::string> compilers;
	for (std::string line; std::getline(maps, line);)
		if (const std::size_t path = line.find('/'); line.find("libLLVM") != std::string::npos)
			compilers.insert(line.substr(path));
	if (compilers.size() > 1)
		throw std::runtime_error(
		    std::format(
		        "two LLVMs are loaded, {} and {}: lavapipe draws wrong or crashes by them, so give "
		        "VK_DRIVER_FILES one driver (docs/faults-of-others.md)",
		        *compilers.begin(), *compilers.rbegin()));
}
} // namespace


TestDevice::TestDevice(const char *requested)
    : window{std::make_shared<Window>()}, context{std::make_shared<DeviceContext>(window)}
{
	context->SetRequestedDevice(requested);
	try
	{
		window->Init(true, kDefaultWindowWidth, kDefaultWindowHeight);
		context->Init();
	}
	catch (const std::exception &error)
	{
		why = error.what();
		context.reset();
		window.reset();
	}
	CheckOneCompiler();
	if (context)
		return;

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
