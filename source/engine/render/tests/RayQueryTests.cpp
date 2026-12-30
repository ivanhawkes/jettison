#include "vulkan/AccelerationStructures.h"

#include <doctest/doctest.h>
#include <glm/gtc/matrix_transform.hpp>

#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <initializer_list>
#include <memory>
#include <optional>
#include <span>
#include <utility>
#include <vector>

#include <jettison/core/File.h>
#include <jettison/jobs/WorkerPool.h>
#include <jettison/render/FrameData.h>
#include <jettison/render/Texture.h>

#include "DeviceFixture.h"
#include "Stage.h"
#include "vulkan/Model.h"
#include "vulkan/RayScene.h"
#include "vulkan/SceneDraws.h"
#include "vulkan/TextureUpload.h"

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
	glm::vec4 tint{0.0f};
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
	for (const glm::vec3 &position : kSquare)
		levels[0].texCoords.push_back((glm::vec2{position} + 1.0f) / 2.0f);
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


// The draws that have a record, each the same.
constexpr std::size_t kRecords = 128;

// A material's block (material_block.glsl): its slots' textures all the table's first, each read by the
// first set, and then its parameters, the base colour's first and alphaTest's nineteenth.
constexpr std::size_t kParameters = 15;
constexpr std::size_t kCutoff = kParameters + 18;

// A vector of the block, by its place there, that a test has otherwise.
using MaterialWord = std::pair<std::size_t, glm::vec4>;


std::vector<glm::vec4> Block(std::initializer_list<MaterialWord> words)
{
	std::vector<glm::vec4> block(kCutoff + 2, glm::vec4{0.0f});
	block[kParameters] = glm::vec4{1.0f};
	for (const auto &[place, word] : words)
		block[place] = word;
	return block;
}


// An alpha of one over the half of the image x is least in, and none over the rest.
TextureData HalfCutOut()
{
	constexpr std::uint32_t kSize = 16;
	TextureData data;
	data.format = TextureFormat::Rgba8Unorm;
	data.width = kSize;
	data.height = kSize;
	for (std::uint32_t texel = 0; texel < kSize * kSize; ++texel)
		for (const int channel : {255, 255, 255, texel % kSize < kSize / 2 ? 255 : 0})
			data.bytes.push_back(static_cast<std::byte>(channel));
	data.levels.push_back({kSize, kSize, 0, data.bytes.size()});
	return data;
}


// Records the frame's builds and traces the rays against what they made; what is cut out by the half of
// its texture, at the cutoff and gain given, its draws' record this one; and the one material with
// these of its words, at a place, or a pane's tint for it.
std::vector<Found> Trace(
    const TestDevice &device, const AccelerationStructures &structures, const std::vector<Ray> &rays,
    const GpuRayInstance &record = {}, glm::vec2 alphaTest = {0.5f, 0.0f},
    std::initializer_list<MaterialWord> words = {}, std::uint32_t materialOffset = 0)
{
	DeviceContext &context = *device.context;
	const VkDevice vkDevice = context.GetLogicalDevice();
	constexpr std::array kFrameTypes{
	    VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
	    VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER};
	constexpr std::array kSceneTypes{
	    VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
	    VK_DESCRIPTOR_TYPE_STORAGE_BUFFER};
	constexpr std::array kTextureTypes{VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, VK_DESCRIPTOR_TYPE_SAMPLER};
	constexpr std::array kRayTypes{
	    VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER};

	// The program's sets: the frame's, of which it reads the constants and the materials, the rays, the
	// scene and the textures.
	const Owned<VkDescriptorSetLayout> frameLayout{vkDevice, MakeSetLayout(vkDevice, kFrameTypes)};
	const Owned<VkDescriptorSetLayout> rayLayout{vkDevice, MakeSetLayout(vkDevice, kRayTypes)};
	const Owned<VkDescriptorSetLayout> sceneLayout{vkDevice, MakeSetLayout(vkDevice, kSceneTypes)};
	const Owned<VkDescriptorSetLayout> textureLayout{vkDevice, MakeSetLayout(vkDevice, kTextureTypes)};
	const std::array<VkDescriptorSetLayout, 4> layouts{
	    frameLayout, rayLayout, sceneLayout, textureLayout};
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

	constexpr std::array<VkDescriptorPoolSize, 5> kSizes{
	    {{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 7},
	     {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1},
	     {VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR, 1},
	     {VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 1},
	     {VK_DESCRIPTOR_TYPE_SAMPLER, 1}}};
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
	std::array<VkDescriptorSet, 4> sets{};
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
	FrameUBO constants;
	constants.environment.y = 1.0e-6f;
	std::vector<glm::vec4> material = Block(words);
	if (words.size() == 0)
		material[kCutoff] = {alphaTest, 0.0f, 0.0f};
	const std::vector<GpuRayInstance> records(kRecords, record);
	const std::array<GpuRayGeometry, 2> geometries{
	    {{.materialOffset = materialOffset, .triangles = 2},
	     {.materialOffset = materialOffset, .triangles = 2}}};
	const auto storage = [&](const void *pData, VkDeviceSize bytes, VkBufferUsageFlags usage)
	{ return context.CreateDeviceBuffer(pData, bytes, usage, "ray-test-scene"); };
	const Buffer frameBuffer =
	    storage(&constants, sizeof(constants), VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT);
	const Buffer materialBuffer = storage(
	    material.data(), material.size() * sizeof(glm::vec4), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
	const Buffer recordBuffer = storage(
	    records.data(), records.size() * sizeof(GpuRayInstance), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
	const Buffer geometryBuffer =
	    storage(geometries.data(), sizeof(geometries), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
	Image image;
	Owned<VkImageView> view;
	UploadTexture(context, HalfCutOut(), "half-cut-out", image, view);
	VkSamplerCreateInfo samplerInfo{};
	samplerInfo.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
	samplerInfo.magFilter = VK_FILTER_LINEAR;
	samplerInfo.minFilter = VK_FILTER_LINEAR;
	samplerInfo.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
	VkSampler madeSampler = VK_NULL_HANDLE;
	REQUIRE(vkCreateSampler(vkDevice, &samplerInfo, nullptr, &madeSampler) == VK_SUCCESS);
	const Owned<VkSampler> sampler{vkDevice, madeSampler};
	const VkDescriptorBufferInfo frameInfo{frameBuffer.handle, 0, VK_WHOLE_SIZE};
	const VkDescriptorBufferInfo materialInfo{materialBuffer.handle, 0, VK_WHOLE_SIZE};
	const VkDescriptorBufferInfo recordInfo{recordBuffer.handle, 0, VK_WHOLE_SIZE};
	const VkDescriptorBufferInfo geometryInfo{geometryBuffer.handle, 0, VK_WHOLE_SIZE};
	const VkDescriptorImageInfo imageInfo{
	    VK_NULL_HANDLE, view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
	const VkDescriptorImageInfo samplerDescriptor{sampler, VK_NULL_HANDLE, VK_IMAGE_LAYOUT_UNDEFINED};
	std::array<VkWriteDescriptorSet, 9> writes{};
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
	writes[3].dstSet = sets[0];
	writes[3].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
	writes[3].pBufferInfo = &frameInfo;
	writes[4].dstSet = sets[0];
	writes[4].dstBinding = 3;
	writes[4].pBufferInfo = &materialInfo;
	writes[5].dstSet = sets[2];
	writes[5].dstBinding = 1;
	writes[5].pBufferInfo = &recordInfo;
	writes[6].dstSet = sets[2];
	writes[6].dstBinding = 2;
	writes[6].pBufferInfo = &geometryInfo;
	writes[7].dstSet = sets[3];
	writes[7].descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
	writes[7].pImageInfo = &imageInfo;
	writes[8].dstSet = sets[3];
	writes[8].dstBinding = 1;
	writes[8].descriptorType = VK_DESCRIPTOR_TYPE_SAMPLER;
	writes[8].pImageInfo = &samplerDescriptor;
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
	ReleaseModel(*device.context, *square);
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
	ReleaseModel(*device.context, *whole);
	ReleaseModel(*device.context, *half);
}


TEST_CASE("Ray query: a ray goes through the hole in what is cut out and stops where it is not")
{
	const TestDevice device;
	if (!device.context || !device.context->Paths().rayTracing.enabled)
	{
		MESSAGE("no Vulkan device that traces rays, not run: " << device.why);
		return;
	}
	DeviceContext &context = *device.context;
	const std::unique_ptr<Model> square = Square(context, false);
	Jobs::WorkerPool workers{2};
	AccelerationStructures structures{device.context, kFramesInFlight};
	GpuRayInstance record{
	    .vertices = square->m_vertexAddress,
	    .indices = context.GetBufferAddress(square->m_indexBuffer),
	    .streams = square->m_streamAddress};

	// The same model twice, cut out and whole: a structure each. The cut-out's alpha is there where x
	// is below its middle, on either side of an edge a fiftieth of its breadth away.
	const std::array<StructureSource, 2> sources{
	    {{square.get(), 0, {0}, RayPart::CutOut}, {square.get(), 0, {0}}}};
	constexpr glm::vec2 kThere{-0.04f, 0.3f};
	constexpr glm::vec2 kHole{0.04f, 0.3f};
	constexpr std::uint32_t kCut = 3;
	constexpr std::uint32_t kWholeDraw = 4;
	std::array<TracedInstance, 2> instances{At(0, kCut, 0.0f), At(1, kWholeDraw, 10.0f)};
	instances[0].bothFaces = true;
	structures.BeginFrame(0);
	structures.Plan(0, sources, instances, kPlenty, workers);
	const std::vector<Ray> rays{
	    Along(0.0f, kThere, -kBack), Along(0.0f, kThere, kBack), Along(0.0f, kHole, -kBack),
	    Along(0.0f, kHole, kBack), Along(10.0f, kHole, -kBack)};
	std::vector<Found> found = Trace(device, structures, rays, record);
	CHECK(Hits(found[0], kCut, kBack));
	CHECK(Hits(found[1], kCut, kBack));
	CHECK(Misses(found[2]));
	CHECK(Misses(found[3]));
	CHECK(Hits(found[4], kWholeDraw, kBack));

	// A cutoff no alpha reaches cuts out all of it; and soft coverage stops a ray where it would stop a
	// fifth of a light's (StoppedShare).
	CHECK(Misses(Trace(device, structures, rays, record, {1.01f, 0.0f})[0]));
	CHECK(Hits(Trace(device, structures, rays, record, {0.5f, 0.3f})[0], kCut, kBack));
	CHECK(Misses(Trace(device, structures, rays, record, {0.5f, 0.15f})[0]));

	// Deformed, it is cut out where its vertices are now.
	const Buffer moved = Deformed(context, 1.0f);
	TracedInstance deformed = At(0, kCut, 0.0f);
	deformed.key = 1;
	deformed.vertices = context.GetBufferAddress(moved);
	deformed.vertexCount = static_cast<std::uint32_t>(kSquare.size());
	record.deformed = deformed.vertices;
	structures.BeginFrame(1);
	structures.Plan(1, sources, {&deformed, 1}, kPlenty, workers);
	found = Trace(device, structures, rays, record);
	CHECK(Hits(found[0], kCut, kBack + 1.0f));
	CHECK(Misses(found[2]));
	record.deformed = 0;

	// Holes behind one another: a ray goes through as many as rays.glsl's kMostCutOutsCrossed and is
	// stopped by the next.
	constexpr std::uint32_t kMostCrossed = 64;
	std::vector<TracedInstance> holes;
	for (std::uint32_t hole = 0; hole <= kMostCrossed; ++hole)
	{
		holes.push_back(At(0, hole, 0.0f));
		holes.back().transform[3].z = 0.01f * static_cast<float>(hole);
	}
	structures.BeginFrame(2);
	structures.Plan(0, sources, std::span{holes}.first(kMostCrossed), kPlenty, workers);
	CHECK(Misses(Trace(device, structures, rays, record)[2]));
	structures.BeginFrame(3);
	structures.Plan(1, sources, holes, kPlenty, workers);
	CHECK_FALSE(Misses(Trace(device, structures, rays, record)[2]));
	ReleaseModel(*device.context, *square);
}


TEST_CASE(
    "Ray query: a draw partly cut out is two instances, whose rest alone stops what only that may")
{
	const TestDevice device;
	if (!device.context || !device.context->Paths().rayTracing.enabled)
	{
		MESSAGE("no Vulkan device that traces rays, not run: " << device.why);
		return;
	}
	DeviceContext &context = *device.context;
	const std::unique_ptr<Model> square = Square(context, false);
	Jobs::WorkerPool workers{2};
	AccelerationStructures structures{device.context, kFramesInFlight};
	const GpuRayInstance record{
	    .vertices = square->m_vertexAddress,
	    .indices = context.GetBufferAddress(square->m_indexBuffer),
	    .streams = square->m_streamAddress};
	const std::array<StructureSource, 2> sources{
	    {{square.get(), 0, {0}, RayPart::CutOut}, {square.get(), 0, {0}}}};
	constexpr std::uint32_t kDraw = 3;
	std::array<TracedInstance, 2> instances{At(0, kDraw, 0.0f), At(1, kDraw, 0.0f)};
	instances[0].part = RayPart::CutOut;
	instances[1].firstGeometry = 1;
	instances[1].transform[3].z = 1.0f;
	structures.BeginFrame(0);
	structures.Plan(0, sources, instances, kPlenty, workers);
	std::vector<Ray> rays{Along(0.0f, kBoth, -kBack), Along(0.0f, kWhole, -kBack)};
	rays.push_back(rays[0]);
	rays[2].direction.w = 1.0f;
	const std::vector<Found> found = Trace(device, structures, rays, record);
	const auto is = [](const Found &hit, float distance, std::uint32_t geometry, bool cutOut)
	{
		return Hits(hit, kDraw, distance) && hit.hit.y == geometry &&
		       hit.distance.y == (cutOut ? 1.0f : 0.0f);
	};
	CHECK(is(found[0], kBack, 0, true));
	CHECK(is(found[1], kBack + 1.0f, 1, false));
	CHECK(is(found[2], kBack + 1.0f, 1, false));
	ReleaseModel(*device.context, *square);
}


TEST_CASE("Ray query: a micromap answers for what is cut out, and still does as its draw deforms")
{
	const TestDevice device;
	if (!device.context || !device.context->Paths().opacityMicromaps.enabled)
	{
		MESSAGE("no Vulkan device that has opacity micromaps, not run: " << device.why);
		return;
	}
	DeviceContext &context = *device.context;
	const std::unique_ptr<Model> square = Square(context, false);

	// It says otherwise than the texture, so that what answered is known: the first triangle's hole is
	// there and the rest of it not, but for its middle, which the texture answers for; and the second
	// is undecided.
	Geometry::OpacityPart &part = square->m_opacity.emplace_back();
	part.indices = {0, -4};
	part.subdivisions = {1};
	part.states.resize(Geometry::OpacityBytes(1));
	constexpr glm::vec2 kFirst{-0.7f, -0.9f};
	constexpr glm::vec2 kFirstHole{0.7f, -0.9f};
	constexpr glm::vec2 kMiddle{-0.1f, -0.5f};
	constexpr glm::vec2 kSecond{-0.1f, 0.9f};
	const std::uint32_t there = Geometry::MicroTriangleIndex(0.1f, 0.1f, 1);
	const std::uint32_t middle = Geometry::MicroTriangleIndex(0.4f, 0.4f, 1);
	part.states[0] = static_cast<std::byte>((1u << (there * 2)) | (3u << (middle * 2)));
	Jobs::WorkerPool workers{2};
	AccelerationStructures structures{device.context, kFramesInFlight};
	GpuRayInstance record{
	    .vertices = square->m_vertexAddress,
	    .indices = context.GetBufferAddress(square->m_indexBuffer),
	    .streams = square->m_streamAddress};
	const std::array<StructureSource, 1> sources{{{square.get(), 0, {0}, RayPart::CutOut, {true}}}};
	constexpr std::uint32_t kDraw = 3;
	TracedInstance instance = At(0, kDraw, 0.0f);
	instance.part = RayPart::CutOut;
	std::vector<Ray> rays{
	    Along(0.0f, kFirst, -kBack), Along(0.0f, kFirstHole, -kBack), Along(0.0f, kMiddle, -kBack),
	    Along(0.0f, kSecond, -kBack)};
	rays.push_back(rays[1]);
	rays.back().direction.w = 1.0f;
	std::vector<Buffer> kept;
	for (std::uint32_t frame = 0; frame < 4; ++frame)
	{
		CAPTURE(frame);

		// At rest, and then deformed: built, and refitted twice.
		float distance = kBack;
		if (frame != 0)
		{
			distance += static_cast<float>(frame);
			kept.push_back(Deformed(context, static_cast<float>(frame)));
			instance.key = 1;
			instance.vertices = context.GetBufferAddress(kept.back());
			instance.vertexCount = static_cast<std::uint32_t>(kSquare.size());
			record.deformed = instance.vertices;
		}
		structures.BeginFrame(frame);
		structures.Plan(frame % kFramesInFlight, sources, {&instance, 1}, kPlenty, workers);
		CHECK(structures.Stats().refits == (frame > 1 ? 1 : 0));
		CHECK(structures.Stats().modelBytes > 0);
		const std::vector<Found> found = Trace(device, structures, rays, record);
		CHECK(Misses(found[0]));
		CHECK(Hits(found[1], kDraw, distance));
		CHECK(found[1].distance.y == 1.0f);
		CHECK(Hits(found[2], kDraw, distance));
		CHECK(Hits(found[3], kDraw, distance));
		CHECK(Misses(found[4]));
	}
	CHECK(structures.Measure(sources[0], false).micromaps > 0);
	structures.Release();
	ReleaseModel(*device.context, *square);
}


TEST_CASE(
    "Ambient occlusion: a box near the camera that the frame's edge cuts is as open by samples as by "
    "rays")
{
	// The low box of scene/red-wall.yaml from where that is seen: the floor before its left foot is in
	// the frame, and before its right foot is not.
	std::array<TextureData, 2> shots;
	for (const bool rays : {false, true})
	{
		RendererOptions options = StageOptions();
		options.windowWidth = 480;
		options.windowHeight = 270;
		options.paths.rayOcclusion = rays;
		Stage stage{options, 0};
		if (!stage.pRenderer)
			return;
		entt::registry &registry = stage.scene.Registry();
		auto &camera = registry.get<Scene::CameraComponent>(stage.camera);
		camera.position = {0.0, 1.4, 2.45};
		camera.verticalFovDegrees = 62.0f;
		registry.get<Scene::WorldTransformComponent>(stage.box).matrix = glm::scale(
		    glm::rotate(
		        glm::translate(glm::dmat4{1.0}, {0.8, 0.35, -0.3}), -0.3, glm::dvec3{0.0, 1.0, 0.0}),
		    glm::dvec3{0.4, 0.35, 0.4});
		registry.get<Scene::MeshComponent>(stage.box).material.clear();
		const entt::entity floor = registry.create();
		registry.emplace<Scene::MeshComponent>(floor).shape = Scene::Shape::Box;
		registry.emplace<Scene::WorldTransformComponent>(floor).matrix =
		    glm::scale(glm::translate(glm::dmat4{1.0}, {0.0, -0.05, 0.0}), glm::dvec3{2.1, 0.05, 2.6});
		stage.pRenderer->SetAmbientOcclusion(true);
		stage.pRenderer->SetDebugView(DebugView::AmbientAccess);
		stage.Frames(Stage::kLoaded);
		shots.at(rays ? 1 : 0) = stage.Shot();
		if (stage.pRenderer->GetFrameStats().rayOcclusion != rays)
			return;
	}

	// The foot of its face at the left and at the right.
	const auto mean = [](const TextureData &shot, std::uint32_t left)
	{
		int sum = 0;
		for (std::uint32_t y = 246; y < 254; ++y)
			for (std::uint32_t x = left; x < left + 16; ++x)
				sum += Channel(shot, x, y, 0);
		return sum / (8 * 16);
	};
	const auto &[samples, rays] = shots;
	CHECK(std::abs(mean(samples, 274) - mean(samples, 324)) <= 12);
	for (const std::uint32_t left : {274u, 324u})
	{
		CAPTURE(left);
		CHECK(std::abs(mean(samples, left) - mean(rays, left)) <= 60);
	}
}


TEST_CASE(
    "Ray query: a light's ray takes the colour of the panes it goes through, and no other ray meets "
    "them")
{
	const TestDevice device;
	if (!device.context || !device.context->Paths().rayTracing.enabled)
	{
		MESSAGE("no Vulkan device that traces rays, not run: " << device.why);
		return;
	}
	DeviceContext &context = *device.context;
	const std::unique_ptr<Model> square = Square(context, false);
	Jobs::WorkerPool workers{2};
	AccelerationStructures structures{device.context, kFramesInFlight};
	const GpuRayInstance record{
	    .vertices = square->m_vertexAddress,
	    .indices = context.GetBufferAddress(square->m_indexBuffer),
	    .streams = square->m_streamAddress};
	const std::array<StructureSource, 2> sources{
	    {{square.get(), 0, {0}, RayPart::Pane}, {square.get(), 0, {0}}}};

	// One pane; two of them; a pane and a wall past it; and one more than a ray takes the colour of
	// (rays.glsl's kMostPanes).
	constexpr std::uint32_t kStack = 9;
	constexpr std::uint32_t kWall = 5;
	std::vector<TracedInstance> instances;
	const auto stand = [&](std::uint32_t source, float x, float z)
	{
		instances.push_back(At(source, source == 0 ? 3 : kWall, x));
		instances.back().transform[3].z = z;
		instances.back().part = sources[source].part;
	};
	stand(0, 0.0f, 0.0f);
	stand(0, 10.0f, 0.0f);
	stand(0, 10.0f, 1.0f);
	stand(0, 20.0f, 0.0f);
	stand(1, 20.0f, 1.0f);
	for (std::uint32_t pane = 0; pane < kStack; ++pane)
		stand(0, 30.0f, 0.1f * static_cast<float>(pane));
	structures.BeginFrame(0);
	structures.Plan(0, sources, instances, kPlenty, workers);

	// The texture's alpha is nought where x is over its middle.
	constexpr glm::vec2 kThere{-0.5f, 0.3f};
	constexpr glm::vec2 kHole{0.5f, 0.3f};
	const auto light = [](float x, glm::vec2 place, float z)
	{
		Ray ray = Along(x, place, z);
		ray.direction.w = 2.0f;
		return ray;
	};
	const std::vector<Ray> rays{light(0.0f, kThere, -kBack),  light(0.0f, kThere, kBack),
	                            light(0.0f, kHole, -kBack),   light(10.0f, kThere, -kBack),
	                            light(20.0f, kThere, -kBack), light(30.0f, kThere, -kBack),
	                            Along(0.0f, kThere, -kBack),  Along(20.0f, kThere, -kBack)};

	// By the ray from the material, and by the tint worked out before: the same, to a byte's rounding.
	const auto trace = [&](std::initializer_list<MaterialWord> words)
	{
		std::vector<Found> read = Trace(device, structures, rays, record, {}, words);
		const std::optional<std::uint32_t> plain = PlainPane(Block(words));
		REQUIRE(plain);
		const std::vector<Found> kept = Trace(device, structures, rays, record, {}, words, *plain);
		for (std::size_t ray = 0; ray < rays.size(); ++ray)
		{
			CAPTURE(ray);
			CHECK(read[ray].hit == kept[ray].hit);
			if (Misses(read[ray]) && ray != 2)
				CHECK(
				    glm::all(
				        glm::lessThan(glm::abs(read[ray].tint - kept[ray].tint), glm::vec4{0.012f})));
		}
		return read;
	};
	const auto lets = [](const Found &found, glm::vec3 share)
	{
		return Misses(found) &&
		       glm::all(glm::lessThan(glm::abs(glm::vec3{found.tint} - share), glm::vec3{0.002f}));
	};

	// How a ray reads the material (material_block.glsl's kHit), in the last word of its sets.
	static constexpr std::size_t kSets = kParameters - 1;
	const auto kind = [](std::uint32_t hit)
	{ return MaterialWord{kSets, {0.0f, 0.0f, 0.0f, std::bit_cast<float>(hit)}}; };
	constexpr std::uint32_t kSurface = 1;
	constexpr std::uint32_t kPane = 6;
	constexpr glm::vec3 kNone{1.0f};

	// Glass: its tint, from either side, whatever the alpha is.
	constexpr glm::vec3 kTint{0.5f, 0.75f, 0.9f};
	std::vector<Found> found = trace({kind(kPane), {kParameters, {kTint, 1.0f}}});
	CHECK(lets(found[0], kTint));
	CHECK(lets(found[1], kTint));
	CHECK(lets(found[2], kTint));
	CHECK(lets(found[3], kTint * kTint));
	CHECK(Hits(found[4], kWall, kBack + 1.0f));
	CHECK(lets(found[5], glm::pow(kTint, glm::vec3{8.0f})));
	CHECK(lets(found[6], kNone));
	CHECK(Hits(found[7], kWall, kBack + 1.0f));

	// So dark that it stops the light.
	found = trace({kind(kPane), {kParameters, {0.001f, 0.002f, 0.001f, 1.0f}}});
	CHECK(Hits(found[0], 3, kBack));

	// A blended surface covers its alpha of the light, on the side it is drawn from alone unless it has
	// two.
	const MaterialWord blended{kParameters + 17, {1.0f, 0.0f, 0.0f, 0.0f}};
	const MaterialWord half{kParameters, {0.9f, 0.5f, 0.1f, 0.4f}};
	found = trace({kind(kSurface), half, blended});
	CHECK(lets(found[0], glm::vec3{0.6f}));
	CHECK(lets(found[1], kNone));
	CHECK(lets(found[2], kNone));
	found = trace({kind(kSurface), half, blended, {kParameters + 19, {1.0f, 0.0f, 0.0f, 0.0f}}});
	CHECK(lets(found[1], glm::vec3{0.6f}));

	// One that transmits: its share, by its colour, and by its volume over the way through.
	found = trace(
	    {kind(kSurface),
	     {kParameters, {0.8f, 0.4f, 1.0f, 1.0f}},
	     {kParameters + 10, {0.5f, 0.0f, 0.0f, 0.0f}},
	     {kParameters + 11, {2.0f, 0.0f, 0.0f, 0.0f}},
	     {kParameters + 12, {0.5f, 1.0f, 0.25f, 1.0f}}});
	CHECK(lets(found[0], {0.1f, 0.2f, 0.03125f}));
	CHECK(lets(found[1], kNone));

	// What is read of a texture, or of the vertices' colours, is the ray's to read.
	CHECK_FALSE(PlainPane(Block({kind(kPane), {0, {std::bit_cast<float>(7u), 0.0f, 0.0f, 0.0f}}})));
	CHECK_FALSE(PlainPane(Block(
	    {{kSets, {0.0f, std::bit_cast<float>(1u), 0.0f, std::bit_cast<float>(kSurface)}}, blended})));
	structures.Release();
	ReleaseModel(context, *square);
}


TEST_CASE("Ray instances: a draw's panes are an instance after the rest of it, of a mask of their own")
{
	const std::array<RaySource, 3> sources{
	    {{.record = {}, .part = RayPart::CutOut, .nextFrom = 2},
	     {.record = {}, .part = RayPart::Whole, .nextFrom = 5},
	     {.record = {}, .part = RayPart::Pane}}};
	const std::array<VkDeviceAddress, 3> addresses{0x100, 0x200, 0x300};
	const std::array<SceneDrawCommand, 1> draws{};
	const std::array<PlannedInstance, 1> planned{{{0, 0}}};
	const std::array<std::uint32_t, 1> drawnWhole{0};
	const std::array<glm::vec2, 1> lifts{};
	const std::array<DeformRange, 1> ranges{};
	const RayInstancePlan plan{draws, planned, sources, drawnWhole, lifts, ranges, 0, {}};
	std::array<TracedInstance, 3> instances;
	std::array<GpuRayInstance, 1> records;
	WriteRayInstances(plan, 0, 1, instances, records);
	std::array<VkAccelerationStructureInstanceKHR, 3> written;
	WriteStructureInstances(instances, addresses, written);

	// The masks and the records' low bits as rays.glsl has them.
	constexpr std::array<std::uint32_t, 3> kMasks{2, 1, 8};
	constexpr std::array<std::uint32_t, 3> kRecordOffsets{1, 2 << 2, (5 << 2) | 2};
	for (std::size_t part = 0; part < written.size(); ++part)
	{
		CHECK(written[part].accelerationStructureReference == addresses[part]);
		CHECK(written[part].mask == kMasks[part]);
		CHECK(written[part].instanceShaderBindingTableRecordOffset == kRecordOffsets[part]);
	}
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
	     {{.vertices = 5,
	       .indices = 6,
	       .streams = 7,
	       .firstGeometry = 8,
	       .flags = kRayTraced | kRayPassedBy},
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
	CHECK(serial.records[1].flags == (kRayTraced | kRayPassedBy));
	CHECK(serial.records[1].deformed == 0);
	CHECK(serial.records[2].flags == kRayTraced);
	CHECK(serial.records[4].flags == (kRayTraced | kRayExact));
	CHECK(serial.records[10].deformed == kDeformed + (10 * sizeof(GpuDeformedVertex)));
	CHECK(serial.records[10].lift == lifts[10]);
	CHECK(serial.structures[0].instanceCustomIndex == 1);

	// The second source's are an everyday plant's, of a bit of their own (rays.glsl's kButPlants).
	CHECK(serial.structures[0].mask == 4);
	CHECK(serial.structures[1].mask == 1);
	CHECK(serial.structures[0].accelerationStructureReference == structures[1]);
	CHECK(serial.structures[0].flags == VK_GEOMETRY_INSTANCE_TRIANGLE_FACING_CULL_DISABLE_BIT_KHR);
	CHECK(serial.structures[0].transform.matrix[0][3] == draws[1].renderTransform[3][0]);
}
