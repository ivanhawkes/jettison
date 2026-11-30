#include "vulkan/ModelCache.h"

#include <doctest/doctest.h>

#include <array>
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

#include "DeviceFixture.h"
#include "vulkan/MaterialCache.h"
#include "vulkan/PipelineCache.h"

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

// The model after them, which the pool has no room for until they are released.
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


TEST_CASE("ModelCache: a set whose upload throws partway frees every buffer its models made")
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
	CHECK(device.context->LiveAllocations() == before);
	for (const std::unique_ptr<Model> &pModel : broken.meshes)
		CHECK(pModel->m_vertexBuffer.handle == VK_NULL_HANDLE);

	cache.Destroy();
	CHECK(device.context->LiveAllocations() == before);
}


TEST_CASE(
    "ModelCache: models nothing asks for are released while the scene runs, freeing the page pool")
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
	ModelCache cache{device.context, files, manager, materials, kFramesInFlight};
	cache.Init(true, kPoolSlots);

	std::uint64_t frame = 0;
	const auto step = [&](std::span<const char *const> drawn)
	{
		++frame;
		cache.BeginFrame(frame, static_cast<std::uint32_t>(frame % kFramesInFlight));
		manager.Update();
		for (const char *path : drawn)
		{
			Scene::MeshComponent mesh;
			mesh.model = path;
			cache.Resolve(mesh);
		}
		cache.ReleaseUnresolved(ModelCache::kModelIdleFrames);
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

	// Distinct models spawned one after another fill the pool, one page each, and the one past it
	// draws indexed.
	std::vector<const char *> drawn;
	for (const char *path : kModels)
	{
		drawn.push_back(path);
		step(drawn);
		step(drawn);
	}
	CHECK(usedSlots() == kPoolSlots);
	for (const char *path : kModels)
		CHECK(drawsByMeshlets(path));
	drawn.push_back(kBeyondPool);
	step(drawn);
	step(drawn);
	CHECK_FALSE(drawsByMeshlets(kBeyondPool));

	// Removed, they stay while a layer hidden for a moment would come back, and go once none has been
	// asked for in kModelIdleFrames.
	drawn.clear();
	for (std::uint64_t idle = 0; idle < ModelCache::kModelIdleFrames; ++idle)
		step(drawn);
	CHECK(usedSlots() == kPoolSlots);
	step(drawn);
	for (std::uint32_t wait = 0; wait < kFramesInFlight; ++wait)
		step(drawn);
	CHECK(usedSlots() == 0);

	// A model added after them has the pool, and draws by meshlets.
	drawn.push_back(kBeyondPool);
	step(drawn);
	step(drawn);
	CHECK(drawsByMeshlets(kBeyondPool));
	CHECK(usedSlots() == 1);

	cache.Destroy();
}
