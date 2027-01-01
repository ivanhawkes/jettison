// The pipelines made off the frame, and the file they are kept in. This binary's own
// vkCreateGraphicsPipelines, vkCreateComputePipelines, vkCreatePipelineCache and
// vkGetPipelineCacheData stand in front of the loader's, as those of InjectedResultTests.cpp do, and
// hold, refuse or answer as a test asks.
#include "vulkan/PipelineCache.h"

#include <doctest/doctest.h>

#include <dlfcn.h>

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <mutex>
#include <numeric>
#include <set>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

#include <jettison/core/File.h>
#include <jettison/jobs/IoWorker.h>
#include <jettison/jobs/WorkerPool.h>
#include <jettison/render/DebugDraw.h>
#include <jettison/render/IRenderer.h>
#include <jettison/render/Overlay.h>
#include <jettison/resource/ResourceManager.h>
#include <jettison/scene/Components.h>
#include <jettison/scene/Scene.h>
#include <jettison/test/LogCapture.h>
#include <jettison/test/Scratch.h>
#include <jettison/vfs/FileSystem.h>

#include "DeviceFixture.h"
#include "vulkan/PipelineCacheFile.h"

namespace
{
// Under the mutex: whether a creation waits, how many are waiting, how many of them may go on, how many
// were made, and what the ones that come next are refused with.
std::mutex pipelineMutex;
std::condition_variable pipelineChanged;
bool holdPipelines = false;
int waitingPipelines = 0;
int letPipelines = 0;
int madePipelines = 0;

// How many creations were asked for, compute ones among them.
int askedPipelines = 0;

// The layouts of those being made, waiting included, and whether one was destroyed meanwhile.
std::multiset<VkPipelineLayout> makingWith;
bool layoutGoneMeanwhile = false;
VkResult refusePipelines = VK_SUCCESS;

// What the driver's cache says it holds, in place of its own where it is not empty, since lavapipe's
// holds nothing; and what one was last made with. Read and written with no worker running.
std::vector<std::byte> driverData;
std::vector<std::byte> cacheMadeWith;
} // namespace


extern "C" VKAPI_ATTR VkResult VKAPI_CALL
vkGetPipelineCacheData(VkDevice device, VkPipelineCache cache, size_t *pSize, void *pData)
{
	static const auto next =
	    reinterpret_cast<PFN_vkGetPipelineCacheData>(dlsym(RTLD_NEXT, "vkGetPipelineCacheData"));
	if (driverData.empty())
		return next(device, cache, pSize, pData);
	if (pData != nullptr)
		std::memcpy(pData, driverData.data(), std::min(*pSize, driverData.size()));
	*pSize = driverData.size();
	return VK_SUCCESS;
}


extern "C" VKAPI_ATTR VkResult VKAPI_CALL vkCreatePipelineCache(
    VkDevice device, const VkPipelineCacheCreateInfo *pInfo, const VkAllocationCallbacks *pAllocator,
    VkPipelineCache *pCache)
{
	static const auto next =
	    reinterpret_cast<PFN_vkCreatePipelineCache>(dlsym(RTLD_NEXT, "vkCreatePipelineCache"));
	const auto *pData = static_cast<const std::byte *>(pInfo->pInitialData);
	cacheMadeWith.assign(pData, pData + pInfo->initialDataSize);
	VkPipelineCacheCreateInfo info = *pInfo;
	if (!driverData.empty())
		info.initialDataSize = 0;
	return next(device, &info, pAllocator, pCache);
}


extern "C" VKAPI_ATTR VkResult VKAPI_CALL vkCreateGraphicsPipelines(
    VkDevice device, VkPipelineCache cache, uint32_t count, const VkGraphicsPipelineCreateInfo *pInfos,
    const VkAllocationCallbacks *pAllocator, VkPipeline *pPipelines)
{
	static const auto next =
	    reinterpret_cast<PFN_vkCreateGraphicsPipelines>(dlsym(RTLD_NEXT, "vkCreateGraphicsPipelines"));
	{
		std::unique_lock lock{pipelineMutex};
		makingWith.insert(pInfos->layout);
		++askedPipelines;
		++waitingPipelines;
		pipelineChanged.wait(lock, [] { return !holdPipelines || letPipelines > 0; });
		--waitingPipelines;
		if (holdPipelines)
			--letPipelines;
		if (refusePipelines != VK_SUCCESS)
		{
			makingWith.extract(pInfos->layout);
			return refusePipelines;
		}
	}
	const VkResult result = next(device, cache, count, pInfos, pAllocator, pPipelines);
	const std::scoped_lock lock{pipelineMutex};
	makingWith.extract(pInfos->layout);
	++madePipelines;
	pipelineChanged.notify_all();
	return result;
}


extern "C" VKAPI_ATTR VkResult VKAPI_CALL vkCreateComputePipelines(
    VkDevice device, VkPipelineCache cache, uint32_t count, const VkComputePipelineCreateInfo *pInfos,
    const VkAllocationCallbacks *pAllocator, VkPipeline *pPipelines)
{
	static const auto next =
	    reinterpret_cast<PFN_vkCreateComputePipelines>(dlsym(RTLD_NEXT, "vkCreateComputePipelines"));
	{
		const std::scoped_lock lock{pipelineMutex};
		++askedPipelines;
	}
	return next(device, cache, count, pInfos, pAllocator, pPipelines);
}


extern "C" VKAPI_ATTR void VKAPI_CALL vkDestroyPipelineLayout(
    VkDevice device, VkPipelineLayout layout, const VkAllocationCallbacks *pAllocator)
{
	static const auto next =
	    reinterpret_cast<PFN_vkDestroyPipelineLayout>(dlsym(RTLD_NEXT, "vkDestroyPipelineLayout"));
	{
		const std::scoped_lock lock{pipelineMutex};
		layoutGoneMeanwhile = layoutGoneMeanwhile || makingWith.contains(layout);
	}
	next(device, layout, pAllocator);
}

using namespace Jettison;
using namespace Jettison::Render;


namespace
{
// Every creation waits from here until it goes, so a case that fails leaves no worker waiting.
struct Hold
{
	Hold()
	{
		const std::scoped_lock lock{pipelineMutex};
		holdPipelines = true;
		letPipelines = 0;
	}

	Hold(const Hold &) = delete;
	Hold &operator=(const Hold &) = delete;

	~Hold()
	{
		const std::scoped_lock lock{pipelineMutex};
		holdPipelines = false;
		pipelineChanged.notify_all();
	}

	// Lets one of those waiting be made, and waits for it: false where none waits.
	static bool LetOne()
	{
		std::unique_lock lock{pipelineMutex};
		if (waitingPipelines == 0)
			return false;
		const int made = madePipelines;
		++letPipelines;
		pipelineChanged.notify_all();
		pipelineChanged.wait(lock, [&] { return madePipelines > made; });
		return true;
	}

	static int Waiting()
	{
		const std::scoped_lock lock{pipelineMutex};
		return waitingPipelines;
	}
};


struct Refuse
{
	Refuse()
	{
		const std::scoped_lock lock{pipelineMutex};
		refusePipelines = VK_ERROR_OUT_OF_HOST_MEMORY;
	}

	Refuse(const Refuse &) = delete;
	Refuse &operator=(const Refuse &) = delete;

	~Refuse()
	{
		const std::scoped_lock lock{pipelineMutex};
		refusePipelines = VK_SUCCESS;
	}
};


// The debug lines' program in a mount of the test's own, and the layout and states it builds in.
struct Lines : Test::Scratch
{
	explicit Lines(const TestDevice &device)
	    : Test::Scratch{"pipeline-cache"}, handle{device.context->GetLogicalDevice()}
	{
		std::filesystem::create_directories(Path("mount/shaders"));
		for (const char *stage : {"vert", "frag"})
			std::filesystem::copy_file(
			    std::filesystem::path{JETTISON_ENGINE_ASSET_DIR} / "shaders" /
			        (std::string{"debug_line."} + stage + ".spv"),
			    Path("mount/shaders") / (std::string{"line."} + stage + ".spv"));
		files.AddMount({"base", Path("mount"), false});
		const VkDescriptorSetLayoutBinding binding{
		    0, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1, VK_SHADER_STAGE_VERTEX_BIT, nullptr};
		VkDescriptorSetLayoutCreateInfo setInfo{};
		setInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
		setInfo.bindingCount = 1;
		setInfo.pBindings = &binding;
		VkDescriptorSetLayout set = VK_NULL_HANDLE;
		REQUIRE(vkCreateDescriptorSetLayout(handle, &setInfo, nullptr, &set) == VK_SUCCESS);
		frameLayout = {handle, set};
		VkPipelineLayoutCreateInfo layoutInfo{};
		layoutInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
		layoutInfo.setLayoutCount = 1;
		layoutInfo.pSetLayouts = frameLayout.Address();
		VkPipelineLayout made = VK_NULL_HANDLE;
		REQUIRE(vkCreatePipelineLayout(handle, &layoutInfo, nullptr, &made) == VK_SUCCESS);
		layout = {handle, made};
	}

	PipelineKey Key(BlendMode blend) const
	{
		RenderState state;
		state.vertices = VertexLayout::Line;
		state.topology = VK_PRIMITIVE_TOPOLOGY_LINE_LIST;
		state.cullMode = VK_CULL_MODE_NONE;
		state.depthTest = false;
		state.depthWrite = false;
		state.blend = blend;
		state.colorFormat = VK_FORMAT_R8G8B8A8_UNORM;
		return {"line", state, layout};
	}

	// The program's file as a build that writes it again leaves it.
	void Rebuild() const
	{
		const std::filesystem::path file = Path("mount/shaders/line.frag.spv");
		std::filesystem::last_write_time(
		    file, std::filesystem::last_write_time(file) + std::chrono::seconds{5});
	}

	VkDevice handle{VK_NULL_HANDLE};
	Owned<VkDescriptorSetLayout> frameLayout;
	Owned<VkPipelineLayout> layout;
	Vfs::FileSystem files;
};


std::size_t Count(const std::vector<std::string> &messages, const std::string &text)
{
	return static_cast<std::size_t>(std::ranges::count_if(
	    messages, [&](const std::string &message) { return message.find(text) != std::string::npos; }));
}


// Until done, or a time no working machine takes.
template <typename Done> bool Within(const Done &done)
{
	const auto end = std::chrono::steady_clock::now() + std::chrono::minutes{2};
	while (!done())
	{
		if (std::chrono::steady_clock::now() > end)
			return false;
		std::this_thread::sleep_for(std::chrono::milliseconds{1});
	}
	return true;
}


VkPhysicalDeviceProperties SomeDevice()
{
	VkPhysicalDeviceProperties device{};
	device.vendorID = 0x10de;
	device.deviceID = 0x2d04;
	std::iota(
	    std::begin(device.pipelineCacheUUID), std::end(device.pipelineCacheUUID), std::uint8_t{1});
	return device;
}


std::vector<std::byte> DriverData(const VkPhysicalDeviceProperties &device)
{
	VkPipelineCacheHeaderVersionOne header{};
	header.headerSize = sizeof(header);
	header.headerVersion = VK_PIPELINE_CACHE_HEADER_VERSION_ONE;
	header.vendorID = device.vendorID;
	header.deviceID = device.deviceID;
	std::memcpy(header.pipelineCacheUUID, device.pipelineCacheUUID, VK_UUID_SIZE);
	std::vector<std::byte> data(sizeof(header) + 100, std::byte{7});
	std::memcpy(data.data(), &header, sizeof(header));
	return data;
}
} // namespace


TEST_CASE("Pipeline cache file: read as written, and refused when damaged or another driver's")
{
	const VkPhysicalDeviceProperties device = SomeDevice();
	const std::vector<std::byte> data = DriverData(device);
	const std::vector<std::byte> file = PipelineCacheFile(data);
	CHECK(ReadPipelineCacheFile(file, device) == data);

	// Any one byte changed, and a file cut short anywhere.
	for (std::size_t index = 0; index < file.size(); ++index)
	{
		CAPTURE(index);
		std::vector<std::byte> damaged = file;
		damaged[index] ^= std::byte{1};
		CHECK_THROWS_AS((void)ReadPipelineCacheFile(damaged, device), std::runtime_error);
		CHECK_THROWS_AS(
		    (void)ReadPipelineCacheFile(std::span{file}.first(index), device), std::runtime_error);
	}

	VkPhysicalDeviceProperties other = device;
	other.vendorID = 0x1002;
	CHECK_THROWS_AS((void)ReadPipelineCacheFile(file, other), std::runtime_error);
	CHECK(PipelineCacheFileName(other) != PipelineCacheFileName(device));
	other = device;
	++other.deviceID;
	CHECK_THROWS_AS((void)ReadPipelineCacheFile(file, other), std::runtime_error);
	CHECK(PipelineCacheFileName(other) != PipelineCacheFileName(device));

	// The same card with another driver, whose file is the same one.
	other = device;
	++other.pipelineCacheUUID[VK_UUID_SIZE - 1];
	CHECK_THROWS_AS((void)ReadPipelineCacheFile(file, other), std::runtime_error);
	CHECK(PipelineCacheFileName(other) == PipelineCacheFileName(device));
}


TEST_CASE("Pipeline cache: what one run makes the next has, and a damaged or unwritable file costs it")
{
	const TestDevice device;
	if (!device.context)
	{
		MESSAGE("no Vulkan device, not run: " << device.why);
		return;
	}
	const Lines lines{device};
	const std::filesystem::path directory = lines.Path("cache/deep");
	VkPhysicalDeviceProperties properties{};
	vkGetPhysicalDeviceProperties(device.context->GetPhysicalDevice(), &properties);
	const std::filesystem::path file = directory / PipelineCacheFileName(properties);
	const std::vector<std::byte> data = DriverData(properties);
	driverData = data;
	const Test::LogCapture said{"render", Core::Severity::Info};
	const auto run = [&](const std::filesystem::path &where)
	{
		PipelineCache cache{device.context, lines.files, {.settled = true, .directory = where}};
		CHECK(VkPipeline{cache.Get(lines.Key(BlendMode::Opaque))} != VK_NULL_HANDLE);
	};
	run(directory);
	CHECK(cacheMadeWith.empty());
	REQUIRE(std::filesystem::exists(file));
	const std::vector<std::byte> kept = Core::ReadFile(file);
	CHECK(kept == PipelineCacheFile(data));
	run(directory);
	CHECK(cacheMadeWith == data);
	CHECK(Count(said.Messages(), "is not used") == 0);

	std::vector<std::byte> damaged = kept;
	damaged.back() ^= std::byte{1};
	Core::WriteFileDurably(file, damaged);
	run(directory);
	CHECK(cacheMadeWith.empty());
	CHECK(Count(said.Messages(), "is not used, and is made anew: it is damaged") == 1);
	CHECK(Core::ReadFile(file) == kept);

	// Another driver's, in the same card's file.
	VkPhysicalDeviceProperties other = properties;
	++other.pipelineCacheUUID[0];
	Core::WriteFileDurably(file, PipelineCacheFile(DriverData(other)));
	run(directory);
	CHECK(cacheMadeWith.empty());
	CHECK(Count(said.Messages(), "it is another device's or driver's") == 1);
	CHECK(Core::ReadFile(file) == kept);

	// A file stands where its directory would be.
	Core::WriteFileDurably(lines.Path("file"), std::string_view{"in the way"});
	run(lines.Path("file") / "cache");
	CHECK(Count(said.Messages(), "are not kept for the next run") == 1);
	driverData.clear();
}


TEST_CASE("Pipeline cache: one asked for is made aside, taken between frames, and fails once")
{
	const TestDevice device;
	if (!device.context)
	{
		MESSAGE("no Vulkan device, not run: " << device.why);
		return;
	}
	const Lines lines{device};
	PipelineCache cache{device.context, lines.files, {.settled = false, .directory = {}}};
	PipelineRef pipeline;
	{
		const Hold hold;
		pipeline = cache.Ask(lines.Key(BlendMode::Opaque));
		cache.Take();
		CHECK_FALSE(pipeline.Made());
		CHECK(VkPipeline{pipeline} == VK_NULL_HANDLE);
	}
	REQUIRE(Within(
	    [&]
	    {
		    cache.Take();
		    return pipeline.Made();
	    }));
	CHECK(VkPipeline{pipeline} != VK_NULL_HANDLE);

	const Refuse refuse;
	const PipelineRef refused = cache.Ask(lines.Key(BlendMode::Alpha));
	cache.Wait();
	CHECK_THROWS_WITH_AS(
	    (void)refused.Made(), "failed to create the pipeline for program 'line'", std::runtime_error);
	CHECK(VkPipeline{refused} == VK_NULL_HANDLE);
	CHECK_THROWS_AS((void)cache.Get(lines.Key(BlendMode::Alpha)), std::runtime_error);
	(void)cache.Ask(lines.Key(BlendMode::Additive));
	CHECK_THROWS_AS(cache.Require(), std::runtime_error);
}


TEST_CASE("Pipeline cache: a reload waits for nothing, and replaces all of a program's or none")
{
	const TestDevice device;
	if (!device.context)
	{
		MESSAGE("no Vulkan device, not run: " << device.why);
		return;
	}
	const Lines lines{device};
	PipelineCache cache{device.context, lines.files, {.settled = false, .directory = {}}};
	const PipelineRef first = cache.Get(lines.Key(BlendMode::Opaque));
	const PipelineRef second = cache.Get(lines.Key(BlendMode::Alpha));
	const VkPipeline firstBefore = first;
	const VkPipeline secondBefore = second;
	const std::vector<std::string> line{"line"};
	{
		const Hold hold;
		lines.Rebuild();

		// The first look sees the change, the second that it has settled.
		CHECK(cache.ReloadChanged().empty());
		CHECK(cache.ReloadChanged().empty());
		REQUIRE(Within([] { return Hold::Waiting() > 0; }));
		REQUIRE(Hold::LetOne());
		cache.Take();
		CHECK(cache.ReloadChanged().empty());
		CHECK(VkPipeline{first} == firstBefore);
		CHECK(VkPipeline{second} == secondBefore);
	}
	REQUIRE(Within([&] { return cache.ReloadChanged() == line; }));
	CHECK(first.Made());
	CHECK(second.Made());
	CHECK(cache.ReloadChanged().empty());

	// One taken as the lights are seen to is still said.
	const VkPipeline firstReloaded = first;
	lines.Rebuild();
	CHECK(cache.ReloadChanged().empty());
	CHECK(cache.ReloadChanged().empty());
	REQUIRE(Within(
	    [&]
	    {
		    cache.FitLights(kFitsShapes);
		    return VkPipeline{first} != firstReloaded;
	    }));
	CHECK(cache.ReloadChanged() == line);

	// One that fails leaves both as they are.
	const VkPipeline firstAfter = first;
	const VkPipeline secondAfter = second;
	const Test::LogCapture warnings{"render", Core::Severity::Warning};
	{
		const Refuse refuse;
		lines.Rebuild();
		REQUIRE(Within(
		    [&]
		    {
			    CHECK(cache.ReloadChanged().empty());
			    return !warnings.Messages().empty();
		    }));
	}
	CHECK(warnings.Messages().size() == 1);
	CHECK(warnings.Contains("it keeps its pipelines"));
	CHECK(VkPipeline{first} == firstAfter);
	CHECK(VkPipeline{second} == secondAfter);
}


TEST_CASE(
    "Pipeline cache: what chooses is built held and as it was again, and one that does not is left")
{
	const TestDevice device;
	if (!device.context)
	{
		MESSAGE("no Vulkan device, not run: " << device.why);
		return;
	}
	Vfs::FileSystem files;
	files.AddMount({"assets", JETTISON_ENGINE_ASSET_DIR, false});
	const VkDevice handle = device.context->GetLogicalDevice();
	const VkPushConstantRange range{VK_SHADER_STAGE_COMPUTE_BIT, 0, 128};
	VkPipelineLayoutCreateInfo info{};
	info.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
	info.pushConstantRangeCount = 1;
	info.pPushConstantRanges = &range;
	VkPipelineLayout made = VK_NULL_HANDLE;
	REQUIRE(vkCreatePipelineLayout(handle, &info, nullptr, &made) == VK_SUCCESS);
	const Owned<VkPipelineLayout> layout{handle, made};
	PipelineCache cache{device.context, files, {.settled = false, .directory = {}}};
	CHECK(cache.HoldCulling(false));
	const PipelineRef chooses = cache.AskCompute("still_things", layout);
	REQUIRE(Within(
	    [&]
	    {
		    cache.Take();
		    return chooses.Made();
	    }));
	for (const bool held : {true, false})
	{
		CAPTURE(held);
		const VkPipeline before = chooses;
		const bool atOnce = cache.HoldCulling(held);
		CHECK((atOnce || VkPipeline{chooses} == before));
		REQUIRE(Within([&] { return cache.HoldCulling(held); }));
		CHECK(chooses.Made());
		CHECK(VkPipeline{chooses} != before);
	}
	CHECK(cache.ReloadChanged().empty());
}


TEST_CASE("Pipelines made off the frame: a draw waits for all of its own, in no pass and then in each")
{
	const Test::Scratch scratch{"pipelines-off-the-frame"};
	std::filesystem::create_directories(scratch.Path("base/materials"));

	// Not the default's variants, and both faces drawn, so the prepass has a pipeline of its own.
	const auto write = [&](const std::string &more)
	{
		std::ofstream{scratch.Path("base/materials/coat.material.yaml")}
		    << "version: 1\nprogram: mesh\nparameters:\n"
		       "  - {name: clearcoat, value: [1, 0.1, 0, 0]}\n"
		       "  - {name: doubleSided, value: [1, 0, 0, 0]}\n"
		    << more;
	};
	write({});
	Vfs::FileSystem files;
	files.AddMount({"assets", JETTISON_ENGINE_ASSET_DIR, false});
	files.AddMount({"base", scratch.Path("base"), false});
	Jobs::IoWorker worker;
	Jobs::WorkerPool workers{2};
	Resource::ResourceManager resources{
	    files, worker, {.hotReload = false, .pollInterval = {}, .settleLoads = true}};
	Scene::Scene scene{&resources};
	entt::registry &registry = scene.Registry();
	registry.storage<Scene::HiddenComponent>();
	RendererOptions options;
	options.windowWidth = 64;
	options.windowHeight = 64;
	options.paths.rayShadows = false;
	std::unique_ptr<IRenderer> pRenderer = OffscreenRenderer(files, resources, workers, options, false);
	if (!pRenderer)
		return;
	registry.emplace<Scene::CameraComponent>(
	    registry.create(), Scene::CameraComponent{.position = {0.0, 0.0, 6.0}});
	const entt::entity sun = registry.create();
	registry.emplace<Scene::SunComponent>(sun);
	registry.emplace<Scene::WorldTransformComponent>(sun);
	const entt::entity box = registry.create();
	auto &mesh = registry.emplace<Scene::MeshComponent>(box);
	mesh.shape = Scene::Shape::Box;
	mesh.material = "materials/coat.material.yaml";
	registry.emplace<Scene::WorldTransformComponent>(box);
	registry.emplace<Scene::OutlineComponent>(box);

	double seconds = 0.0;
	const auto frame = [&]
	{
		seconds += 1.0 / 60.0;
		resources.Update();
		pRenderer->BeginUi();
		pRenderer->EndUi();
		(void)pRenderer->Render(scene, {}, {}, {}, seconds);

		// In the view, or in no cascade and no outline either.
		const FrameStats &stats = pRenderer->GetFrameStats();
		const std::uint32_t casters =
		    std::accumulate(stats.shadowCasters.begin(), stats.shadowCasters.end(), 0u);
		CHECK((stats.meshes != 0) == (casters != 0));
		CHECK((stats.meshes != 0 || stats.outlines == 0));
		return stats.meshes != 0;
	};

	SUBCASE("made one by one")
	{
		const Hold hold;
		CHECK_FALSE(pRenderer->PrefetchScene(scene));
		for (int waited = 0; waited < 8; ++waited)
			CHECK_FALSE(frame());
		int made = 0;
		REQUIRE(Within(
		    [&]
		    {
			    const bool left = Hold::LetOne();
			    made += left ? 1 : 0;
			    return frame();
		    }));
		CHECK(made > 1);
		CHECK(Hold::Waiting() == 0);
		CHECK(pRenderer->PrefetchScene(scene));
	}
	SUBCASE("and none more for another view")
	{
		const auto asked = []
		{
			const std::scoped_lock lock{pipelineMutex};
			return askedPipelines;
		};
		REQUIRE(Within([&] { return frame() && !pRenderer->Streaming(); }));
		const int before = asked();
		const entt::entity second = registry.create();
		registry.emplace<Scene::CameraComponent>(
		    second, Scene::CameraComponent{.position = {0.0, 0.0, 6.0}, .active = false});
		registry.emplace<Scene::HalfCameraComponent>(second);
		CHECK(frame());
		REQUIRE(Within([&] { return frame() && !pRenderer->Streaming(); }));
		CHECK(pRenderer->GetFrameStats().otherViews == 1);
		CHECK(asked() == before);
	}
	SUBCASE("closed as they are made")
	{
		std::jthread later;
		{
			auto hold = std::make_unique<Hold>();
			REQUIRE(Within(
			    [&]
			    {
				    CHECK_FALSE(frame());
				    return Hold::Waiting() > 0;
			    }));
			CHECK(pRenderer->Streaming());
			later = std::jthread{[hold = std::move(hold)]() mutable
			                     {
				                     std::this_thread::sleep_for(std::chrono::milliseconds{100});
				                     hold.reset();
			                     }};
		}
		pRenderer.reset();
		const std::scoped_lock lock{pipelineMutex};
		CHECK_FALSE(layoutGoneMeanwhile);
	}
	SUBCASE("refused")
	{
		// Said once, and drawn with its model's own, as any material that cannot be is.
		const Test::LogCapture warnings{"render", Core::Severity::Warning};
		const Refuse refuse;
		REQUIRE(Within(frame));
		for (int drawn = 0; drawn < 8; ++drawn)
			CHECK(frame());
		CHECK(
		    Count(
		        warnings.Messages(),
		        "'materials/coat.material.yaml' cannot be drawn, and falls back") == 1);
	}
	SUBCASE("made again for a light with a shape, drawn as it was until they are")
	{
		REQUIRE(Within(
		    [&]
		    {
			    (void)frame();
			    return !pRenderer->Streaming();
		    }));
		const entt::entity lamp = registry.create();
		registry.emplace<Scene::LightComponent>(lamp).shape = Scene::LightShape::Tube;
		registry.emplace<Scene::WorldTransformComponent>(lamp);
		{
			const Hold hold;
			for (int drawn = 0; drawn < 8; ++drawn)
				CHECK(frame());
			CHECK(pRenderer->Streaming());
			REQUIRE(Within([] { return Hold::Waiting() > 0; }));
		}
		REQUIRE(Within(
		    [&]
		    {
			    CHECK(frame());
			    return !pRenderer->Streaming();
		    }));
	}
	SUBCASE("edited, drawn as it was until the new are made")
	{
		REQUIRE(Within(frame));
		{
			const Hold hold;
			write("  - {name: sheen, value: [1, 1, 1, 0.5]}\n");
			resources.CheckForChanges();
			for (int drawn = 0; drawn < 8; ++drawn)
				CHECK(frame());
			REQUIRE(Within([] { return Hold::Waiting() > 0; }));
		}
		for (int drawn = 0; drawn < 8; ++drawn)
			CHECK(frame());
	}
}
