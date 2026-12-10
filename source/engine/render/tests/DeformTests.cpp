#include "vulkan/SceneDraws.h"

#include <doctest/doctest.h>

#include <fastgltf/core.hpp>
#include <fastgltf/glm_element_traits.hpp>
#include <fastgltf/tools.hpp>
#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <functional>
#include <limits>
#include <map>
#include <memory>
#include <random>
#include <span>
#include <string>
#include <vector>

#include <jettison/core/File.h>
#include <jettison/geometry/GltfFile.h>
#include <jettison/vfs/FileSystem.h>

#include "DeviceFixture.h"
#include "vulkan/Model.h"
#include "vulkan/PipelineCache.h"

using namespace Jettison;
using namespace Jettison::Render;

namespace
{
// deform.comp's bindings in the frame's descriptor set: the joint palette and the deformed vertices.
constexpr std::uint32_t kPaletteBinding = 1;
constexpr std::uint32_t kDeformedBinding = 17;

// What the buffer holds past the last draw's vertices, as bits no vertex is, to show no draw wrote
// beyond its range.
constexpr std::uint32_t kUnwritten = 0xA5A5A5A5u;
constexpr std::uint32_t kPaddingVertices = 5;

// The most a float result of the shader may differ from the double one, absolute and by the value.
constexpr double kTolerance = 2e-4;

// A model's vertices, and the joints of the skin that poses them (at least the eight a vertex names).
struct Skin
{
	std::uint32_t vertices;
	std::uint32_t joints;
};

// Float draws from a seeded generator: the standard fixes the engine's sequence, not its
// distributions, so the values are made here.
class Values
{
  public:
	explicit Values(std::uint32_t seed) : m_engine{seed}
	{
	}

	// In [low, high].
	float Next(float low, float high)
	{
		constexpr std::uint32_t kSteps = 10'000;
		return low + ((high - low) * static_cast<float>(m_engine() % (kSteps + 1)) /
		              static_cast<float>(kSteps));
	}

	std::uint32_t Below(std::uint32_t limit)
	{
		return m_engine() % limit;
	}

  private:
	std::mt19937 m_engine;
};


// Vertices that each name eight joints, all of them weighed, the weights summing to one.
std::vector<Vertex> SkinnedVertices(const Skin &skin, Values &values)
{
	constexpr std::uint32_t kInfluences = 8;
	std::vector<Vertex> vertices(skin.vertices);
	for (Vertex &vertex : vertices)
	{
		vertex.pos = {values.Next(-2.0f, 2.0f), values.Next(-2.0f, 2.0f), values.Next(-2.0f, 2.0f)};
		vertex.normal = glm::normalize(
		    glm::vec3{values.Next(-1.0f, 1.0f), values.Next(-1.0f, 1.0f), values.Next(0.1f, 1.0f)});
		const glm::vec3 tangent = glm::normalize(
		    glm::vec3{values.Next(-1.0f, 1.0f), values.Next(-1.0f, 1.0f), values.Next(-1.0f, 1.0f)});
		vertex.tangent = {tangent, values.Below(2) == 0 ? 1.0f : -1.0f};
		const std::uint32_t first = values.Below(skin.joints);
		std::array<float, kInfluences> weights{};
		float sum = 0.0f;
		for (float &weight : weights)
		{
			weight = values.Next(0.1f, 1.0f);
			sum += weight;
		}
		for (std::uint32_t influence = 0; influence < kInfluences; ++influence)
		{
			const std::uint32_t joint = (first + influence) % skin.joints;
			const float weight = weights[influence] / sum;
			if (influence < 4)
			{
				vertex.joints[static_cast<glm::length_t>(influence)] = joint;
				vertex.weights[static_cast<glm::length_t>(influence)] = weight;
			}
			else
			{
				vertex.joints1[static_cast<glm::length_t>(influence - 4)] = joint;
				vertex.weights1[static_cast<glm::length_t>(influence - 4)] = weight;
			}
		}
	}
	return vertices;
}


// Distinct poses: a rotation about an axis, a non-uniform scale and a translation each.
std::vector<glm::mat4> Pose(std::uint32_t joints, Values &values)
{
	std::vector<glm::mat4> matrices;
	for (std::uint32_t joint = 0; joint < joints; ++joint)
	{
		const glm::vec3 axis = glm::normalize(
		    glm::vec3{values.Next(-1.0f, 1.0f), values.Next(-1.0f, 1.0f), values.Next(0.2f, 1.0f)});
		glm::mat4 matrix = glm::translate(
		    glm::mat4{1.0f},
		    {values.Next(-3.0f, 3.0f), values.Next(-3.0f, 3.0f), values.Next(-3.0f, 3.0f)});
		matrix = glm::rotate(matrix, values.Next(-3.0f, 3.0f), axis);
		matrix = glm::scale(
		    matrix, {values.Next(0.6f, 1.4f), values.Next(0.6f, 1.4f), values.Next(0.6f, 1.4f)});
		matrices.push_back(matrix);
	}
	return matrices;
}


// What the pass writes for a vertex, worked in double precision from the vertex and the palette alone.
GpuDeformedVertex Reference(
    const Vertex &vertex, const std::vector<glm::mat4> &palette, std::uint32_t firstJoint,
    bool secondary = true)
{
	glm::dmat4 skin{0.0};
	for (glm::length_t influence = 0; influence < 4; ++influence)
	{
		skin += static_cast<double>(vertex.weights[influence]) *
		        glm::dmat4{palette[firstJoint + vertex.joints[influence]]};
		if (secondary)
			skin += static_cast<double>(vertex.weights1[influence]) *
			        glm::dmat4{palette[firstJoint + vertex.joints1[influence]]};
	}
	GpuDeformedVertex expected;
	expected.position = glm::vec3{skin * glm::dvec4{glm::dvec3{vertex.pos}, 1.0}};
	// The normal follows the faces it is normal to: by the linear part's inverse transpose, scaled by
	// the size of its determinant, as the pass leaves the length to the vertex stages.
	const glm::dmat3 linear{skin};
	const double determinant = glm::determinant(linear);
	expected.normal = glm::vec3{
	    determinant != 0.0
	        ? std::abs(determinant) * (glm::transpose(glm::inverse(linear)) * glm::dvec3{vertex.normal})
	        : linear * glm::dvec3{vertex.normal}};
	expected.tangent = {
	    glm::vec3{glm::dmat3{skin} * glm::dvec3{glm::vec3{vertex.tangent}}}, vertex.tangent.w};
	return expected;
}


bool Near(const glm::vec3 &got, const glm::vec3 &want)
{
	for (glm::length_t axis = 0; axis < 3; ++axis)
		if (!std::isfinite(got[axis]) ||
		    std::abs(static_cast<double>(got[axis]) - static_cast<double>(want[axis])) >
		        kTolerance * (1.0 + std::abs(static_cast<double>(want[axis]))))
			return false;
	return true;
}

TEST_CASE("Deform: the comparison with the CPU refuses a component that is not a number")
{
	const glm::vec3 want{1.0f, 2.0f, 3.0f};
	CHECK(Near(want, want));
	CHECK_FALSE(Near({std::numeric_limits<float>::quiet_NaN(), 2.0f, 3.0f}, want));
	CHECK_FALSE(Near({1.0f, std::numeric_limits<float>::infinity(), 3.0f}, want));
}


// Runs what it is given as it goes out of scope.
class Cleanup
{
  public:
	explicit Cleanup(std::function<void()> work) : m_work{std::move(work)}
	{
	}

	~Cleanup()
	{
		m_work();
	}

	Cleanup(const Cleanup &) = delete;

	Cleanup &operator=(const Cleanup &) = delete;

  private:
	std::function<void()> m_work;
};
// Runs deform.comp through the production dispatch for the ranges, its palette and deformed vertices
// bound as the frame's descriptor set binds them, into a buffer filled with kUnwritten, and returns
// the buffer: the draws' vertices and kPaddingVertices past them.
std::vector<GpuDeformedVertex> RunDeform(
    const TestDevice &device, const std::vector<DeformRange> &ranges,
    const std::vector<glm::mat4> &palette, std::uint32_t vertices)
{
	DeviceContext &context = *device.context;
	const VkDevice vkDevice = context.GetLogicalDevice();
	// What the test makes, freed however it ends: a failed REQUIRE leaves the device with nothing live,
	// which its teardown would report.
	VkDescriptorSetLayout setLayout = VK_NULL_HANDLE;
	VkPipelineLayout layout = VK_NULL_HANDLE;
	VkDescriptorPool pool = VK_NULL_HANDLE;
	Buffer paletteBuffer;
	Buffer deformedBuffer;
	Buffer readbackBuffer;
	Vfs::FileSystem assets;
	assets.AddMount({"base", JETTISON_ENGINE_ASSET_DIR, false});
	PipelineCache pipelines{device.context, assets};
	const Cleanup cleanup{[&]
	                      {
		                      pipelines.Destroy();
		                      vkDestroyDescriptorPool(vkDevice, pool, nullptr);
		                      vkDestroyPipelineLayout(vkDevice, layout, nullptr);
		                      vkDestroyDescriptorSetLayout(vkDevice, setLayout, nullptr);
		                      context.DestroyBuffer(readbackBuffer);
		                      context.DestroyBuffer(deformedBuffer);
		                      context.DestroyBuffer(paletteBuffer);
	                      }};

	// The program as the frame's descriptor set binds it: the palette and the deformed vertices, the
	// two bindings deform.comp reads and writes, and the push constants the production recording uses.
	constexpr std::array<VkDescriptorSetLayoutBinding, 2> bindings{{
	    {kPaletteBinding, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr},
	    {kDeformedBinding, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr},
	}};
	VkDescriptorSetLayoutCreateInfo setLayoutInfo{};
	setLayoutInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
	setLayoutInfo.bindingCount = static_cast<std::uint32_t>(bindings.size());
	setLayoutInfo.pBindings = bindings.data();
	REQUIRE(vkCreateDescriptorSetLayout(vkDevice, &setLayoutInfo, nullptr, &setLayout) == VK_SUCCESS);
	const VkPushConstantRange pushRange{VK_SHADER_STAGE_COMPUTE_BIT, 0, kDeformPushBytes};
	VkPipelineLayoutCreateInfo layoutInfo{};
	layoutInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
	layoutInfo.setLayoutCount = 1;
	layoutInfo.pSetLayouts = &setLayout;
	layoutInfo.pushConstantRangeCount = 1;
	layoutInfo.pPushConstantRanges = &pushRange;
	REQUIRE(vkCreatePipelineLayout(vkDevice, &layoutInfo, nullptr, &layout) == VK_SUCCESS);
	const PipelineRef pipeline = pipelines.GetCompute("deform", layout);

	const VkDescriptorPoolSize poolSize{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 2};
	VkDescriptorPoolCreateInfo poolInfo{};
	poolInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
	poolInfo.maxSets = 1;
	poolInfo.poolSizeCount = 1;
	poolInfo.pPoolSizes = &poolSize;
	REQUIRE(vkCreateDescriptorPool(vkDevice, &poolInfo, nullptr, &pool) == VK_SUCCESS);
	VkDescriptorSetAllocateInfo setInfo{};
	setInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
	setInfo.descriptorPool = pool;
	setInfo.descriptorSetCount = 1;
	setInfo.pSetLayouts = &setLayout;
	VkDescriptorSet set = VK_NULL_HANDLE;
	REQUIRE(vkAllocateDescriptorSets(vkDevice, &setInfo, &set) == VK_SUCCESS);

	// The deformed vertices have room past the last draw's, which no draw may write.
	const VkDeviceSize deformedBytes =
	    static_cast<VkDeviceSize>(vertices + kPaddingVertices) * sizeof(GpuDeformedVertex);
	paletteBuffer = context.CreateDeviceBuffer(
	    palette.data(), palette.size() * sizeof(glm::mat4), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
	    "deform-test-palette");
	deformedBuffer = context.CreateBuffer(
	    deformedBytes,
	    VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT |
	        VK_BUFFER_USAGE_TRANSFER_DST_BIT,
	    MemoryUse::Device, "deform-test-deformed");
	readbackBuffer = context.CreateBuffer(
	    deformedBytes, VK_BUFFER_USAGE_TRANSFER_DST_BIT, MemoryUse::Readback, "deform-test-readback");
	const VkDescriptorBufferInfo paletteInfo{paletteBuffer.handle, 0, paletteBuffer.size};
	const VkDescriptorBufferInfo deformedInfo{deformedBuffer.handle, 0, deformedBuffer.size};
	std::array<VkWriteDescriptorSet, 2> writes{};
	for (VkWriteDescriptorSet &write : writes)
	{
		write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
		write.dstSet = set;
		write.descriptorCount = 1;
		write.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
	}
	writes[0].dstBinding = kPaletteBinding;
	writes[0].pBufferInfo = &paletteInfo;
	writes[1].dstBinding = kDeformedBinding;
	writes[1].pBufferInfo = &deformedInfo;
	vkUpdateDescriptorSets(
	    vkDevice, static_cast<std::uint32_t>(writes.size()), writes.data(), 0, nullptr);

	// Fill, deform, copy out, each made visible to the next.
	const auto barrier = [](VkCommandBuffer commandBuffer, VkPipelineStageFlags fromStage,
	                        VkAccessFlags from, VkPipelineStageFlags toStage, VkAccessFlags to)
	{
		VkMemoryBarrier memory{};
		memory.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
		memory.srcAccessMask = from;
		memory.dstAccessMask = to;
		vkCmdPipelineBarrier(commandBuffer, fromStage, toStage, 0, 1, &memory, 0, nullptr, 0, nullptr);
	};
	const VkCommandBuffer commands = context.BeginSingleTimeCommands();
	vkCmdFillBuffer(commands, deformedBuffer.handle, 0, VK_WHOLE_SIZE, kUnwritten);
	barrier(
	    commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT,
	    VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_WRITE_BIT);
	vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_COMPUTE, pipeline);
	vkCmdBindDescriptorSets(commands, VK_PIPELINE_BIND_POINT_COMPUTE, layout, 0, 1, &set, 0, nullptr);
	RecordDeformDispatches(commands, layout, ranges);
	barrier(
	    commands, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_WRITE_BIT,
	    VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_READ_BIT);
	const VkBufferCopy copy{0, 0, deformedBytes};
	vkCmdCopyBuffer(commands, deformedBuffer.handle, readbackBuffer.handle, 1, &copy);
	barrier(
	    commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT,
	    VK_PIPELINE_STAGE_HOST_BIT, VK_ACCESS_HOST_READ_BIT);
	context.EndSingleTimeCommands(commands);
	std::vector<GpuDeformedVertex> written(vertices + kPaddingVertices);
	context.ReadBuffer(readbackBuffer, written.data(), deformedBytes);
	return written;
}
// The vertex morphed by its deltas at the weights, summed in double precision: what the pass makes of
// it before it skins it.
Vertex Morphed(const Vertex &vertex, std::span<const MorphDelta> deltas, std::span<const float> weights)
{
	glm::dvec3 position{vertex.pos};
	glm::dvec3 normal{vertex.normal};
	glm::dvec3 tangent{glm::vec3{vertex.tangent}};
	for (const MorphDelta &delta : deltas)
	{
		const double weight = weights[delta.target];
		position += weight * glm::dvec3{delta.position};
		normal += weight * glm::dvec3{delta.normal};
		tangent += weight * glm::dvec3{delta.tangent};
	}
	Vertex morphed = vertex;
	morphed.pos = glm::vec3{position};
	morphed.normal = glm::vec3{normal};
	morphed.tangent = {glm::vec3{tangent}, vertex.tangent.w};
	return morphed;
}


// An attribute of the file as three floats a vertex.
std::vector<glm::vec3> Vec3s(const fastgltf::Asset &asset, std::size_t accessor)
{
	std::vector<glm::vec3> read(asset.accessors[accessor].count);
	fastgltf::iterateAccessorWithIndex<glm::vec3>(
	    asset, asset.accessors[accessor], [&](glm::vec3 value, std::size_t at) { read[at] = value; });
	return read;
}
} // namespace


TEST_CASE("Deform: the compute pass poses every draw's vertices as a CPU calculation does")
{
	const TestDevice device;
	if (!device.context)
	{
		MESSAGE("no Vulkan device, not run: " << device.why);
		return;
	}
	// Two models, neither a whole number of workgroups of 64, drawn by four draws: the first model
	// twice under poses of their own, a shape at rest between, and the second model.
	const std::array<Skin, 2> skins{{{150, 9}, {70, 12}}};
	Values values{1};
	std::array<std::vector<Vertex>, 2> sources;
	std::array<std::unique_ptr<Model>, 2> models;
	for (std::size_t index = 0; index < skins.size(); ++index)
	{
		sources[index] = SkinnedVertices(skins[index], values);
		std::vector<Model::MeshLevel> levels(1);
		levels[0].vertices = sources[index];
		levels[0].texCoords.resize(sources[index].size());
		levels[0].indices = {0, 1, 2};
		models[index] = Model::FromMeshes(std::move(levels), {1.0f, 1.0f, 1.0f}, "skinned");
		models[index]->m_skinJoints = skins[index].joints;
		models[index]->Upload(*device.context, "deform-test-" + std::to_string(index));
	}
	const Cleanup cleanup{[&]
	                      {
		                      for (const std::unique_ptr<Model> &pModel : models)
			                      ReleaseModel(*device.context, *pModel);
	                      }};
	std::array<Animation::MeshPose, 3> poses;
	poses[0].jointMatrices = Pose(skins[0].joints, values);
	poses[1].jointMatrices = Pose(skins[1].joints, values);
	poses[2].jointMatrices = Pose(skins[0].joints, values);
	std::vector<SceneDrawCommand> draws(4);
	draws[0].model = models[0].get();
	draws[0].pose = &poses[0];
	draws[1].model = models[0].get();
	draws[2].model = models[1].get();
	draws[2].pose = &poses[1];
	draws[3].model = models[0].get();
	draws[3].pose = &poses[2];

	// The palette starts with a matrix no draw is posed by, as the frame's does, so no range starts at
	// 0.
	std::vector<DeformRange> ranges;
	std::vector<glm::mat4> palette{glm::mat4{1.0f}};
	std::vector<std::uint32_t> lods(draws.size(), 0);
	const std::uint32_t vertices = PlanDeforms(draws, lods, kMaxDeformedVertices, ranges, palette);
	REQUIRE(vertices == skins[0].vertices + skins[1].vertices + skins[0].vertices);
	REQUIRE(ranges.size() == draws.size());
	CHECK(ranges[0].firstJoint == 1);
	CHECK(ranges[1].vertices == 0);
	CHECK(ranges[2].firstVertex == skins[0].vertices);
	CHECK(ranges[3].firstJoint == 1 + skins[0].joints + skins[1].joints);

	const std::vector<GpuDeformedVertex> written = RunDeform(device, ranges, palette, vertices);

	// Every deformed draw's vertices as the CPU calculation has them, and the rest of the buffer as
	// it was: a draw at rest has no range, and none writes past its own.
	std::uint32_t wrong = 0;
	std::uint32_t missingSecondary = 0;
	std::string first;
	for (std::size_t drawIndex = 0; drawIndex < draws.size(); ++drawIndex)
	{
		const DeformRange &range = ranges[drawIndex];
		if (range.vertices == 0)
			continue;
		const std::vector<Vertex> &source = sources[draws[drawIndex].model == models[0].get() ? 0 : 1];
		for (std::uint32_t vertex = 0; vertex < range.vertices; ++vertex)
		{
			const GpuDeformedVertex &got = written[range.firstVertex + vertex];
			const GpuDeformedVertex want = Reference(source[vertex], palette, range.firstJoint);
			if (!Near(got.position, want.position) || !Near(got.normal, want.normal) ||
			    !Near(glm::vec3{got.tangent}, glm::vec3{want.tangent}) ||
			    got.tangent.w != want.tangent.w)
			{
				if (wrong++ == 0)
					first = "draw " + std::to_string(drawIndex) + " vertex " + std::to_string(vertex);
			}

			// The first four influences alone are not what it wrote, so the other four were read.
			const GpuDeformedVertex primary =
			    Reference(source[vertex], palette, range.firstJoint, false);
			if (!Near(got.position, primary.position) && !Near(got.normal, primary.normal) &&
			    !Near(glm::vec3{got.tangent}, glm::vec3{primary.tangent}))
				++missingSecondary;
		}
	}
	INFO("the first mismatch: " << first);
	CHECK(wrong == 0);
	CHECK(missingSecondary == vertices);
	for (std::uint32_t pad = 0; pad < kPaddingVertices; ++pad)
	{
		std::array<std::uint32_t, sizeof(GpuDeformedVertex) / sizeof(std::uint32_t)> words{};
		std::memcpy(words.data(), &written[vertices + pad], sizeof(GpuDeformedVertex));
		CHECK(std::ranges::all_of(words, [](std::uint32_t word) { return word == kUnwritten; }));
	}
}


TEST_CASE("Deform: shapes morph a draw's vertices before its skin, as a CPU calculation does")
{
	const TestDevice device;
	if (!device.context)
	{
		MESSAGE("no Vulkan device, not run: " << device.why);
		return;
	}

	// The generated face as the build cooks it: 52 shapes, some sparse in its source and some dense,
	// their tangent deltas the cook's, and the forehead's wrinkle channel, a target with no deltas. Its
	// file's own deltas are found for each of the model's vertices by its rest position and tangent,
	// which the cook's vertices are unique by.
	const auto bytes = Core::ReadFile(
	    std::filesystem::path{JETTISON_COOKED_CONTENT_DIR} / "models/characters/face.glb");
	const auto file = Geometry::GltfFile::Parse(bytes, "face.glb");
	std::array<std::unique_ptr<Model>, 2> models;
	models[0] = Model::FromGltf(*file, 0, 0, "face.glb");
	REQUIRE(models[0]->m_targetCount == 53);
	const std::vector<Vertex> faceVertices = models[0]->Vertices();
	const fastgltf::Asset &asset = file->Asset();
	const fastgltf::Primitive &primitive = asset.meshes[0].primitives[0];
	const auto positions = Vec3s(asset, primitive.findAttribute("POSITION")->accessorIndex);
	std::vector<glm::vec4> tangents(positions.size());
	fastgltf::iterateAccessorWithIndex<glm::vec4>(
	    asset, asset.accessors[primitive.findAttribute("TANGENT")->accessorIndex],
	    [&](glm::vec4 value, std::size_t at) { tangents[at] = value; });
	std::map<std::array<float, 7>, std::size_t> byRest;
	for (std::size_t at = 0; at < positions.size(); ++at)
		byRest[{
		    positions[at].x, positions[at].y, positions[at].z, tangents[at].x, tangents[at].y,
		    tangents[at].z, tangents[at].w}] = at;
	REQUIRE(byRest.size() == positions.size());
	std::vector<std::vector<MorphDelta>> faceDeltas(faceVertices.size());
	std::vector<std::array<std::vector<glm::vec3>, 3>> fileDeltas;
	for (const auto &target : primitive.targets)
	{
		auto &read = fileDeltas.emplace_back();
		for (std::size_t kind = 0; kind < 3; ++kind)
		{
			const auto attribute = std::ranges::find(
			    target, std::array{"POSITION", "NORMAL", "TANGENT"}[kind], &fastgltf::Attribute::name);
			read[kind] = attribute == target.end()
			                 ? std::vector<glm::vec3>(positions.size(), glm::vec3{0.0f})
			                 : Vec3s(asset, attribute->accessorIndex);
		}
	}
	for (std::size_t vertex = 0; vertex < faceVertices.size(); ++vertex)
	{
		const Vertex &rest = faceVertices[vertex];
		const auto found = byRest.find(
		    {rest.pos.x, rest.pos.y, rest.pos.z, rest.tangent.x, rest.tangent.y, rest.tangent.z,
		     rest.tangent.w});
		REQUIRE(found != byRest.end());
		for (std::size_t target = 0; target < fileDeltas.size(); ++target)
			faceDeltas[vertex].push_back(
			    {static_cast<std::uint32_t>(target), fileDeltas[target][0][found->second],
			     fileDeltas[target][1][found->second], fileDeltas[target][2][found->second]});
	}

	// A model of 150 vertices skinned by nine joints, with three shapes made here: each vertex moved
	// by none of them, some or all.
	const Skin skin{150, 9};
	Values values{2};
	const std::vector<Vertex> skinVertices = SkinnedVertices(skin, values);
	std::vector<Model::MeshLevel> levels(1);
	levels[0].vertices = skinVertices;
	levels[0].texCoords.resize(skinVertices.size());
	levels[0].indices = {0, 1, 2};
	models[1] = Model::FromMeshes(std::move(levels), {1.0f, 1.0f, 1.0f}, "skinned");
	models[1]->m_skinJoints = skin.joints;
	MorphTargets shapes{3, {0}, {}};
	std::vector<std::vector<MorphDelta>> skinDeltas(skinVertices.size());
	for (std::size_t vertex = 0; vertex < skinVertices.size(); ++vertex)
	{
		for (std::uint32_t target = 0; target < shapes.targets; ++target)
			if (values.Below(2) == 0)
			{
				const auto next = [&]
				{
					return glm::vec3{
					    values.Next(-0.5f, 0.5f), values.Next(-0.5f, 0.5f), values.Next(-0.5f, 0.5f)};
				};
				skinDeltas[vertex].push_back({target, next(), next(), next()});
				shapes.deltas.push_back(skinDeltas[vertex].back());
			}
		shapes.first.push_back(static_cast<std::uint32_t>(shapes.deltas.size()));
	}
	models[1]->SetMorphTargets(std::move(shapes));
	for (std::size_t index = 0; index < models.size(); ++index)
		models[index]->Upload(*device.context, "deform-morph-test-" + std::to_string(index));
	const Cleanup cleanup{[&]
	                      {
		                      for (const std::unique_ptr<Model> &pModel : models)
			                      ReleaseModel(*device.context, *pModel);
	                      }};

	// Uploaded, the face holds its coarsest level alone; every level loaded, a draw deforms them all.
	Buffer coarsest[3];
	models[0]->LoadLevels(
	    *device.context, static_cast<std::uint32_t>(models[0]->LevelBytes().size()), coarsest[0],
	    coarsest[1], coarsest[2]);
	for (Buffer &buffer : coarsest)
		device.context->DestroyBuffer(buffer);
	REQUIRE(models[0]->DrawnVertices(0) == faceVertices.size());

	// The face morphed alone, its weights below 0 and past 1, every third of them 0 so its deltas are
	// not read; the skinned model morphed by two of its shapes, then posed; and the face again, its
	// pose of no weight, at rest.
	std::array<Animation::MeshPose, 3> poses;
	std::uint32_t faceWeighed = 0;
	for (std::size_t target = 0; target < models[0]->m_targetCount; ++target)
	{
		poses[0].weights.push_back(target % 3 == 1 ? 0.0f : values.Next(-0.5f, 1.5f));
		faceWeighed += poses[0].weights.back() != 0.0f ? 1 : 0;
	}
	poses[1].jointMatrices = Pose(skin.joints, values);
	poses[1].weights = {values.Next(-1.0f, 2.0f), 0.0f, values.Next(-1.0f, 2.0f)};
	poses[2].weights.assign(models[0]->m_targetCount, 0.0f);
	std::vector<SceneDrawCommand> draws(3);
	for (std::size_t index = 0; index < draws.size(); ++index)
	{
		draws[index].model = models[index == 1 ? 1 : 0].get();
		draws[index].pose = &poses[index];
		draws[index].morphed = true;
	}
	std::vector<DeformRange> ranges;
	std::vector<glm::mat4> palette{glm::mat4{1.0f}};
	std::vector<std::uint32_t> lods(draws.size(), 0);
	const std::uint32_t vertices = PlanDeforms(draws, lods, kMaxDeformedVertices, ranges, palette);
	REQUIRE(vertices == faceVertices.size() + skin.vertices);
	CHECK_FALSE(ranges[0].skinned);
	CHECK(ranges[0].weighed == faceWeighed);
	CHECK(ranges[0].firstWeight == kWeightsPerPaletteMatrix);
	// Each weighed shape its target and its weight, eight to a matrix.
	const std::uint32_t faceMatrices =
	    ((faceWeighed * 2) + kWeightsPerPaletteMatrix - 1) / kWeightsPerPaletteMatrix;
	CHECK(std::bit_cast<std::uint32_t>(palette[1][0][2]) == 2);
	CHECK(palette[1][0][3] == poses[0].weights[2]);
	CHECK(ranges[1].skinned);
	CHECK(ranges[1].weighed == 2);
	CHECK(ranges[1].firstJoint == 1 + faceMatrices);
	CHECK(ranges[1].firstWeight == (1 + faceMatrices + skin.joints) * kWeightsPerPaletteMatrix);
	CHECK(ranges[2].vertices == 0);
	CHECK(palette.size() == 1 + faceMatrices + skin.joints + 1);

	const std::vector<GpuDeformedVertex> written = RunDeform(device, ranges, palette, vertices);
	std::uint32_t wrong = 0;
	std::uint32_t moved = 0;
	std::string first;
	const auto check = [&](std::size_t drawIndex, std::uint32_t vertex, const GpuDeformedVertex &want,
	                       const Vertex &rest)
	{
		const GpuDeformedVertex &got = written[ranges[drawIndex].firstVertex + vertex];
		if (!Near(got.position, want.position) || !Near(got.normal, want.normal) ||
		    !Near(glm::vec3{got.tangent}, glm::vec3{want.tangent}) || got.tangent.w != want.tangent.w)
		{
			if (wrong++ == 0)
				first = "draw " + std::to_string(drawIndex) + " vertex " + std::to_string(vertex);
		}
		if (drawIndex == 0 && !Near(got.position, rest.pos))
			++moved;
	};
	for (std::uint32_t vertex = 0; vertex < ranges[0].vertices; ++vertex)
	{
		const Vertex want = Morphed(faceVertices[vertex], faceDeltas[vertex], poses[0].weights);
		check(0, vertex, {want.pos, want.normal, want.tangent}, faceVertices[vertex]);
	}
	for (std::uint32_t vertex = 0; vertex < ranges[1].vertices; ++vertex)
		check(
		    1, vertex,
		    Reference(
		        Morphed(skinVertices[vertex], skinDeltas[vertex], poses[1].weights), palette,
		        ranges[1].firstJoint),
		    Morphed(skinVertices[vertex], {}, {}));
	INFO("the first mismatch: " << first);
	CHECK(wrong == 0);

	// The shapes moved the face, which was not posed.
	CHECK(moved > 0);
	for (std::uint32_t pad = 0; pad < kPaddingVertices; ++pad)
	{
		std::array<std::uint32_t, sizeof(GpuDeformedVertex) / sizeof(std::uint32_t)> words{};
		std::memcpy(words.data(), &written[vertices + pad], sizeof(GpuDeformedVertex));
		CHECK(std::ranges::all_of(words, [](std::uint32_t word) { return word == kUnwritten; }));
	}
}


TEST_CASE("Deform: a morphed draw's bounds hold its vertices at any weight, below 0 and past 1")
{
	const auto file = Geometry::GltfFile::Parse(
	    Core::ReadFile(
	        std::filesystem::path{JETTISON_COOKED_CONTENT_DIR} / "models/characters/face.glb"),
	    "face.glb");
	const auto model = Model::FromGltf(*file, 0, 0, "face.glb");
	const std::vector<Vertex> &rest = model->Vertices();
	const fastgltf::Asset &asset = file->Asset();
	const fastgltf::Primitive &primitive = asset.meshes[0].primitives[0];
	const auto positions = Vec3s(asset, primitive.findAttribute("POSITION")->accessorIndex);
	std::vector<std::vector<glm::vec3>> deltas;
	deltas.reserve(primitive.targets.size());
	for (const auto &target : primitive.targets)
		deltas.push_back(Vec3s(
		    asset, std::ranges::find(target, "POSITION", &fastgltf::Attribute::name)->accessorIndex));
	CHECK(MorphedRadius(*model, {}) == model->m_bounds.radius);
	Values values{3};
	for (const auto &[low, high] :
	     {std::pair{-2.0f, -0.5f}, std::pair{1.0f, 3.0f}, std::pair{-3.0f, 3.0f}})
	{
		std::vector<float> weights;
		weights.reserve(deltas.size());
		for (std::size_t target = 0; target < deltas.size(); ++target)
			weights.push_back(values.Next(low, high));
		const float radius = MorphedRadius(*model, weights);
		CHECK(radius > model->m_bounds.radius);
		float furthest = 0.0f;
		for (std::size_t vertex = 0; vertex < positions.size(); ++vertex)
		{
			glm::vec3 morphed = positions[vertex];
			for (std::size_t target = 0; target < deltas.size(); ++target)
				morphed += weights[target] * deltas[target][vertex];
			furthest = std::max(furthest, glm::length(morphed - model->m_bounds.center));
		}
		CHECK(furthest <= radius);
		CHECK(rest.size() >= positions.size());
	}
}


TEST_CASE("Deform: a joint that stretches a face keeps its normal square to the posed face")
{
	const TestDevice device;
	if (!device.context)
	{
		MESSAGE("no Vulkan device, not run: " << device.why);
		return;
	}

	// An oblique triangle wholly on one joint, which doubles X: its tangent along an edge, its normal
	// the face's.
	const std::array<glm::vec3, 3> corners{{{0, 0, 0}, {1, 1, 0}, {0, 0, 1}}};
	std::vector<Vertex> source(corners.size());
	for (std::size_t corner = 0; corner < corners.size(); ++corner)
	{
		source[corner].pos = corners[corner];
		source[corner].normal = glm::normalize(glm::vec3{1, -1, 0});
		source[corner].tangent = {glm::normalize(glm::vec3{1, 1, 0}), 1.0f};
		source[corner].weights = {1, 0, 0, 0};
	}
	std::vector<Model::MeshLevel> levels(1);
	levels[0].vertices = source;
	levels[0].texCoords.resize(source.size());
	levels[0].indices = {0, 1, 2};
	const std::unique_ptr<Model> model =
	    Model::FromMeshes(std::move(levels), {1.0f, 1.0f, 1.0f}, "stretched");
	model->m_skinJoints = 1;
	model->Upload(*device.context, "deform-stretched");
	const Cleanup cleanup{[&] { ReleaseModel(*device.context, *model); }};
	Animation::MeshPose pose;
	pose.jointMatrices = {glm::scale(glm::mat4{1.0f}, {2.0f, 1.0f, 1.0f})};
	std::vector<SceneDrawCommand> draws(1);
	draws[0].model = model.get();
	draws[0].pose = &pose;
	std::vector<DeformRange> ranges;
	std::vector<glm::mat4> palette{glm::mat4{1.0f}};
	std::vector<std::uint32_t> lods(draws.size(), 0);
	const std::uint32_t vertices = PlanDeforms(draws, lods, kMaxDeformedVertices, ranges, palette);
	REQUIRE(vertices == 3);
	const std::vector<GpuDeformedVertex> written = RunDeform(device, ranges, palette, vertices);

	// The posed face's normal, from its posed edges.
	const glm::vec3 face = glm::normalize(
	    glm::cross(
	        written[ranges[0].firstVertex + 1].position - written[ranges[0].firstVertex].position,
	        written[ranges[0].firstVertex + 2].position - written[ranges[0].firstVertex].position));
	for (std::uint32_t vertex = 0; vertex < vertices; ++vertex)
	{
		const GpuDeformedVertex &got = written[ranges[0].firstVertex + vertex];
		CHECK(glm::dot(glm::normalize(got.normal), face) == doctest::Approx(1.0f).epsilon(1e-5));
		CHECK(glm::dot(got.normal, glm::vec3{got.tangent}) == doctest::Approx(0.0f).epsilon(1e-5));
	}
}
