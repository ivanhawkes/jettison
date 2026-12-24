#include "vulkan/AccelerationStructures.h"

#include <doctest/doctest.h>
#include <glm/gtc/matrix_transform.hpp>

#include <array>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <memory>
#include <span>
#include <utility>
#include <vector>

#include <jettison/core/File.h>
#include <jettison/jobs/WorkerPool.h>
#include <jettison/render/FrameData.h>

#include "DeviceFixture.h"
#include "vulkan/Model.h"
#include "vulkan/RayScene.h"
#include "vulkan/SceneDraws.h"

using namespace Jettison;
using namespace Jettison::Render;

namespace
{
constexpr std::uint32_t kFramesInFlight = 2;
constexpr std::uint64_t kPlenty = std::uint64_t{1} << 30;

// ray_probe.comp's.
struct Ray
{
	glm::vec4 origin{0.0f};
	glm::vec4 direction{0.0f};
};
struct Found
{
	glm::uvec4 hit{0};
	glm::vec4 distance{0.0f};
};

// A square two metres a side whose front is seen from -z, and a coarser level of it: the half of it
// below the line from its lower right to its upper left, as seen from there with y up.
constexpr std::array<glm::vec3, 4> kSquare{
    {{1.0f, -1.0f, 0.0f}, {-1.0f, -1.0f, 0.0f}, {-1.0f, 1.0f, 0.0f}, {1.0f, 1.0f, 0.0f}}};


std::unique_ptr<Model> Square(DeviceContext &context, bool half)
{
	std::vector<Model::MeshLevel> levels(1);
	for (const glm::vec3 &position : kSquare)
	{
		Vertex vertex;
		vertex.pos = position;
		vertex.normal = {0.0f, 0.0f, -1.0f};
		levels[0].vertices.push_back(vertex);
	}
	levels[0].texCoords.resize(kSquare.size());
	levels[0].indices = {0, 1, 2};
	if (!half)
		levels[0].indices.insert(levels[0].indices.end(), {0, 2, 3});
	std::unique_ptr<Model> model = Model::FromMeshes(std::move(levels), glm::vec3{1.0f}, "square");
	model->Upload(context, half ? "ray-test-half" : "ray-test-square");
	return model;
}


// The square's vertices as the deform pass would leave them, moved along z.
Buffer Deformed(DeviceContext &context, float z)
{
	std::vector<GpuDeformedVertex> vertices;
	for (const glm::vec3 &position : kSquare)
		vertices.push_back({position + glm::vec3{0.0f, 0.0f, z}, {0.0f, 0.0f, -1.0f}, {}});
	return context.CreateDeviceBuffer(
	    vertices.data(), vertices.size() * sizeof(GpuDeformedVertex),
	    VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | context.StructureInputUsage(), "ray-test-deformed");
}


VkDescriptorSetLayout MakeSetLayout(VkDevice device, std::span<const VkDescriptorType> types)
{
	std::vector<VkDescriptorSetLayoutBinding> bindings;
	for (const VkDescriptorType type : types)
		bindings.push_back(
		    {static_cast<std::uint32_t>(bindings.size()), type, 1, VK_SHADER_STAGE_COMPUTE_BIT,
		     nullptr});
	VkDescriptorSetLayoutCreateInfo info{};
	info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
	info.bindingCount = static_cast<std::uint32_t>(bindings.size());
	info.pBindings = bindings.data();
	VkDescriptorSetLayout layout = VK_NULL_HANDLE;
	REQUIRE(vkCreateDescriptorSetLayout(device, &info, nullptr, &layout) == VK_SUCCESS);
	return layout;
}


// Records the frame's builds and traces the rays against what they made.
std::vector<Found> Trace(
    const TestDevice &device, const AccelerationStructures &structures, const std::vector<Ray> &rays)
{
	DeviceContext &context = *device.context;
	const VkDevice vkDevice = context.GetLogicalDevice();
	constexpr std::array kSceneTypes{VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR};
	constexpr std::array kRayTypes{
	    VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER};

	// The program's sets: the frame's, which it reads nothing of, the rays and the scene.
	const Owned<VkDescriptorSetLayout> emptyLayout{vkDevice, MakeSetLayout(vkDevice, {})};
	const Owned<VkDescriptorSetLayout> rayLayout{vkDevice, MakeSetLayout(vkDevice, kRayTypes)};
	const Owned<VkDescriptorSetLayout> sceneLayout{vkDevice, MakeSetLayout(vkDevice, kSceneTypes)};
	const std::array<VkDescriptorSetLayout, 3> layouts{emptyLayout, rayLayout, sceneLayout};
	VkPipelineLayoutCreateInfo layoutInfo{};
	layoutInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
	layoutInfo.setLayoutCount = static_cast<std::uint32_t>(layouts.size());
	layoutInfo.pSetLayouts = layouts.data();
	VkPipelineLayout madeLayout = VK_NULL_HANDLE;
	REQUIRE(vkCreatePipelineLayout(vkDevice, &layoutInfo, nullptr, &madeLayout) == VK_SUCCESS);
	const Owned<VkPipelineLayout> layout{vkDevice, madeLayout};
	const Owned<VkShaderModule> module = context.CreateShaderModule(
	    Core::ReadFile(std::filesystem::path{JETTISON_RENDER_TEST_SHADER_DIR} / "ray_probe.comp.spv"),
	    "ray_probe.comp");
	VkComputePipelineCreateInfo pipelineInfo{};
	pipelineInfo.sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO;
	pipelineInfo.stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
	pipelineInfo.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
	pipelineInfo.stage.module = module;
	pipelineInfo.stage.pName = "main";
	pipelineInfo.layout = layout;
	VkPipeline madePipeline = VK_NULL_HANDLE;
	REQUIRE(
	    vkCreateComputePipelines(vkDevice, VK_NULL_HANDLE, 1, &pipelineInfo, nullptr, &madePipeline) ==
	    VK_SUCCESS);
	const Owned<VkPipeline> pipeline{vkDevice, madePipeline};

	constexpr std::array<VkDescriptorPoolSize, 2> kSizes{
	    {{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 2}, {VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR, 1}}};
	VkDescriptorPoolCreateInfo poolInfo{};
	poolInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
	poolInfo.maxSets = static_cast<std::uint32_t>(layouts.size());
	poolInfo.poolSizeCount = static_cast<std::uint32_t>(kSizes.size());
	poolInfo.pPoolSizes = kSizes.data();
	VkDescriptorPool madePool = VK_NULL_HANDLE;
	REQUIRE(vkCreateDescriptorPool(vkDevice, &poolInfo, nullptr, &madePool) == VK_SUCCESS);
	const Owned<VkDescriptorPool> pool{vkDevice, madePool};
	VkDescriptorSetAllocateInfo setInfo{};
	setInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
	setInfo.descriptorPool = pool;
	setInfo.descriptorSetCount = static_cast<std::uint32_t>(layouts.size());
	setInfo.pSetLayouts = layouts.data();
	std::array<VkDescriptorSet, 3> sets{};
	REQUIRE(vkAllocateDescriptorSets(vkDevice, &setInfo, sets.data()) == VK_SUCCESS);

	const Buffer asked = context.CreateDeviceBuffer(
	    rays.data(), rays.size() * sizeof(Ray), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, "ray-test-rays");
	std::vector<Found> finds(rays.size());
	const VkDeviceSize findBytes = finds.size() * sizeof(Found);
	const Buffer found = context.CreateBuffer(
	    findBytes, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, MemoryUse::Readback, "ray-test-finds");
	const VkAccelerationStructureKHR top = structures.Top();
	VkWriteDescriptorSetAccelerationStructureKHR structure{};
	structure.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET_ACCELERATION_STRUCTURE_KHR;
	structure.accelerationStructureCount = 1;
	structure.pAccelerationStructures = &top;
	const VkDescriptorBufferInfo askedInfo{asked.handle, 0, asked.size};
	const VkDescriptorBufferInfo foundInfo{found.handle, 0, found.size};
	std::array<VkWriteDescriptorSet, 3> writes{};
	for (VkWriteDescriptorSet &write : writes)
	{
		write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
		write.dstSet = sets[1];
		write.descriptorCount = 1;
		write.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
	}
	writes[0].pBufferInfo = &askedInfo;
	writes[1].dstBinding = 1;
	writes[1].pBufferInfo = &foundInfo;
	writes[2].dstSet = sets[2];
	writes[2].descriptorType = VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR;
	writes[2].pNext = &structure;
	vkUpdateDescriptorSets(
	    vkDevice, static_cast<std::uint32_t>(writes.size()), writes.data(), 0, nullptr);

	const auto barrier = [](VkCommandBuffer commandBuffer, VkPipelineStageFlags2 fromStage,
	                        VkAccessFlags2 from, VkPipelineStageFlags2 toStage, VkAccessFlags2 to)
	{
		VkMemoryBarrier2 memory{};
		memory.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER_2;
		memory.srcStageMask = fromStage;
		memory.srcAccessMask = from;
		memory.dstStageMask = toStage;
		memory.dstAccessMask = to;
		VkDependencyInfo dependency{};
		dependency.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO;
		dependency.memoryBarrierCount = 1;
		dependency.pMemoryBarriers = &memory;
		vkCmdPipelineBarrier2(commandBuffer, &dependency);
	};
	Owned<VkCommandBuffer> commands = context.BeginSingleTimeCommands();
	structures.Record(commands);
	barrier(
	    commands, VK_PIPELINE_STAGE_2_ACCELERATION_STRUCTURE_BUILD_BIT_KHR,
	    VK_ACCESS_2_ACCELERATION_STRUCTURE_WRITE_BIT_KHR, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
	    VK_ACCESS_2_ACCELERATION_STRUCTURE_READ_BIT_KHR);
	vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_COMPUTE, pipeline);
	vkCmdBindDescriptorSets(
	    commands, VK_PIPELINE_BIND_POINT_COMPUTE, layout, 0, static_cast<std::uint32_t>(sets.size()),
	    sets.data(), 0, nullptr);
	vkCmdDispatch(commands, static_cast<std::uint32_t>(rays.size()), 1, 1);
	barrier(
	    commands, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT,
	    VK_PIPELINE_STAGE_2_HOST_BIT, VK_ACCESS_2_HOST_READ_BIT);
	context.EndSingleTimeCommands(std::move(commands));
	context.ReadBuffer(found, finds.data(), findBytes);
	return finds;
}


// A ray along z from z's side of the plane z = 0, through a place in a square standing at x.
Ray Along(float x, glm::vec2 place, float z)
{
	return {{x + place.x, place.y, z, 0.0f}, {0.0f, 0.0f, z < 0.0f ? 1.0f : -1.0f, 0.0f}};
}


TracedInstance At(std::uint32_t source, std::uint32_t draw, float x)
{
	TracedInstance instance;
	instance.source = source;
	instance.draw = draw;
	instance.transform = glm::translate(glm::mat4{1.0f}, {x, 0.0f, 0.0f});
	return instance;
}


bool Hits(const Found &found, std::uint32_t draw, float distance)
{
	return found.hit.w == 1 && found.hit.x == draw && found.distance.x == doctest::Approx(distance);
}


bool Misses(const Found &found)
{
	return found.hit.w == 0;
}

// Places in the square: in the half that both levels have, and in the other.
constexpr glm::vec2 kBoth{-0.5f, -0.25f};
constexpr glm::vec2 kWhole{0.5f, 0.25f};
constexpr float kBack = 4.0f;
} // namespace


TEST_CASE("Ray query: a ray hits the instance it should, from its front, mirrored or double-sided")
{
	const TestDevice device;
	if (!device.context || !device.context->Paths().rayTracing.enabled)
	{
		MESSAGE("no Vulkan device that traces rays, not run: " << device.why);
		return;
	}
	const std::unique_ptr<Model> square = Square(*device.context, false);
	Jobs::WorkerPool workers{2};
	AccelerationStructures structures{device.context, kFramesInFlight};
	const std::array<StructureSource, 1> sources{{{square.get(), 0, {0}}}};
	constexpr std::uint32_t kFirst = 5;
	constexpr std::uint32_t kMirrored = 1'000;
	constexpr std::uint32_t kBothFaces = kMaxTracedDraws - 1;
	std::array<TracedInstance, 3> instances{
	    At(0, kFirst, 0.0f), At(0, kMirrored, 10.0f), At(0, kBothFaces, 20.0f)};
	instances[1].transform = glm::scale(instances[1].transform, {-1.0f, 1.0f, 1.0f});
	instances[2].bothFaces = true;
	structures.BeginFrame(0);
	structures.Plan(0, sources, instances, kPlenty, workers);
	CHECK(structures.Stats().instances == 3);
	CHECK(structures.Stats().modelBytes > 0);
	CHECK(structures.Stats().modelBytes <= structures.Measure(sources[0], false).structure);
	CHECK(structures.Stats().builds == 0);
	const std::vector<Found> found = Trace(
	    device, structures,
	    {Along(0.0f, kBoth, -kBack), Along(0.0f, kBoth, kBack), Along(10.0f, kWhole, -kBack),
	     Along(10.0f, kWhole, kBack), Along(20.0f, kBoth, -kBack), Along(20.0f, kBoth, kBack),
	     Along(5.0f, kBoth, -kBack)});
	CHECK(Hits(found[0], kFirst, kBack));
	CHECK(Misses(found[1]));
	CHECK(Hits(found[2], kMirrored, kBack));
	CHECK(Misses(found[3]));
	CHECK(Hits(found[4], kBothFaces, kBack));
	CHECK(Hits(found[5], kBothFaces, kBack));
	CHECK(Misses(found[6]));

	// Nothing to trace is a structure still, which every ray misses.
	structures.BeginFrame(1);
	structures.Plan(1, {}, {}, kPlenty, workers);
	CHECK(Misses(Trace(device, structures, {Along(0.0f, kBoth, -kBack)})[0]));

	structures.Release();
	CHECK(structures.Stats().Bytes() == 0);
	ReleaseModel(*square);
}


TEST_CASE(
    "Ray query: a deformed draw is refitted to its vertices, and built again as its level changes")
{
	const TestDevice device;
	if (!device.context || !device.context->Paths().rayTracing.enabled)
	{
		MESSAGE("no Vulkan device that traces rays, not run: " << device.why);
		return;
	}
	DeviceContext &context = *device.context;
	const std::unique_ptr<Model> whole = Square(context, false);
	const std::unique_ptr<Model> half = Square(context, true);
	Jobs::WorkerPool workers{2};
	AccelerationStructures structures{device.context, kFramesInFlight};
	const std::array<StructureSource, 2> sources{{{whole.get(), 0, {0}}, {half.get(), 0, {0}}}};
	constexpr std::uint32_t kDraw = 3;
	std::uint64_t frame = 0;
	std::vector<Buffer> kept;
	const auto draw = [&](std::uint32_t source, float z)
	{
		kept.push_back(Deformed(context, z));
		TracedInstance instance = At(source, kDraw, 0.0f);
		instance.key = 1;
		instance.vertices = context.GetBufferAddress(kept.back());
		instance.vertexCount = static_cast<std::uint32_t>(kSquare.size());
		structures.BeginFrame(frame);
		structures.Plan(
		    static_cast<std::uint32_t>(frame % kFramesInFlight), sources, {&instance, 1}, kPlenty,
		    workers);
		++frame;
		return Trace(device, structures, {Along(0.0f, kBoth, -kBack), Along(0.0f, kWhole, -kBack)});
	};
	std::vector<Found> found = draw(0, 1.0f);
	CHECK(structures.Stats().builds == 1);
	CHECK(structures.Stats().refits == 0);
	CHECK(Hits(found[0], kDraw, kBack + 1.0f));
	CHECK(Hits(found[1], kDraw, kBack + 1.0f));

	found = draw(0, 3.0f);
	CHECK(structures.Stats().builds == 0);
	CHECK(structures.Stats().refits == 1);
	CHECK(Hits(found[0], kDraw, kBack + 3.0f));
	CHECK(Hits(found[1], kDraw, kBack + 3.0f));

	found = draw(1, 2.0f);
	CHECK(structures.Stats().builds == 1);
	CHECK(structures.Stats().refits == 0);
	CHECK(Hits(found[0], kDraw, kBack + 2.0f));
	CHECK(Misses(found[1]));

	found = draw(1, -1.0f);
	CHECK(structures.Stats().refits == 1);
	CHECK(Hits(found[0], kDraw, kBack - 1.0f));
	ReleaseModel(*whole);
	ReleaseModel(*half);
}


TEST_CASE("Ray instances: written the same to the byte by one thread and by several")
{
	// Several chunks of draws, every third left out, the sources by turns, every fifth deformed.
	constexpr std::uint32_t kDraws = 3'000;
	constexpr VkDeviceAddress kDeformed = 0x9000;
	const std::array<RaySource, 2> sources{
	    {{{.vertices = 1, .indices = 2, .streams = 3, .firstGeometry = 4, .flags = kRayTraced},
	      0,
	      true,
	      false},
	     {{.vertices = 5, .indices = 6, .streams = 7, .firstGeometry = 8, .flags = kRayTraced},
	      1,
	      false,
	      true}}};
	const std::array<VkDeviceAddress, 2> structures{0x100, 0x200};
	std::vector<SceneDrawCommand> draws(kDraws);
	std::vector<std::uint32_t> drawnWhole(kDraws);
	std::vector<glm::vec2> lifts(kDraws);
	std::vector<DeformRange> ranges(kDraws);
	std::vector<PlannedInstance> planned(kDraws);
	std::uint32_t traced = 0;
	for (std::uint32_t draw = 0; draw < kDraws; ++draw)
	{
		const auto place = static_cast<float>(draw);
		draws[draw].entity = entt::entity{draw};
		draws[draw].renderTransform = glm::translate(glm::mat4{2.0f}, {place, -place, 0.5f});
		drawnWhole[draw] = draw % 4;
		lifts[draw] = {place, 1.0f / (place + 1.0f)};
		if (draw % 5 == 0)
			ranges[draw] = {.firstVertex = draw, .vertices = 3};
		if (draw % 3 != 0)
			planned[draw] = {traced++, draw % 2};
	}
	struct Written
	{
		std::vector<TracedInstance> instances;
		std::vector<GpuRayInstance> records;
		std::vector<VkAccelerationStructureInstanceKHR> structures;
	};
	GpuRayInstance untraced;
	untraced.lift = {1.0f, 2.0f};
	const RayInstancePlan plan{draws, planned, sources, drawnWhole, lifts, ranges, kDeformed, untraced};
	const auto write = [&](std::size_t threads)
	{
		Jobs::WorkerPool workers{threads};
		Written written{
		    std::vector<TracedInstance>(traced), std::vector<GpuRayInstance>(kDraws),
		    std::vector<VkAccelerationStructureInstanceKHR>(traced)};
		workers.ParallelFor(
		    kDraws, kDrawsAChunk, [&](std::size_t begin, std::size_t end)
		    { WriteRayInstances(plan, begin, end, written.instances, written.records); });
		workers.ParallelFor(
		    traced, kDrawsAChunk,
		    [&](std::size_t begin, std::size_t end)
		    {
			    WriteStructureInstances(
			        std::span{written.instances}.subspan(begin, end - begin), structures,
			        std::span{written.structures}.subspan(begin, end - begin));
		    });
		return written;
	};
	const Written serial = write(0);
	const Written parallel = write(3);
	CHECK(
	    std::memcmp(serial.records.data(), parallel.records.data(), kDraws * sizeof(GpuRayInstance)) ==
	    0);
	CHECK(
	    std::memcmp(
	        serial.structures.data(), parallel.structures.data(),
	        traced * sizeof(VkAccelerationStructureInstanceKHR)) == 0);
	for (std::uint32_t index = 0; index < traced; ++index)
	{
		CHECK(serial.instances[index].key == parallel.instances[index].key);
		CHECK(serial.instances[index].vertices == parallel.instances[index].vertices);
		CHECK(serial.instances[index].vertexCount == parallel.instances[index].vertexCount);
	}

	// Draw 0 is not traced; 1 is of the second source; 2 of the first, drawn at another level than
	// it is traced at; 4 at the same; 10 is deformed.
	CHECK(serial.records[0].flags == 0);
	CHECK(serial.records[0].lift == untraced.lift);
	CHECK(serial.records[1].indices == 6);
	CHECK(serial.records[1].flags == kRayTraced);
	CHECK(serial.records[1].deformed == 0);
	CHECK(serial.records[2].flags == kRayTraced);
	CHECK(serial.records[4].flags == (kRayTraced | kRayExact));
	CHECK(serial.records[10].deformed == kDeformed + (10 * sizeof(GpuDeformedVertex)));
	CHECK(serial.records[10].lift == lifts[10]);
	CHECK(serial.structures[0].instanceCustomIndex == 1);
	CHECK(serial.structures[0].accelerationStructureReference == structures[1]);
	CHECK(serial.structures[0].flags == VK_GEOMETRY_INSTANCE_TRIANGLE_FACING_CULL_DISABLE_BIT_KHR);
	CHECK(serial.structures[0].transform.matrix[0][3] == draws[1].renderTransform[3][0]);
}
