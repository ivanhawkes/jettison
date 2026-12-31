// What the renderer does when Vulkan refuses a call or answers a list short: this binary's own
// vkAllocateCommandBuffers, vkQueueSubmit, vkEnumerateDeviceExtensionProperties, vkDeviceWaitIdle,
// vkWaitForFences, vkResetFences, vkGetQueryPoolResults and vkGetPhysicalDeviceFormatProperties stand
// in front of the loader's, which they find by RTLD_NEXT, and refuse, shorten or change the next call
// a test asks them to, passing every other one on.

#include <doctest/doctest.h>

#include <dlfcn.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include <jettison/jobs/IoWorker.h>
#include <jettison/jobs/WorkerPool.h>
#include <jettison/render/DebugDraw.h>
#include <jettison/render/IRenderer.h>
#include <jettison/render/Overlay.h>
#include <jettison/render/Texture.h>
#include <jettison/resource/ResourceManager.h>
#include <jettison/scene/Components.h>
#include <jettison/scene/Scene.h>
#include <jettison/test/Checks.h>
#include <jettison/test/LogCapture.h>
#include <jettison/vfs/FileSystem.h>

#include "DeviceFixture.h"
#include "vulkan/Enumerate.h"
#include "vulkan/GpuProfiler.h"
#include "vulkan/MaterialCache.h"
#include "vulkan/ModelCache.h"
#include "vulkan/PipelineCache.h"
#include "vulkan/TextureUpload.h"

namespace
{
VkResult refuseAllocate = VK_SUCCESS;
VkResult refuseSubmit = VK_SUCCESS;
VkResult refuseExtensionCount = VK_SUCCESS;
VkResult refuseWaitIdle = VK_SUCCESS;
VkResult refuseReset = VK_SUCCESS;
VkResult refuseQueries = VK_SUCCESS;

// The wait refused, after that many let through.
VkResult refuseWait = VK_SUCCESS;
int waitsBefore = 0;

// Every device says it cannot sample the depth the frame is drawn with.
bool hideSampledDepth = false;

// The submissions made.
int submissions = 0;

// The next list of device extensions is given room for one fewer than the count said, as when the
// list grows between the two calls, and the loader answers VK_INCOMPLETE.
bool shortenExtensions = false;


template <typename Function> Function Next(const char *name)
{
	return reinterpret_cast<Function>(dlsym(RTLD_NEXT, name));
}
} // namespace


extern "C" VKAPI_ATTR VkResult VKAPI_CALL vkAllocateCommandBuffers(
    VkDevice device, const VkCommandBufferAllocateInfo *pAllocateInfo, VkCommandBuffer *pCommandBuffers)
{
	static const auto next = Next<PFN_vkAllocateCommandBuffers>("vkAllocateCommandBuffers");
	if (const VkResult refused = std::exchange(refuseAllocate, VK_SUCCESS); refused != VK_SUCCESS)
		return refused;
	return next(device, pAllocateInfo, pCommandBuffers);
}


extern "C" VKAPI_ATTR VkResult VKAPI_CALL
vkQueueSubmit(VkQueue queue, uint32_t submitCount, const VkSubmitInfo *pSubmits, VkFence fence)
{
	static const auto next = Next<PFN_vkQueueSubmit>("vkQueueSubmit");
	if (const VkResult refused = std::exchange(refuseSubmit, VK_SUCCESS); refused != VK_SUCCESS)
		return refused;
	++submissions;
	return next(queue, submitCount, pSubmits, fence);
}


extern "C" VKAPI_ATTR VkResult VKAPI_CALL vkEnumerateDeviceExtensionProperties(
    VkPhysicalDevice physicalDevice, const char *pLayerName, uint32_t *pPropertyCount,
    VkExtensionProperties *pProperties)
{
	static const auto next =
	    Next<PFN_vkEnumerateDeviceExtensionProperties>("vkEnumerateDeviceExtensionProperties");
	if (pProperties == nullptr)
	{
		if (const VkResult refused = std::exchange(refuseExtensionCount, VK_SUCCESS);
		    refused != VK_SUCCESS)
			return refused;
	}
	else if (std::exchange(shortenExtensions, false) && *pPropertyCount > 0)
		--*pPropertyCount;
	return next(physicalDevice, pLayerName, pPropertyCount, pProperties);
}


extern "C" VKAPI_ATTR VkResult VKAPI_CALL vkDeviceWaitIdle(VkDevice device)
{
	static const auto next = Next<PFN_vkDeviceWaitIdle>("vkDeviceWaitIdle");
	if (const VkResult refused = std::exchange(refuseWaitIdle, VK_SUCCESS); refused != VK_SUCCESS)
		return refused;
	return next(device);
}


// Refused once the wait is done, so a renderer that went on would still be safe to run here.
extern "C" VKAPI_ATTR VkResult VKAPI_CALL vkWaitForFences(
    VkDevice device, uint32_t fenceCount, const VkFence *pFences, VkBool32 waitAll, uint64_t timeout)
{
	static const auto next = Next<PFN_vkWaitForFences>("vkWaitForFences");
	const VkResult waited = next(device, fenceCount, pFences, waitAll, timeout);
	if (refuseWait != VK_SUCCESS && waitsBefore-- == 0)
		return std::exchange(refuseWait, VK_SUCCESS);
	return waited;
}


extern "C" VKAPI_ATTR VkResult VKAPI_CALL
vkResetFences(VkDevice device, uint32_t fenceCount, const VkFence *pFences)
{
	static const auto next = Next<PFN_vkResetFences>("vkResetFences");
	const VkResult reset = next(device, fenceCount, pFences);
	if (const VkResult refused = std::exchange(refuseReset, VK_SUCCESS); refused != VK_SUCCESS)
		return refused;
	return reset;
}


extern "C" VKAPI_ATTR VkResult VKAPI_CALL vkGetQueryPoolResults(
    VkDevice device, VkQueryPool queryPool, uint32_t firstQuery, uint32_t queryCount, size_t dataSize,
    void *pData, VkDeviceSize stride, VkQueryResultFlags flags)
{
	static const auto next = Next<PFN_vkGetQueryPoolResults>("vkGetQueryPoolResults");
	if (const VkResult refused = std::exchange(refuseQueries, VK_SUCCESS); refused != VK_SUCCESS)
		return refused;
	return next(device, queryPool, firstQuery, queryCount, dataSize, pData, stride, flags);
}


extern "C" VKAPI_ATTR void VKAPI_CALL vkGetPhysicalDeviceFormatProperties(
    VkPhysicalDevice physicalDevice, VkFormat format, VkFormatProperties *pFormatProperties)
{
	static const auto next =
	    Next<PFN_vkGetPhysicalDeviceFormatProperties>("vkGetPhysicalDeviceFormatProperties");
	next(physicalDevice, format, pFormatProperties);
	if (hideSampledDepth && format == VK_FORMAT_D32_SFLOAT_S8_UINT)
		pFormatProperties->optimalTilingFeatures &=
		    ~static_cast<VkFormatFeatureFlags>(VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT);
}

using namespace Jettison;
using namespace Jettison::Render;


namespace
{
std::vector<std::string> Names(const std::vector<VkExtensionProperties> &extensions)
{
	std::vector<std::string> names;
	names.reserve(extensions.size());
	for (const VkExtensionProperties &extension : extensions)
		names.emplace_back(extension.extensionName);
	return names;
}
} // namespace


TEST_CASE(
    "One-off submissions: a buffer or texture the device refuses to upload throws, leaving nothing")
{
	const TestDevice device;
	if (!device.context)
	{
		MESSAGE("no Vulkan device, not run: " << device.why);
		return;
	}
	DeviceContext &context = *device.context;
	const std::uint32_t before = context.LiveAllocations();
	const std::uint32_t bytes = 64;
	const std::vector<std::uint8_t> data(bytes, 7);

	refuseAllocate = VK_ERROR_OUT_OF_HOST_MEMORY;
	CHECK_THROWS_AS(
	    context.CreateDeviceBuffer(data.data(), bytes, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, "refused"),
	    std::runtime_error);
	CHECK(context.LiveAllocations() == before);

	// A texture of one 4 x 4 level.
	TextureData texture;
	texture.width = 4;
	texture.height = 4;
	texture.format = TextureFormat::Rgba8Unorm;
	texture.bytes.assign(std::size_t{4} * 4 * 4, std::byte{255});
	texture.levels.push_back({4, 4, 0, texture.bytes.size()});
	refuseSubmit = VK_ERROR_OUT_OF_DEVICE_MEMORY;
	Image image;
	Owned<VkImageView> view;
	CHECK_THROWS_AS(UploadTexture(context, texture, "refused", image, view), std::runtime_error);
	CHECK(view == VK_NULL_HANDLE);
	CHECK(context.LiveAllocations() == before);

	// Nothing is left refused: the next uploads go through, in the submission after them, which keeps
	// their staging buffers until it is done.
	submissions = 0;
	const Buffer buffer =
	    context.CreateDeviceBuffer(data.data(), bytes, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, "kept");
	const Buffer other =
	    context.CreateDeviceBuffer(data.data(), bytes, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, "other");
	CHECK(submissions == 0);
	CHECK(context.LiveAllocations() == before + 4);
	context.Finish();
	CHECK(submissions == 1);
	CHECK(context.LiveAllocations() == before + 2);

	// More than may be kept is kept by itself: what comes after it has it go first.
	const std::vector<std::byte> much(DeviceContext::kMostAhead + 4);
	const Buffer large = context.CreateDeviceBuffer(
	    much.data(), much.size(), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, "large");
	CHECK(submissions == 1);
	CHECK(context.LiveAllocations() == before + 4);
	const Buffer after =
	    context.CreateDeviceBuffer(data.data(), bytes, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, "after");
	CHECK(submissions == 2);
	CHECK(context.LiveAllocations() == before + 5);
}


namespace
{
// A device-local buffer of one word, its copy ahead of the next submission.
Buffer Word(DeviceContext &context, std::uint32_t word)
{
	return context.CreateDeviceBuffer(
	    &word, sizeof word, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
	    "word");
}


// What the device holds in it, once all that is ahead is done.
std::uint32_t WordIn(DeviceContext &context, const Buffer &buffer)
{
	const Buffer readback = context.CreateBuffer(
	    sizeof(std::uint32_t), VK_BUFFER_USAGE_TRANSFER_DST_BIT, MemoryUse::Readback, "word-readback");
	Owned<VkCommandBuffer> commands = context.BeginSingleTimeCommands();
	const VkBufferCopy whole{0, 0, sizeof(std::uint32_t)};
	vkCmdCopyBuffer(commands, buffer.handle, readback.handle, 1, &whole);
	VkMemoryBarrier2 read{};
	read.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER_2;
	read.srcStageMask = VK_PIPELINE_STAGE_2_COPY_BIT;
	read.srcAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
	read.dstStageMask = VK_PIPELINE_STAGE_2_HOST_BIT;
	read.dstAccessMask = VK_ACCESS_2_HOST_READ_BIT;
	VkDependencyInfo dependency{};
	dependency.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO;
	dependency.memoryBarrierCount = 1;
	dependency.pMemoryBarriers = &read;
	vkCmdPipelineBarrier2(commands, &dependency);
	context.EndSingleTimeCommands(std::move(commands));
	std::uint32_t word = 0;
	context.ReadBuffer(readback, &word, sizeof word);
	return word;
}
} // namespace


TEST_CASE("One-off submissions: one refused loses none of the copies that were to go with it")
{
	const TestDevice device;
	if (!device.context)
	{
		MESSAGE("no Vulkan device, not run: " << device.why);
		return;
	}
	DeviceContext &context = *device.context;
	const std::uint32_t before = context.LiveAllocations();
	const Buffer first = Word(context, 51);

	// A texture by itself, as a model's own image is beside the buffers made before it.
	TextureData texture;
	texture.width = 4;
	texture.height = 4;
	texture.format = TextureFormat::Rgba8Unorm;
	texture.bytes.assign(std::size_t{4} * 4 * 4, std::byte{255});
	texture.levels.push_back({4, 4, 0, texture.bytes.size()});
	for (int time = 0; time < 2; ++time)
	{
		refuseSubmit = VK_ERROR_OUT_OF_DEVICE_MEMORY;
		Image image;
		Owned<VkImageView> view;
		CHECK_THROWS_AS(UploadTexture(context, texture, "refused", image, view), std::runtime_error);
	}
	CHECK(context.LiveAllocations() == before + 2);

	// And what comes after it goes on after it, all in one submission.
	const Buffer second = Word(context, 52);
	submissions = 0;
	context.Finish();
	CHECK(submissions == 1);
	CHECK(context.LiveAllocations() == before + 2);
	CHECK(WordIn(context, first) == 51);
	CHECK(WordIn(context, second) == 52);
}


TEST_CASE("Copies ahead: a buffer whose room cannot be made is not left copied to")
{
	const TestDevice device;
	if (!device.context)
	{
		MESSAGE("no Vulkan device, not run: " << device.why);
		return;
	}
	DeviceContext &context = *device.context;
	const std::uint32_t before = context.LiveAllocations();
	const Buffer first = Word(context, 51);
	const std::vector<std::byte> much(DeviceContext::kMostAhead);
	const auto large = [&]
	{
		return context.CreateDeviceBuffer(
		    much.data(), much.size(), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, "large");
	};

	// By the commands that would make it, and by their submission.
	refuseAllocate = VK_ERROR_OUT_OF_HOST_MEMORY;
	CHECK_THROWS_AS(large(), std::runtime_error);
	CHECK(refuseAllocate == VK_SUCCESS);
	CHECK(context.LiveAllocations() == before + 2);
	refuseSubmit = VK_ERROR_OUT_OF_DEVICE_MEMORY;
	CHECK_THROWS_AS(large(), std::runtime_error);
	CHECK(refuseSubmit == VK_SUCCESS);
	CHECK(context.LiveAllocations() == before + 2);

	const Buffer made = large();
	context.Finish();
	CHECK(context.LiveAllocations() == before + 2);
	CHECK(WordIn(context, first) == 51);
}


TEST_CASE("Texture staging: textures are submitted with a frame, and by themselves only past its room")
{
	const TestDevice device;
	if (!device.context)
	{
		MESSAGE("no Vulkan device, not run: " << device.why);
		return;
	}
	DeviceContext &context = *device.context;
	const auto texture = [](std::uint32_t side)
	{
		TextureData data;
		data.width = side;
		data.height = side;
		data.format = TextureFormat::Rgba8Unorm;
		data.bytes.assign(std::size_t{side} * side * 4, std::byte{255});
		data.levels.push_back({side, side, 0, data.bytes.size()});
		return data;
	};
	struct Made
	{
		Image image;
		Owned<VkImageView> view;
	};
	TextureStaging staging{context, 2};
	std::vector<Made> made;
	const auto stage = [&](std::uint32_t side)
	{
		Made &next = made.emplace_back();
		staging.Stage(texture(side), "staged", next.image, next.view);
	};
	const auto record = [&]
	{
		Owned<VkCommandBuffer> frame = context.BeginSingleTimeCommands();
		staging.Record(frame);
		context.EndSingleTimeCommands(std::move(frame));
	};

	// The buffer is made once, and nothing is submitted until the frame is.
	stage(4);
	const std::uint32_t live = context.LiveAllocations();
	submissions = 0;
	stage(4);
	CHECK(submissions == 0);
	CHECK(context.LiveAllocations() == live + 1);
	CHECK(staging.Staged());
	record();
	CHECK_FALSE(staging.Staged());

	// 16 MiB leaves no room for as much again, which submits the first by itself.
	stage(2048);
	CHECK_FALSE(staging.Fits(std::size_t{16} * 1024 * 1024));
	submissions = 0;
	stage(2048);
	CHECK(submissions == 1);
	CHECK(staging.Staged());

	// One no frame has room for goes at once, and leaves what is staged.
	stage(2560);
	CHECK(submissions == 2);
	CHECK(staging.Staged());
	record();

	// Refused, it leaves nothing, and what was staged before it goes with the frame.
	stage(2048);
	const std::uint32_t before = context.LiveAllocations();
	refuseSubmit = VK_ERROR_OUT_OF_DEVICE_MEMORY;
	Made refused;
	CHECK_THROWS_AS(
	    staging.Stage(texture(2048), "refused", refused.image, refused.view), std::runtime_error);
	CHECK(context.LiveAllocations() == before);
	CHECK(staging.Staged());
	record();
}


TEST_CASE("Device queries: a list that grew is asked for again, and a refused one throws")
{
	const TestDevice device;
	if (!device.context)
	{
		MESSAGE("no Vulkan device, not run: " << device.why);
		return;
	}
	const VkPhysicalDevice physicalDevice = device.context->GetPhysicalDevice();
	const std::vector<std::string> whole = Names(DeviceExtensions(physicalDevice));
	REQUIRE_FALSE(whole.empty());

	shortenExtensions = true;
	CHECK(Names(DeviceExtensions(physicalDevice)) == whole);
	CHECK_FALSE(shortenExtensions);

	refuseExtensionCount = VK_ERROR_OUT_OF_HOST_MEMORY;
	CHECK_THROWS_AS(DeviceExtensions(physicalDevice), std::runtime_error);
	CHECK(Names(DeviceExtensions(physicalDevice)) == whole);
}


TEST_CASE("Device queries: a list that shrank between the count and the list is cut to it")
{
	std::vector<int> list{1, 2, 3};
	const auto query = [&list](uint32_t *pCount, int *pItems)
	{
		if (pItems == nullptr)
		{
			*pCount = static_cast<uint32_t>(list.size());
			list.pop_back();
			return VK_SUCCESS;
		}
		*pCount = std::min(*pCount, static_cast<uint32_t>(list.size()));
		std::copy_n(list.begin(), *pCount, pItems);
		return VK_SUCCESS;
	};
	CHECK(Enumerate<int>("a shrinking list", query) == std::vector<int>{1, 2});
}


TEST_CASE("Window wait: a device that cannot go idle after a resize throws before any recreate")
{
	const TestDevice device;
	if (!device.context)
	{
		MESSAGE("no Vulkan device, not run: " << device.why);
		return;
	}
	refuseWaitIdle = VK_ERROR_OUT_OF_HOST_MEMORY;
	CHECK_THROWS_AS((void)device.context->WaitOnWindowResized(), std::runtime_error);
	CHECK(device.context->WaitOnWindowResized());
}


TEST_CASE("OffscreenRenderer: one lavapipe refuses throws why, and no other device is tried")
{
	Vfs::FileSystem files;
	files.AddMount({"assets", JETTISON_ENGINE_ASSET_DIR, false});
	Jobs::IoWorker worker;
	Jobs::WorkerPool workers{2};
	const auto made = [&]
	{
		Resource::ResourceManager resources{files, worker, {.hotReload = false}};
		return OffscreenRenderer(files, resources, workers) != nullptr;
	};
	if (!made())
		return;
	refuseAllocate = VK_ERROR_OUT_OF_HOST_MEMORY;
	const std::string refusal = Test::Refusal([&] { (void)made(); });
	refuseAllocate = VK_SUCCESS;
	CAPTURE(refusal);
	CHECK(Test::Contains(refusal, "command buffer"));
}


TEST_CASE("Frames: a fence the device will not wait on or reset ends the frame with nothing submitted")
{
	Vfs::FileSystem files;
	files.AddMount({"assets", JETTISON_ENGINE_ASSET_DIR, false});
	Jobs::IoWorker worker;
	Jobs::WorkerPool workers{2};
	Resource::ResourceManager resources{files, worker, {.hotReload = false}};
	Scene::Scene scene{&resources};
	scene.Registry().storage<Scene::HiddenComponent>();
	const std::unique_ptr<IRenderer> pRenderer = OffscreenRenderer(files, resources, workers);
	if (!pRenderer)
		return;
	const auto frame = [&]
	{
		pRenderer->BeginUi();
		pRenderer->EndUi();
		(void)pRenderer->Render(scene, {}, {}, {}, 0.0);
	};
	for (int settled = 0; settled < 4; ++settled)
		frame();

	SUBCASE("the slot's")
	{
		refuseWait = VK_ERROR_OUT_OF_HOST_MEMORY;
		waitsBefore = 0;
	}
	SUBCASE("the image's")
	{
		refuseWait = VK_ERROR_OUT_OF_HOST_MEMORY;
		waitsBefore = 1;
	}
	SUBCASE("the reset")
	{
		refuseReset = VK_ERROR_OUT_OF_HOST_MEMORY;
	}
	const int before = submissions;
	CHECK_THROWS_AS(frame(), std::runtime_error);
	CHECK(submissions == before);
	CHECK(refuseWait == VK_SUCCESS);
	CHECK(refuseReset == VK_SUCCESS);
}


TEST_CASE("GPU profiler: timestamps the device will not read are said once, and measure nothing")
{
	const TestDevice device;
	if (!device.context)
	{
		MESSAGE("no Vulkan device, not run: " << device.why);
		return;
	}
	const Test::LogCapture warnings{"render", Core::Severity::Warning};
	GpuProfiler profiler{device.context, 1, {"only"}};
	profiler.Init();
	const auto measure = [&]
	{
		Owned<VkCommandBuffer> commandBuffer = device.context->BeginSingleTimeCommands();
		profiler.BeginFrame(commandBuffer, 0);
		profiler.BeginPass(commandBuffer, 0, 0);
		profiler.EndPass(commandBuffer, 0, 0);
		device.context->EndSingleTimeCommands(std::move(commandBuffer));
		profiler.Collect(0);
	};
	for (int refused = 0; refused < 2; ++refused)
	{
		refuseQueries = VK_ERROR_OUT_OF_HOST_MEMORY;
		measure();
	}
	CHECK(profiler.MeasuredFrames() == 0);
	CHECK(warnings.Messages().size() == 1);
	measure();
	CHECK(profiler.MeasuredFrames() == 1);
}


TEST_CASE("Device choice: a device that cannot sample the depth it draws with is not chosen")
{
	{
		const TestDevice device;
		if (!device.context)
		{
			MESSAGE("no Vulkan device, not run: " << device.why);
			return;
		}
	}
	hideSampledDepth = true;
	std::string why;
	try
	{
		const TestDevice device;
		why = device.why;
	}

	// Thrown, where the runner asks for a device (kRequireDevice).
	catch (const std::runtime_error &error)
	{
		why = error.what();
	}
	hideSampledDepth = false;
	CAPTURE(why);
	CHECK(why.find("depth") != std::string::npos);
}


TEST_CASE("ModelCache: a level that will not upload leaves the model drawn as it is and nothing busy")
{
	const TestDevice device;
	if (!device.context)
	{
		MESSAGE("no Vulkan device, not run: " << device.why);
		return;
	}
	constexpr std::uint32_t kFramesInFlight = 2;
	Vfs::FileSystem files;
	Jobs::IoWorker worker;
	Resource::ResourceManager manager{files, worker, {.hotReload = false}};
	PipelineCache pipelines{device.context, files};
	MaterialCache materials{device.context, files, manager, pipelines, kFramesInFlight};
	ModelCache cache{device.context, files, manager, materials, kFramesInFlight};
	cache.Init(false);
	Scene::MeshComponent mesh;
	mesh.shape = Scene::Shape::Sphere;
	std::uint64_t frame = 0;
	const Model *pModel = nullptr;
	const auto step = [&](std::uint32_t levels, VkResult refused = VK_SUCCESS)
	{
		++frame;
		device.context->Finish();
		cache.BeginFrame(frame, static_cast<std::uint32_t>(frame % kFramesInFlight));
		refuseAllocate = refused;
		pModel = cache.Resolve(mesh)->meshes.front().get();
		cache.LoadLevels(0);
		refuseAllocate = VK_SUCCESS;
		cache.WantLevels(*pModel, levels);
	};
	for (int settled = 0; settled < 3; ++settled)
		step(1);
	REQUIRE(pModel->LevelsLoaded() == 1);
	REQUIRE_FALSE(cache.Streaming());

	// Refused as often as it is asked for, which is once: a run that waits for the levels goes on.
	const Test::LogCapture warnings{"render", Core::Severity::Warning};
	for (int refused = 0; refused < 5; ++refused)
		step(2, VK_ERROR_OUT_OF_DEVICE_MEMORY);
	CHECK(pModel->LevelsLoaded() == 1);
	CHECK_FALSE(cache.Streaming());
	CHECK(warnings.Messages().size() == 1);

	// Asked for again in a while, when there may be room.
	for (std::uint64_t wait = 0; wait <= ModelCache::kModelIdleFrames; ++wait)
		step(2);
	CHECK(pModel->LevelsLoaded() == 2);
	CHECK_FALSE(cache.Streaming());
}


TEST_CASE("ModelCache: many models that want finer levels at once are given them a few a frame")
{
	const TestDevice device;
	if (!device.context)
	{
		MESSAGE("no Vulkan device, not run: " << device.why);
		return;
	}
	constexpr std::uint32_t kFramesInFlight = 2;
	constexpr std::uint32_t kModels = 2 * ModelCache::kModelsGrownAFrame + 1;
	Vfs::FileSystem files;
	Jobs::IoWorker worker;
	Resource::ResourceManager manager{files, worker, {.hotReload = false}};
	PipelineCache pipelines{device.context, files};
	MaterialCache materials{device.context, files, manager, pipelines, kFramesInFlight};
	ModelCache cache{device.context, files, manager, materials, kFramesInFlight};
	cache.Init(false);
	std::uint64_t frame = 0;
	const auto step = [&](std::uint32_t levels)
	{
		++frame;
		device.context->Finish();
		cache.BeginFrame(frame, static_cast<std::uint32_t>(frame % kFramesInFlight));
		std::vector<const Model *> models;
		for (std::uint32_t index = 0; index < kModels; ++index)
		{
			Scene::MeshComponent mesh;
			mesh.shape = Scene::Shape::Sphere;
			mesh.color = glm::vec3{static_cast<float>(index) / kModels};
			models.push_back(cache.Resolve(mesh)->meshes.front().get());
		}
		cache.LoadLevels(0);
		for (const Model *pModel : models)
			cache.WantLevels(*pModel, levels);
		return std::ranges::count_if(
		    models, [](const Model *pModel) { return pModel->LevelsLoaded() == 2; });
	};
	for (int settled = 0; settled < 8; ++settled)
		step(1);
	REQUIRE(step(2) == 0);
	CHECK(step(2) == ModelCache::kModelsGrownAFrame);
	CHECK(cache.Streaming());
	CHECK(step(2) == 2 * ModelCache::kModelsGrownAFrame);
	CHECK(step(2) == kModels);
	step(2);
	CHECK_FALSE(cache.Streaming());
}
