#include "vulkan/ModelCache.h"

#include <doctest/doctest.h>

#include <dlfcn.h>

#include <array>
#include <atomic>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <span>
#include <string>
#include <vector>

#include <jettison/animation/RigLoader.h>
#include <jettison/jobs/IoWorker.h>
#include <jettison/resource/ResourceManager.h>
#include <jettison/scene/Components.h>
#include <jettison/vfs/FileSystem.h>

#include <jettison/core/File.h>
#include <jettison/test/Scratch.h>

#include "DeviceFixture.h"
#include "vulkan/MaterialCache.h"
#include "vulkan/PipelineCache.h"

namespace
{
// The command buffers begun, each a submission's: this binary's own vkBeginCommandBuffer stands in
// front of the loader's, which it finds by RTLD_NEXT, and counts them.
std::atomic<int> begun{0};
} // namespace


extern "C" VKAPI_ATTR VkResult VKAPI_CALL
vkBeginCommandBuffer(VkCommandBuffer commandBuffer, const VkCommandBufferBeginInfo *pBeginInfo)
{
	static const auto next =
	    reinterpret_cast<PFN_vkBeginCommandBuffer>(dlsym(RTLD_NEXT, "vkBeginCommandBuffer"));
	++begun;
	return next(commandBuffer, pBeginInfo);
}

using namespace Jettison;
using namespace Jettison::Render;

namespace
{
constexpr std::uint32_t kFramesInFlight = 2;

// The buffers a model makes with no meshlets: its vertices, its indices and its streams.
constexpr std::uint32_t kBuffersAModel = 3;

// The cooked models' pinned pages are one each, so a pool of as many slots as models fills.
constexpr std::uint32_t kPoolSlots = 3;

constexpr std::array<const char *, kPoolSlots> kModels{
    "models/asteroids/asteroid-small.glb", "models/asteroids/asteroid-chunk.glb",
    "models/asteroids/asteroid-shard.glb"};

// The model after them, which the pool has room for only once an idle one is evicted.
constexpr const char *kBeyondPool = "models/station/station-corridor.glb";

std::unique_ptr<Model> Triangle(const std::string &name)
{
	std::vector<Model::MeshLevel> levels(1);
	levels[0].vertices.resize(3);
	levels[0].vertices[1].pos = {1.0f, 0.0f, 0.0f};
	levels[0].vertices[2].pos = {0.0f, 1.0f, 0.0f};
	levels[0].texCoords.resize(3);
	levels[0].indices = {0, 1, 2};
	return Model::FromMeshes(std::move(levels), {1.0f, 1.0f, 1.0f}, name);
}
} // namespace


TEST_CASE("ModelCache: a set whose upload throws partway lets go of every buffer its models made")
{
	const TestDevice device;
	if (!device.context)
	{
		MESSAGE("no Vulkan device, not run: " << device.why);
		return;
	}
	Vfs::FileSystem files;
	Jobs::IoWorker worker;
	Resource::ResourceManager manager{files, worker, {.hotReload = false, .pollInterval = {}}};
	PipelineCache pipelines{device.context, files};
	MaterialCache materials{device.context, files, manager, pipelines, kFramesInFlight};
	ModelCache cache{device.context, files, manager, materials, kFramesInFlight};
	const std::uint32_t before = device.context->LiveAllocations();

	// The count follows the buffers: a set that uploads whole holds them all, which the test frees
	// as the cache would once it was retired.
	{
		ModelSet whole;
		whole.meshes.push_back(Triangle("first"));
		whole.meshes.push_back(Triangle("second"));
		cache.Upload(whole);
		device.context->Finish();
		CHECK(device.context->LiveAllocations() == before + (2 * kBuffersAModel));
		for (const std::unique_ptr<Model> &pModel : whole.meshes)
			ReleaseModel(*device.context, *pModel);
		CHECK(device.context->LiveAllocations() == before);
	}

	// A model with no vertices has no buffer the device can make, so it fails the upload after the two
	// before it have uploaded theirs, which nothing else is left to free.
	ModelSet broken;
	broken.meshes.push_back(Triangle("first"));
	broken.meshes.push_back(Triangle("second"));
	broken.meshes.push_back(std::make_unique<Model>());
	CHECK_THROWS(cache.Upload(broken));

	// Their copies may be ahead of the next frame, so they go once it is done.
	device.context->Finish();
	for (std::uint32_t frame = 1; frame <= kFramesInFlight + 1; ++frame)
		cache.BeginFrame(frame, frame % kFramesInFlight);
	CHECK(device.context->LiveAllocations() == before);
	for (const std::unique_ptr<Model> &pModel : broken.meshes)
		CHECK(pModel->m_vertexBuffer.handle == VK_NULL_HANDLE);
}


TEST_CASE("ModelCache: idle models stay loaded until a new model needs their slots")
{
	const TestDevice device;
	if (!device.context)
	{
		MESSAGE("no Vulkan device, not run: " << device.why);
		return;
	}
	Vfs::FileSystem files;
	files.AddMount({"base", std::filesystem::path{JETTISON_COOKED_CONTENT_DIR}, false});
	Jobs::IoWorker worker;
	Resource::ResourceManager manager{
	    files, worker, {.hotReload = false, .pollInterval = {}, .settleLoads = true}};
	Animation::RegisterRigLoader(manager);
	PipelineCache pipelines{device.context, files};
	MaterialCache materials{device.context, files, manager, pipelines, kFramesInFlight};
	materials.RegisterLoaders();
	ModelCache cache{device.context, files, manager, materials, kFramesInFlight};
	cache.Init(true, kPoolSlots);

	std::uint64_t frame = 0;
	const auto step = [&](std::span<const char *const> drawn)
	{
		++frame;
		device.context->Finish();
		cache.BeginFrame(frame, static_cast<std::uint32_t>(frame % kFramesInFlight));
		manager.Update();
		for (const char *path : drawn)
		{
			Scene::MeshComponent mesh;
			mesh.model = path;
			cache.Resolve(mesh);
		}
	};
	const auto usedSlots = [&]
	{
		FrameStats stats;
		cache.ReportShares(stats);
		return stats.poolUsedSlots;
	};
	const auto drawsByMeshlets = [&](const char *path)
	{
		Scene::MeshComponent mesh;
		mesh.model = path;
		const ModelSet *pSet = cache.Resolve(mesh);
		REQUIRE(pSet != nullptr);
		REQUIRE_FALSE(pSet->meshes.empty());
		return pSet->meshes.front()->m_meshletBuffer.handle != VK_NULL_HANDLE;
	};

	// Distinct models spawned one after another fill the pool, one page each.
	std::vector<const char *> drawn;
	for (const char *path : kModels)
	{
		drawn.push_back(path);
		step(drawn);
		step(drawn);
	}
	CHECK(usedSlots() == kPoolSlots);

	// All but the first removed, they stay loaded long past kModelIdleFrames, as nothing needs the
	// room.
	drawn.resize(1);
	for (std::uint64_t idle = 0; idle <= 2 * ModelCache::kModelIdleFrames; ++idle)
		step(drawn);
	CHECK(usedSlots() == kPoolSlots);

	// A model added after them takes an idle one's slot, and draws by meshlets; the one still drawn
	// keeps its own, loaded all along.
	// Loaded in two updates, it is not drawn till its library materials and their textures have
	// settled too, here failed, as the test builds no programs.
	drawn.push_back(kBeyondPool);
	step(drawn);
	step(drawn);
	Scene::MeshComponent beyond;
	beyond.model = kBeyondPool;
	CHECK(cache.Resolve(beyond) == nullptr);
	for (int update = 0; update < 100 && cache.Resolve(beyond) == nullptr; ++update)
		step(drawn);
	CHECK(drawsByMeshlets(kBeyondPool));
	CHECK(drawsByMeshlets(kModels.front()));
	CHECK(usedSlots() == kPoolSlots);
}


TEST_CASE("Model: the models' vertex, index and stream buffers are all uploaded in one submission")
{
	const TestDevice device;
	if (!device.context)
	{
		MESSAGE("no Vulkan device, not run: " << device.why);
		return;
	}
	const std::unique_ptr<Model> pModel = Triangle("one-submission");
	const std::unique_ptr<Model> pOther = Triangle("the-same-submission");
	const std::uint32_t before = device.context->LiveAllocations();
	const int submissions = begun;
	pModel->Upload(*device.context, "one-submission");
	pOther->Upload(*device.context, "the-same-submission");
	CHECK(begun - submissions == 1);
	device.context->Finish();
	CHECK(device.context->LiveAllocations() == before + (2 * kBuffersAModel));
	ReleaseModel(*device.context, *pModel);
	ReleaseModel(*device.context, *pOther);
	CHECK(device.context->LiveAllocations() == before);
}


TEST_CASE(
    "ModelCache: a reload into a pool with room for one revision draws by meshlets once the old goes")
{
	const TestDevice device;
	if (!device.context)
	{
		MESSAGE("no Vulkan device, not run: " << device.why);
		return;
	}
	Vfs::FileSystem files;
	files.AddMount({"base", std::filesystem::path{JETTISON_COOKED_CONTENT_DIR}, false});
	Jobs::IoWorker worker;
	Resource::ResourceManager manager{
	    files, worker, {.hotReload = false, .pollInterval = {}, .settleLoads = true}};
	Animation::RegisterRigLoader(manager);
	PipelineCache pipelines{device.context, files};
	MaterialCache materials{device.context, files, manager, pipelines, kFramesInFlight};
	materials.RegisterLoaders();
	ModelCache cache{device.context, files, manager, materials, kFramesInFlight};
	cache.Init(true, 1);

	Scene::MeshComponent mesh;
	mesh.model = kModels.front();
	std::uint64_t frame = 0;
	const auto step = [&]
	{
		++frame;
		device.context->Finish();
		cache.BeginFrame(frame, static_cast<std::uint32_t>(frame % kFramesInFlight));
		manager.Update();
		return cache.Resolve(mesh);
	};
	const ModelSet *pFirst = nullptr;
	for (int update = 0; update < 100 && pFirst == nullptr; ++update)
		pFirst = step();
	REQUIRE(pFirst != nullptr);
	CHECK(pFirst->meshes.front()->HasMeshlets());

	// The new revision is uploaded while the old one holds the slot: it draws indexed until the old
	// one is retired and its slot freed, frames in flight later, and then by meshlets.
	manager.ReloadAll();
	const ModelSet *pSecond = pFirst;
	for (int update = 0; update < 100 && pSecond == pFirst; ++update)
		pSecond = step();
	REQUIRE(pSecond != pFirst);
	for (std::uint32_t wait = 0; wait <= kFramesInFlight; ++wait)
		pSecond = step();
	REQUIRE(pSecond != nullptr);
	CHECK(pSecond->meshes.front()->HasMeshlets());
	CHECK(pSecond->meshes.front()->m_meshletBuffer.handle != VK_NULL_HANDLE);
}


TEST_CASE("ModelCache: a reload that fails keeps the model it would have replaced drawing by meshlets")
{
	const TestDevice device;
	if (!device.context)
	{
		MESSAGE("no Vulkan device, not run: " << device.why);
		return;
	}

	// The model and its page file in a mount of the test's own, over the cooked content.
	const Test::Scratch scratch{"failed-model-reload"};
	const std::filesystem::path cooked{JETTISON_COOKED_CONTENT_DIR};
	const std::filesystem::path model{kModels.front()};
	std::filesystem::path pages = model;
	pages.replace_extension(".meshlets");
	scratch.Put(model, Core::ReadFile(cooked / model));
	scratch.Put(pages, Core::ReadFile(cooked / pages));
	Vfs::FileSystem files;
	files.AddMount({"base", cooked, false});
	files.AddMount({"probe", scratch.Directory(), false});
	Jobs::IoWorker worker;
	Resource::ResourceManager manager{
	    files, worker, {.hotReload = false, .pollInterval = {}, .settleLoads = true}};
	Animation::RegisterRigLoader(manager);
	PipelineCache pipelines{device.context, files};
	MaterialCache materials{device.context, files, manager, pipelines, kFramesInFlight};
	materials.RegisterLoaders();
	ModelCache cache{device.context, files, manager, materials, kFramesInFlight};
	cache.Init(true, 1);

	Scene::MeshComponent mesh;
	mesh.model = kModels.front();
	std::uint64_t frame = 0;
	const auto step = [&]
	{
		++frame;
		device.context->Finish();
		cache.BeginFrame(frame, static_cast<std::uint32_t>(frame % kFramesInFlight));
		manager.Update();
		return cache.Resolve(mesh);
	};
	const ModelSet *pFirst = nullptr;
	for (int update = 0; update < 100 && pFirst == nullptr; ++update)
		pFirst = step();
	REQUIRE(pFirst != nullptr);

	scratch.Put(model, "not a model");
	manager.ReloadAll();
	for (int update = 0; update < 100 && manager.Loading() != 0; ++update)
		step();
	for (std::uint32_t wait = 0; wait <= kFramesInFlight; ++wait)
		CHECK(step() == pFirst);
	CHECK(pFirst->meshes.front()->HasMeshlets());
	CHECK(pFirst->meshes.front()->m_meshletBuffer.handle != VK_NULL_HANDLE);
}


TEST_CASE("ModelCache: a model drawn in a pool another fills draws by meshlets once that one is idle")
{
	const TestDevice device;
	if (!device.context)
	{
		MESSAGE("no Vulkan device, not run: " << device.why);
		return;
	}
	Vfs::FileSystem files;
	files.AddMount({"base", std::filesystem::path{JETTISON_COOKED_CONTENT_DIR}, false});
	Jobs::IoWorker worker;
	Resource::ResourceManager manager{
	    files, worker, {.hotReload = false, .pollInterval = {}, .settleLoads = true}};
	Animation::RegisterRigLoader(manager);
	PipelineCache pipelines{device.context, files};
	MaterialCache materials{device.context, files, manager, pipelines, kFramesInFlight};
	materials.RegisterLoaders();
	ModelCache cache{device.context, files, manager, materials, kFramesInFlight};
	cache.Init(true, 1);
	std::uint64_t frame = 0;
	const auto step = [&](const char *path)
	{
		++frame;
		device.context->Finish();
		cache.BeginFrame(frame, static_cast<std::uint32_t>(frame % kFramesInFlight));
		manager.Update();
		Scene::MeshComponent mesh;
		mesh.model = path;
		const ModelSet *pSet = cache.Resolve(mesh);
		cache.Stream(0.0, 0.0f);
		return pSet;
	};
	const ModelSet *pFirst = nullptr;
	for (int update = 0; update < 100 && pFirst == nullptr; ++update)
		pFirst = step(kModels[0]);
	REQUIRE(pFirst != nullptr);
	REQUIRE(pFirst->meshes.front()->HasMeshlets());

	// The view changes to the next at once, while the first was drawn a moment ago.
	const ModelSet *pNext = nullptr;
	for (int update = 0; update < 100 && pNext == nullptr; ++update)
		pNext = step(kModels[1]);
	REQUIRE(pNext != nullptr);
	CHECK(pNext->meshes.front()->MeshletsWaiting());
	for (std::uint64_t idle = 0; idle <= ModelCache::kModelIdleFrames + kFramesInFlight + 1; ++idle)
		pNext = step(kModels[1]);
	CHECK_FALSE(pNext->meshes.front()->MeshletsWaiting());
	CHECK(pNext->meshes.front()->HasMeshlets());
}
