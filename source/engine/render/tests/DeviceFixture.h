#pragma once

#include <cmath>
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

// What tests draw on, by part of its name: lavapipe, which draws the same on every machine. Never
// another in its place: that would be a real card, which others may be using and a test may hang.
inline constexpr const char *kTestDevice = "llvmpipe";

// The environment variable by which scripts/driver-probe.sh names a card, for the one test that may.
inline constexpr const char *kProbeCard = "JETTISON_PROBE_GPU";

// A device for a test that runs on one, made with no window shown and no surface (the offscreen
// path the renderer's own --offscreen takes), and destroyed with it. Where it cannot be made, context
// is null and why says what stopped it, so a machine without lavapipe reports the test as not run and
// does not fail it. A runner that provides a device (ci.sh's lavapipe) sets kRequireDevice, and a
// device that cannot be made then throws its reason instead, so a device that fails to start does not
// pass the GPU tests with nothing checked.
//
// The device is checked for a leak as it is destroyed (its allocator reports every allocation still
// live as it goes), so a test frees what it makes, declaring it after the device.
struct TestDevice
{
	// By part of its name. Only the test that scripts/driver-probe.sh runs asks for a card.
	explicit TestDevice(const char *requested = kTestDevice);

	~TestDevice();

	TestDevice(const TestDevice &) = delete;

	TestDevice &operator=(const TestDevice &) = delete;

	std::shared_ptr<Window> window;
	std::shared_ptr<DeviceContext> context;
	std::string why;
};

// The whole renderer offscreen and initialised, on kTestDevice; null where there is none, with why
// logged as a message, and one that will not start throws. The options' own device and offscreen are
// not read. Settled, its materials' pipelines are waited for (RendererOptions::drawEveryFrame) and what
// comes in late is whole at once, so its frames are the same every time. Presented, it draws to a
// swapchain rather than to images of its own: that of a surface with no display
// (VK_EXT_headless_surface), which GLFW's null platform makes. No suite opens a window: every platform
// asked of GLFW is that one here.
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
