#pragma once

#include <memory>
#include <string>

#include "vulkan/DeviceContext.h"
#include "vulkan/Model.h"

namespace Jettison::Render
{
// A device for a test that runs on one, made with no window shown and no surface (the offscreen
// path the renderer's own --offscreen takes), and destroyed with it. Lavapipe where the loader lists
// it, asked for by name, since it draws the same on every machine; any other usable device when it
// does not. Where none can be made, context is null and why says what stopped it, so a machine with no
// Vulkan driver reports the test as not run and does not fail it.
//
// The device is checked for a leak as it is destroyed (DeviceContext::DestroyAllocator reports every
// allocation still live), so a test frees what it makes.
struct TestDevice
{
	TestDevice();

	~TestDevice();

	TestDevice(const TestDevice &) = delete;

	TestDevice &operator=(const TestDevice &) = delete;

	std::shared_ptr<Window> window;
	std::shared_ptr<DeviceContext> context;
	std::string why;
};

// Frees the buffers a model's Upload made, as the model cache does once no frame reads them.
void ReleaseModel(DeviceContext &context, Model &model);
} // namespace Jettison::Render
