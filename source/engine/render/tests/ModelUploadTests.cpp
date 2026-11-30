#include "vulkan/ModelCache.h"

#include <doctest/doctest.h>

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include <jettison/jobs/IoWorker.h>
#include <jettison/resource/ResourceManager.h>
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
