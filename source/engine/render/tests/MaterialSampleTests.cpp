#include <doctest/doctest.h>

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <vector>

#include <glm/glm.hpp>

#include <jettison/core/File.h>
#include <jettison/render/Texture.h>

#include "DeviceFixture.h"
#include "vulkan/TextureUpload.h"

using namespace Jettison;
using namespace Jettison::Render;

namespace
{
// The probe texture: 16 texels a side, so five levels, each one colour of its own, a level a channel
// and the last none, so a sample's weight on each level reads back from its channels.
constexpr std::uint32_t kProbeSize = 16;
constexpr std::array<std::array<std::uint8_t, 4>, 5> kLevelColours{{
    {255, 0, 0, 0},
    {0, 255, 0, 0},
    {0, 0, 255, 0},
    {0, 0, 0, 255},
    {0, 0, 0, 0},
}};

// What a probe asks for: its derivatives in texels along x and along y, and the level its slot's word
// holds it no finer than (0 for none); and what it should read, by level.
struct Probe
{
	glm::vec2 texelsDx;
	glm::vec2 texelsDy;
	float minLod;
	glm::vec4 weights;
};


TextureData LevelColours()
{
	TextureData data;
	data.format = TextureFormat::Rgba8Unorm;
	data.width = kProbeSize;
	data.height = kProbeSize;
	for (std::uint32_t level = 0, size = kProbeSize; level < kLevelColours.size(); ++level, size /= 2)
	{
		const std::size_t offset = data.bytes.size();
		for (std::uint32_t texel = 0; texel < size * size; ++texel)
			for (const std::uint8_t channel : kLevelColours.at(level))
				data.bytes.push_back(std::byte{channel});
		data.levels.push_back({size, size, offset, data.bytes.size() - offset});
	}
	return data;
}


std::vector<std::byte> ReadProbeShader()
{
	return Core::ReadFile(
	    std::filesystem::path{JETTISON_RENDER_TEST_SHADER_DIR} / "material_sample.comp.spv");
}


// Samples the level colours through material.glsl's MaterialTextureGrad (material_sample.comp), a
// probe a slot, with the material sampler's filtering at a hardware device's anisotropy. Staged, they
// are copied in by the command buffer that samples them (TextureStaging).
std::vector<glm::vec4> Sample(DeviceContext &context, const std::vector<Probe> &probes, bool staged)
{
	const VkDevice device = context.GetLogicalDevice();
	Image image;
	Owned<VkImageView> view;
	constexpr std::uint32_t kFramesInFlight = 2;
	TextureStaging staging{context, kFramesInFlight};
	if (staged)
	{
		// One before it that is let go, whose copy is not recorded.
		Image gone;
		Owned<VkImageView> goneView;
		staging.Stage(LevelColours(), "let-go", gone, goneView);
		staging.Stage(LevelColours(), "level-colours", image, view);
		staging.Drop(gone.handle);
	}
	else
		UploadTexture(context, LevelColours(), "level-colours", image, view);

	VkSamplerCreateInfo samplerInfo{};
	samplerInfo.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
	samplerInfo.magFilter = VK_FILTER_LINEAR;
	samplerInfo.minFilter = VK_FILTER_LINEAR;
	samplerInfo.mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR;
	samplerInfo.anisotropyEnable = VK_TRUE;
	samplerInfo.maxAnisotropy = kMaterialAnisotropy;
	samplerInfo.maxLod = VK_LOD_CLAMP_NONE;
	VkSampler madeSampler = VK_NULL_HANDLE;
	REQUIRE(vkCreateSampler(device, &samplerInfo, nullptr, &madeSampler) == VK_SUCCESS);
	const Owned<VkSampler> sampler{device, madeSampler};

	// Set 0: the derivatives, the samples, and the material block's slot words at binding 3, as
	// material_block.glsl declares it; set 1: the texture table of one element and the sampler.
	const auto binding = [](std::uint32_t index, VkDescriptorType type)
	{ return VkDescriptorSetLayoutBinding{index, type, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr}; };
	const std::array<VkDescriptorSetLayoutBinding, 3> buffersBindings{{
	    binding(0, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER),
	    binding(1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER),
	    binding(3, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER),
	}};
	const std::array<VkDescriptorSetLayoutBinding, 2> textureBindings{{
	    binding(0, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE),
	    binding(1, VK_DESCRIPTOR_TYPE_SAMPLER),
	}};
	std::array<VkDescriptorSetLayout, 2> layouts{};
	std::array<Owned<VkDescriptorSetLayout>, 2> layoutsOwned;
	for (std::size_t set = 0; set < layouts.size(); ++set)
	{
		VkDescriptorSetLayoutCreateInfo layoutInfo{};
		layoutInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
		layoutInfo.bindingCount = set == 0 ? buffersBindings.size() : textureBindings.size();
		layoutInfo.pBindings = set == 0 ? buffersBindings.data() : textureBindings.data();
		REQUIRE(
		    vkCreateDescriptorSetLayout(device, &layoutInfo, nullptr, &layouts.at(set)) == VK_SUCCESS);
		layoutsOwned.at(set) = {device, layouts.at(set)};
	}

	// draw.glsl's push constants: the material's offset, 0, and what the probe does not read.
	constexpr std::uint32_t kDrawPushConstantBytes = 16;
	const VkPushConstantRange pushRange{VK_SHADER_STAGE_COMPUTE_BIT, 0, kDrawPushConstantBytes};
	VkPipelineLayoutCreateInfo pipelineLayoutInfo{};
	pipelineLayoutInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
	pipelineLayoutInfo.setLayoutCount = layouts.size();
	pipelineLayoutInfo.pSetLayouts = layouts.data();
	pipelineLayoutInfo.pushConstantRangeCount = 1;
	pipelineLayoutInfo.pPushConstantRanges = &pushRange;
	VkPipelineLayout madeLayout = VK_NULL_HANDLE;
	REQUIRE(vkCreatePipelineLayout(device, &pipelineLayoutInfo, nullptr, &madeLayout) == VK_SUCCESS);
	const Owned<VkPipelineLayout> pipelineLayout{device, madeLayout};

	const std::vector<std::byte> code = ReadProbeShader();
	const Owned<VkShaderModule> module = context.CreateShaderModule(code, "material_sample.comp");
	VkComputePipelineCreateInfo pipelineInfo{};
	pipelineInfo.sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO;
	pipelineInfo.stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
	pipelineInfo.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
	pipelineInfo.stage.module = module;
	pipelineInfo.stage.pName = "main";
	pipelineInfo.layout = pipelineLayout;
	VkPipeline madePipeline = VK_NULL_HANDLE;
	REQUIRE(
	    vkCreateComputePipelines(device, VK_NULL_HANDLE, 1, &pipelineInfo, nullptr, &madePipeline) ==
	    VK_SUCCESS);
	const Owned<VkPipeline> pipeline{device, madePipeline};

	// Each slot's word: the texture's element, 0, and above it the clamp in 256ths of a level
	// (MaterialCache::SlotWord); the block's slots take eight uvec4s.
	constexpr std::uint32_t kLodShift = 16;
	constexpr float kLodSteps = 256.0f;
	constexpr std::size_t kSlotWords = 32;
	std::vector<std::uint32_t> words(kSlotWords, 0);
	std::vector<glm::vec4> derivatives;
	for (std::size_t slot = 0; slot < probes.size(); ++slot)
	{
		const Probe &probe = probes[slot];
		words.at(slot) = static_cast<std::uint32_t>(probe.minLod * kLodSteps) << kLodShift;
		derivatives.emplace_back(
		    probe.texelsDx / float(kProbeSize), probe.texelsDy / float(kProbeSize));
	}
	const VkDeviceSize sampleBytes = probes.size() * sizeof(glm::vec4);
	Buffer derivativeBuffer = context.CreateBuffer(
	    derivatives.size() * sizeof(glm::vec4), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, MemoryUse::Upload,
	    "probe-derivatives");
	context.WriteBuffer(derivativeBuffer, derivatives.data(), derivatives.size() * sizeof(glm::vec4));
	Buffer wordBuffer = context.CreateBuffer(
	    words.size() * sizeof(std::uint32_t), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, MemoryUse::Upload,
	    "probe-material");
	context.WriteBuffer(wordBuffer, words.data(), words.size() * sizeof(std::uint32_t));
	Buffer sampleBuffer = context.CreateBuffer(
	    sampleBytes, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, MemoryUse::Readback, "probe-samples");

	const std::array<VkDescriptorPoolSize, 3> poolSizes{{
	    {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 3},
	    {VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 1},
	    {VK_DESCRIPTOR_TYPE_SAMPLER, 1},
	}};
	VkDescriptorPoolCreateInfo poolInfo{};
	poolInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
	poolInfo.maxSets = layouts.size();
	poolInfo.poolSizeCount = poolSizes.size();
	poolInfo.pPoolSizes = poolSizes.data();
	VkDescriptorPool madePool = VK_NULL_HANDLE;
	REQUIRE(vkCreateDescriptorPool(device, &poolInfo, nullptr, &madePool) == VK_SUCCESS);
	const Owned<VkDescriptorPool> pool{device, madePool};
	VkDescriptorSetAllocateInfo allocInfo{};
	allocInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
	allocInfo.descriptorPool = pool;
	allocInfo.descriptorSetCount = layouts.size();
	allocInfo.pSetLayouts = layouts.data();
	std::array<VkDescriptorSet, 2> sets{};
	REQUIRE(vkAllocateDescriptorSets(device, &allocInfo, sets.data()) == VK_SUCCESS);

	const std::array<VkDescriptorBufferInfo, 3> bufferInfos{{
	    {derivativeBuffer.handle, 0, VK_WHOLE_SIZE},
	    {sampleBuffer.handle, 0, VK_WHOLE_SIZE},
	    {wordBuffer.handle, 0, VK_WHOLE_SIZE},
	}};
	const VkDescriptorImageInfo imageInfo{
	    VK_NULL_HANDLE, view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
	const VkDescriptorImageInfo samplerDescriptor{sampler, VK_NULL_HANDLE, VK_IMAGE_LAYOUT_UNDEFINED};
	std::array<VkWriteDescriptorSet, 5> writes{};
	for (std::size_t index = 0; index < writes.size(); ++index)
	{
		VkWriteDescriptorSet &write = writes.at(index);
		write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
		write.descriptorCount = 1;
		if (index < bufferInfos.size())
		{
			write.dstSet = sets[0];
			write.dstBinding = buffersBindings.at(index).binding;
			write.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
			write.pBufferInfo = &bufferInfos.at(index);
		}
		else
		{
			const std::size_t texture = index - bufferInfos.size();
			write.dstSet = sets[1];
			write.dstBinding = textureBindings.at(texture).binding;
			write.descriptorType = textureBindings.at(texture).descriptorType;
			write.pImageInfo = texture == 0 ? &imageInfo : &samplerDescriptor;
		}
	}
	vkUpdateDescriptorSets(device, writes.size(), writes.data(), 0, nullptr);

	Owned<VkCommandBuffer> commands = context.BeginSingleTimeCommands();
	staging.Record(commands);
	vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_COMPUTE, pipeline);
	vkCmdBindDescriptorSets(
	    commands, VK_PIPELINE_BIND_POINT_COMPUTE, pipelineLayout, 0, sets.size(), sets.data(), 0,
	    nullptr);
	const std::array<std::byte, kDrawPushConstantBytes> push{};
	vkCmdPushConstants(
	    commands, pipelineLayout, VK_SHADER_STAGE_COMPUTE_BIT, 0, push.size(), push.data());
	vkCmdDispatch(commands, static_cast<std::uint32_t>(probes.size()), 1, 1);
	VkMemoryBarrier toHost{};
	toHost.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
	toHost.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
	toHost.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
	vkCmdPipelineBarrier(
	    commands, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &toHost, 0,
	    nullptr, 0, nullptr);
	context.EndSingleTimeCommands(std::move(commands));

	std::vector<glm::vec4> samples(probes.size());
	context.ReadBuffer(sampleBuffer, samples.data(), sampleBytes);
	return samples;
}
} // namespace


TEST_CASE(
    "Material sample: a fading texture is sampled no finer than its clamp, the device's level "
    "clamped")
{
	const TestDevice device;
	if (!device.context)
	{
		MESSAGE("no Vulkan device, not run: " << device.why);
		return;
	}

	// A texel a pixel samples level 0 with no clamp, and from a fractional clamp the two levels either
	// side of it, by its fraction. A footprint of 8 texels by 3, which a device filtering at 16x may
	// take as three taps of 8 texels or as 8 / 3 of 3, samples level 1.4 to 1.6 alone: clamped at 2
	// it reads level 2 and nothing finer, as the cross-review's counterexample asks (2026-12-03, F7).
	// One coarser than its clamp keeps its own level, and one of no footprint at all takes the clamp's.
	const std::vector<Probe> probes{
	    {{1.0f, 0.0f}, {0.0f, 1.0f}, 0.0f, {1.0f, 0.0f, 0.0f, 0.0f}},
	    {{1.0f, 0.0f}, {0.0f, 1.0f}, 1.25f, {0.0f, 0.75f, 0.25f, 0.0f}},
	    {{1.0f, 0.0f}, {0.0f, 1.0f}, 2.5f, {0.0f, 0.0f, 0.5f, 0.5f}},
	    {{8.0f, 0.0f}, {0.0f, 3.0f}, 2.0f, {0.0f, 0.0f, 1.0f, 0.0f}},
	    {{8.0f, 0.0f}, {0.0f, 8.0f}, 1.5f, {0.0f, 0.0f, 0.0f, 1.0f}},
	    {{0.0f, 0.0f}, {0.0f, 0.0f}, 1.5f, {0.0f, 0.5f, 0.5f, 0.0f}},
	};
	bool staged = false;
	SUBCASE("uploaded and waited for")
	{
	}
	SUBCASE("staged")
	{
		staged = true;
	}
	const std::vector<glm::vec4> samples = Sample(*device.context, probes, staged);

	// A filtered weight is exact to a few 256ths on lavapipe, whose blends are 8-bit.
	constexpr float kWeightTolerance = 0.02f;
	for (std::size_t probe = 0; probe < probes.size(); ++probe)
	{
		CAPTURE(probe);
		for (glm::length_t level = 0; level < 4; ++level)
		{
			CAPTURE(level);
			CHECK(std::abs(samples[probe][level] - probes[probe].weights[level]) <= kWeightTolerance);
		}
	}
}
