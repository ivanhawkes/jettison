// The GPU's pass timings (vulkan/GpuProfiler.h) on a device, frames recorded into one-off command
// buffers, each waited on, in place of the renderer's frames.

#include "vulkan/GpuProfiler.h"

#include <doctest/doctest.h>

#include <string>
#include <utility>
#include <vector>

#include "DeviceFixture.h"

using namespace Jettison::Render;


TEST_CASE("GPU profiler: a reset's means take no frame recorded before it")
{
	const TestDevice device;
	if (!device.context)
	{
		MESSAGE("no Vulkan device, not run: " << device.why);
		return;
	}
	constexpr std::uint32_t kSlots = 2;
	GpuProfiler profiler{device.context, kSlots, {"only"}};
	profiler.Init();
	const auto record = [&](std::uint32_t slot)
	{
		Owned<VkCommandBuffer> commandBuffer = device.context->BeginSingleTimeCommands();
		profiler.BeginFrame(commandBuffer, slot);
		profiler.BeginPass(commandBuffer, slot, 0);
		profiler.EndPass(commandBuffer, slot, 0);
		device.context->EndSingleTimeCommands(std::move(commandBuffer));
	};

	// Both slots recorded in the warm-up and read after the reset count for nothing.
	record(0);
	record(1);
	profiler.ResetMeans();
	profiler.Collect(0);
	profiler.Collect(1);
	CHECK(profiler.MeasuredFrames() == 0);

	// What is recorded after it does.
	record(0);
	profiler.Collect(0);
	CHECK(profiler.MeasuredFrames() == 1);
}
