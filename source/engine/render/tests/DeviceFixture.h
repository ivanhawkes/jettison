#pragma once

#include <cmath>
#include <initializer_list>
#include <memory>
#include <numbers>
#include <string>

#include <jettison/render/IRenderer.h>
#include <jettison/scene/Components.h>

#include "vulkan/DeviceContext.h"
#include "vulkan/Model.h"

namespace Jettison::Render
{
// The environment variable that, set and not empty, makes a TestDevice that cannot be made throw.
inline constexpr const char *kRequireDevice = "JETTISON_REQUIRE_DEVICE";

// A device for a test that runs on one, made with no window shown and no surface (the offscreen
// path the renderer's own --offscreen takes), and destroyed with it. Lavapipe where the loader lists
// it, asked for by name, since it draws the same on every machine; any other usable device when it
// does not. Where none can be made, context is null and why says what stopped it, so a machine with no
// Vulkan driver reports the test as not run and does not fail it. A runner that provides a device
// (ci.sh's lavapipe) sets kRequireDevice, and a device that cannot be made then throws its reason
// instead, so a device that fails to start does not pass the GPU tests with nothing checked.
//
// The device is checked for a leak as it is destroyed (its allocator reports every allocation still
// live as it goes), so a test frees what it makes, declaring it after the device.
struct TestDevice
{
	// The devices asked for by name in turn, "" for the one device choice gives: lavapipe by
	// preference, since it draws the same on every machine.
	explicit TestDevice(std::initializer_list<const char *> requested = {"llvmpipe", ""});

	~TestDevice();

	TestDevice(const TestDevice &) = delete;

	TestDevice &operator=(const TestDevice &) = delete;

	std::shared_ptr<Window> window;
	std::shared_ptr<DeviceContext> context;
	std::string why;
};

// The whole renderer offscreen and initialised, on the device a TestDevice takes; null where there is
// none, with why logged as a message. The options' own device and offscreen are not read. Settled, its
// materials' pipelines are waited for (RendererOptions::drawEveryFrame) and what comes in late is whole
// at once, so its frames are the same every time. Presented, it draws to a swapchain rather than to
// images of its own: that of a surface with no display (VK_EXT_headless_surface), which GLFW's null
// platform makes. No suite opens a window: every platform asked of GLFW is that one here.
std::unique_ptr<IRenderer> OffscreenRenderer(
    const Vfs::FileSystem &assets, Resource::ResourceManager &resources, Jobs::WorkerPool &workers,
    RendererOptions options = {}, bool settled = true, bool presented = false);

// The lumens of a point light of so many candelas.
constexpr float PointLumens(float candelas)
{
	return candelas * 4.0f * std::numbers::pi_v<float>;
}

// The exposure value that shows light so many times as bright as the one a scene has by default does.
inline float ExposureShowing(float times)
{
	return Scene::kDefaultExposureValue - std::log2(times);
}

// Frees the buffers a model's Upload made, as the model cache does once no frame reads them.
void ReleaseModel(DeviceContext &context, Model &model);
} // namespace Jettison::Render
