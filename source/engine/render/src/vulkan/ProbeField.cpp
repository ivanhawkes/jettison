#include "vulkan/ProbeField.h"

#include <algorithm>
#include <array>
#include <numeric>
#include <stdexcept>
#include <string>
#include <utility>

#include <jettison/core/Log.h>
#include <jettison/math/Integer.h>
#include <jettison/render/RayTracing.h>
#include <jettison/scene/Components.h>

#include "RenderLog.h"
#include "vulkan/PassBarriers.h"

namespace Jettison::Render
{
// The shaders' own source, as C++.
namespace Glsl
{
using namespace glm;
#include "probe.glsl"
} // namespace Glsl

static_assert(Glsl::kProbeAskedLayer + 1 == ProbeFill::kLightLayers);
static_assert(Glsl::kProbeMeanLayer + 1 == ProbeFill::kDistanceLayers);
static_assert(Glsl::kProbeFillsMoving == static_cast<std::uint32_t>(ProbeTask::FillMoving));
static_assert(Glsl::kProbeFills == static_cast<std::uint32_t>(ProbeTask::Fill));
static_assert(Glsl::kProbeFillsLast == static_cast<std::uint32_t>(ProbeTask::FillLast));
static_assert(Glsl::kProbeFollows == static_cast<std::uint32_t>(ProbeTask::Follow));
static_assert(Glsl::kProbeAsksBeside == static_cast<std::uint32_t>(ProbeTask::AskBeside));
static_assert(Glsl::kProbeAsksAnew == static_cast<std::uint32_t>(ProbeTask::AskAnew));

namespace
{
// The one of four half floats every device can store to and filter: a distance's two are of no use.
constexpr VkFormat kFormat = VK_FORMAT_R16G16B16A16_SFLOAT;
constexpr VkDeviceSize kTexelBytes = 8;

constexpr std::uint32_t kLightTile = Glsl::kProbeLightSide + 2 * Glsl::kProbeEdge;
constexpr std::uint32_t kDistanceTile = Glsl::kProbeDistanceSide + 2 * Glsl::kProbeEdge;

// The most probes between the two programs at once: a frame's of a filling, or a round's of the kept.
constexpr std::uint32_t kMostAsked = ProbeFill::kProbesAFrame;
static_assert(std::ranges::all_of(
    kProbeUpdatesNames, [](const auto &level) { return UpkeepOf(level.second).probes <= kMostAsked; }));

// probe_fill.comp's ProbesAsked.
constexpr std::uint32_t kAskedBinding = 2;

constexpr VkImageSubresourceRange kEveryLayer{
    VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, VK_REMAINING_ARRAY_LAYERS};

// Where the probes are read: as the environment is, and by what fills them.
constexpr VkPipelineStageFlags2 kReadBy = VK_PIPELINE_STAGE_2_VERTEX_SHADER_BIT |
                                          VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT |
                                          VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT;


void Order(
    VkCommandBuffer commandBuffer, VkPipelineStageFlags2 from, VkAccessFlags2 wrote,
    VkPipelineStageFlags2 to, VkAccessFlags2 takes)
{
	VkMemoryBarrier2 barrier{};
	barrier.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER_2;
	barrier.srcStageMask = from;
	barrier.srcAccessMask = wrote;
	barrier.dstStageMask = to;
	barrier.dstAccessMask = takes;
	VkDependencyInfo dependency{};
	dependency.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO;
	dependency.memoryBarrierCount = 1;
	dependency.pMemoryBarriers = &barrier;
	vkCmdPipelineBarrier2(commandBuffer, &dependency);
}


std::uint32_t Count(const std::vector<ProbeVolume> &volumes)
{
	return std::accumulate(
	    volumes.begin(), volumes.end(), std::uint32_t{0},
	    [](std::uint32_t sum, const ProbeVolume &volume) { return sum + volume.Probes(); });
}


// As they stand now: one moves with what it is of.
std::vector<ProbeVolume> StandingNow(
    const std::vector<ProbeVolume> &volumes, const std::vector<ProbeVolume> &placed)
{
	std::vector<ProbeVolume> now;
	for (const ProbeVolume &volume : volumes)
		for (const ProbeVolume &stands : placed)
			if (stands.HasProbesOf(volume))
				now.push_back(stands);
	return now;
}
} // namespace


ProbeField::ProbeField(std::shared_ptr<DeviceContext> pDeviceContext, std::uint32_t framesInFlight)
    : m_pDeviceContext{std::move(pDeviceContext)}
{
	VkSamplerCreateInfo info{};
	info.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
	info.magFilter = VK_FILTER_LINEAR;
	info.minFilter = VK_FILTER_LINEAR;
	info.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
	info.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
	info.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
	info.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
	const VkDevice device = m_pDeviceContext->GetLogicalDevice();
	VkSampler sampler = VK_NULL_HANDLE;
	if (vkCreateSampler(device, &info, nullptr, &sampler) != VK_SUCCESS)
		throw std::runtime_error("failed to create the probes' sampler");
	m_sampler = {device, sampler};
	m_pDeviceContext->SetDebugName(m_sampler, "probe-sampler");
	for (std::uint32_t slot = 0; slot < framesInFlight; ++slot)
		m_volumes.push_back(m_pDeviceContext->CreateBuffer(
		    VkDeviceSize{2 * kMostProbeVolumes} * sizeof(GpuProbeVolume),
		    VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, MemoryUse::Upload,
		    "probe-volumes-" + std::to_string(slot)));
	Make(0);
}


void ProbeField::AskFill(
    PipelineCache &pipelines, VkDescriptorSetLayout frame, VkDescriptorSetLayout textures,
    VkDescriptorSetLayout rays, bool oneStep)
{
	const VkDevice device = m_pDeviceContext->GetLogicalDevice();
	constexpr std::array<VkDescriptorSetLayoutBinding, 3> kBindings{{
	    {0, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr},
	    {1, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr},
	    {kAskedBinding, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr},
	}};
	VkDescriptorSetLayoutCreateInfo setInfo{};
	setInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
	setInfo.bindingCount = static_cast<std::uint32_t>(kBindings.size());
	setInfo.pBindings = kBindings.data();
	VkDescriptorSetLayout setLayout = VK_NULL_HANDLE;
	if (vkCreateDescriptorSetLayout(device, &setInfo, nullptr, &setLayout) != VK_SUCCESS)
		throw std::runtime_error("failed to create the probes' descriptor set layout");
	m_setLayout = {device, setLayout};
	m_pDeviceContext->SetDebugName(m_setLayout, "probe-set-layout");

	constexpr std::array<VkDescriptorPoolSize, 2> kSizes{{
	    {VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 2},
	    {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1},
	}};
	VkDescriptorPoolCreateInfo poolInfo{};
	poolInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
	poolInfo.maxSets = 1;
	poolInfo.poolSizeCount = static_cast<std::uint32_t>(kSizes.size());
	poolInfo.pPoolSizes = kSizes.data();
	VkDescriptorPool pool = VK_NULL_HANDLE;
	if (vkCreateDescriptorPool(device, &poolInfo, nullptr, &pool) != VK_SUCCESS)
		throw std::runtime_error("failed to create the probes' descriptor pool");
	m_pool = {device, pool};
	m_pDeviceContext->SetDebugName(m_pool, "probe-descriptor-pool");
	VkDescriptorSetAllocateInfo allocate{};
	allocate.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
	allocate.descriptorPool = m_pool;
	allocate.descriptorSetCount = 1;
	allocate.pSetLayouts = m_setLayout.Address();
	if (vkAllocateDescriptorSets(device, &allocate, &m_set) != VK_SUCCESS)
		throw std::runtime_error("failed to allocate the probes' descriptor set");
	m_pDeviceContext->SetDebugName(m_set, "probe-set");
	WriteSet();

	// Named whichever way they are filled, so the set is whole.
	m_brought = m_pDeviceContext->CreateBuffer(
	    VkDeviceSize{oneStep ? 1 : kMostAsked} * Glsl::kProbeRays * sizeof(glm::vec4),
	    VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, MemoryUse::Device, "probe-rays-asked");
	const VkDescriptorBufferInfo asked{m_brought.handle, 0, m_brought.size};
	VkWriteDescriptorSet write{};
	write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
	write.dstSet = m_set;
	write.dstBinding = kAskedBinding;
	write.descriptorCount = 1;
	write.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
	write.pBufferInfo = &asked;
	vkUpdateDescriptorSets(device, 1, &write, 0, nullptr);

	const std::array<VkDescriptorSetLayout, 4> sets{frame, textures, rays, m_setLayout};
	const VkPushConstantRange range{VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(ProbeFillPush)};
	VkPipelineLayoutCreateInfo layoutInfo{};
	layoutInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
	layoutInfo.setLayoutCount = static_cast<std::uint32_t>(sets.size());
	layoutInfo.pSetLayouts = sets.data();
	layoutInfo.pushConstantRangeCount = 1;
	layoutInfo.pPushConstantRanges = &range;
	VkPipelineLayout layout = VK_NULL_HANDLE;
	if (vkCreatePipelineLayout(device, &layoutInfo, nullptr, &layout) != VK_SUCCESS)
		throw std::runtime_error("failed to create the probes' pipeline layout");
	m_layout = {device, layout};
	m_pDeviceContext->SetDebugName(m_layout, "probe-pipeline-layout");
	m_pipeline = pipelines.AskCompute(oneStep ? "probe_fill" : "probe_ask", m_layout);
	if (!oneStep)
		m_gather = pipelines.AskCompute("probe_gather", m_layout);
}


void ProbeField::Make(std::uint32_t probes)
{
	m_rows = Math::DivideUp(std::max(probes, 1u), static_cast<std::uint32_t>(Glsl::kProbesARow));
	const auto atlas = [this](std::uint32_t tile, std::uint32_t layers, const std::string &name)
	{
		Atlas made;
		made.image = m_pDeviceContext->CreateArrayImage(
		    static_cast<std::uint32_t>(Glsl::kProbesARow) * tile, m_rows * tile, layers, kFormat,
		    VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT |
		        VK_IMAGE_USAGE_TRANSFER_DST_BIT,
		    name);
		made.view = m_pDeviceContext->CreateImageView(
		    made.image.handle, kFormat, VK_IMAGE_VIEW_TYPE_2D_ARRAY, kEveryLayer);
		m_pDeviceContext->SetDebugName(made.view, name + "-view");
		return made;
	};
	m_light = atlas(kLightTile, ProbeFill::kLightLayers, "probe-light");
	m_distances = atlas(kDistanceTile, ProbeFill::kDistanceLayers, "probe-distances");
	m_new = true;
	if (m_set != VK_NULL_HANDLE)
		WriteSet();
}


void ProbeField::WriteSet() const
{
	const std::array<VkDescriptorImageInfo, 2> images{Light(), Distances()};
	std::array<VkWriteDescriptorSet, 2> writes{};
	for (std::uint32_t binding = 0; binding < writes.size(); ++binding)
	{
		writes.at(binding).sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
		writes.at(binding).dstSet = m_set;
		writes.at(binding).dstBinding = binding;
		writes.at(binding).descriptorCount = 1;
		writes.at(binding).descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
		writes.at(binding).pImageInfo = &images.at(binding);
	}
	vkUpdateDescriptorSets(
	    m_pDeviceContext->GetLogicalDevice(), static_cast<std::uint32_t>(writes.size()), writes.data(),
	    0, nullptr);
}


bool ProbeField::Place(const entt::registry &registry, const glm::dvec3 &camera, std::uint64_t scene)
{
	std::uint32_t leftOut = 0;
	m_placed = PlaceProbes(registry, leftOut);
	if (leftOut > m_leftOut)
		Core::Log(
		    Core::Severity::Warning, kRender,
		    "{} of the scene's probe volumes are left out: there are {} volumes and {} probes at the "
		    "most",
		    leftOut, kMostProbeVolumes, kMostProbes);
	m_leftOut = leftOut;

	const bool again = std::exchange(m_asked, false);
	const bool another = m_scene != scene;
	m_scene = scene;
	if (another)
	{
		m_shown.clear();
		m_coming.clear();
		m_fill.Stop();
	}
	const std::uint32_t rows =
	    Math::DivideUp(std::max(Count(m_placed), 1u), static_cast<std::uint32_t>(Glsl::kProbesARow));
	const bool made = rows != m_rows;
	if (made)
	{
		if (m_pDeviceContext->WaitIdle() != VK_SUCCESS)
			throw std::runtime_error("failed to wait for the device before its probes are made again");
		Make(Count(m_placed));
		m_shown.clear();
		m_coming.clear();
		m_fill.Stop();
	}

	m_shown = StandingNow(m_shown, m_placed);
	m_near.clear();
	std::ranges::copy_if(
	    m_placed, std::back_inserter(m_near),
	    [&](const ProbeVolume &volume) { return volume.Distance(camera) < kRayTracingRange; });
	const std::vector<ProbeVolume> &held = m_fill.Filling() ? m_coming : m_shown;
	const bool lacks = StandingNow(held, m_near).size() != m_near.size();
	if (!m_near.empty() && (again || lacks))
	{
		m_coming = m_near;
		m_fill.Begin();
		m_frames = 0;
	}
	m_coming = StandingNow(m_coming, m_placed);
	if (m_coming.empty())
		m_fill.Stop();
	m_keep.Take(m_shown);
	return made;
}


bool ProbeField::Settled(const entt::registry &registry, std::uint64_t scene) const
{
	return registry.view<const Scene::ProbeVolumeComponent>().empty() ||
	       (m_scene == scene && !m_fill.Filling());
}


glm::uvec2 ProbeField::Write(
    std::uint32_t slot, const glm::dvec3 &camera, bool fills, const ProbeUpkeep &upkeep)
{
	m_part.reset();
	m_rounds.clear();
	std::vector<GpuProbeVolume> volumes;
	const auto list = [&](const std::vector<ProbeVolume> &listed)
	{
		for (const ProbeVolume &volume : listed)
			volumes.push_back(PackProbes(volume, camera));
	};
	if (fills && Made())
	{
		const std::uint32_t probes = Count(m_coming);
		m_part = m_fill.Next(probes);
		++m_frames;
		if (m_part->first)
			m_stirred = false;
		if (m_part->last)
		{
			m_shown = m_coming;
			m_keep.Rest();
			m_keep.Take(m_shown);
			if (m_stirred)
				m_keep.Stir();
			Core::Log(
			    Core::Severity::Info, kRender,
			    "the probes: {} in {} volumes, filled over {} frames, in {:.1f} MiB", probes,
			    m_shown.size(), m_frames,
			    static_cast<double>(
			        VkDeviceSize{Glsl::kProbesARow} * m_rows * kTexelBytes *
			        (ProbeFill::kLightLayers * kLightTile * kLightTile +
			         ProbeFill::kDistanceLayers * kDistanceTile * kDistanceTile)) /
			        (1024.0 * 1024.0));
		}
	}
	else if (Made() && Keeping())
	{
		for (std::uint32_t round = 0; round < upkeep.rounds; ++round)
			if (std::vector<ProbeKeep::Part> parts =
			        m_keep.Next(m_shown, camera, upkeep, round + 1 == upkeep.rounds);
			    !parts.empty())
			{
				for (ProbeKeep::Part &part : parts)
				{
					part.push.source = m_fill.Shown();
					part.push.target = (m_fill.Shown() + 1) % ProbeFill::kLayers;
				}
				m_rounds.push_back(std::move(parts));
			}
	}
	list(m_shown);
	const auto shown = static_cast<std::uint32_t>(m_shown.size());
	if (m_part)
	{
		m_part->push.firstVolume = shown;
		m_part->push.volumes = static_cast<std::uint32_t>(m_coming.size());
		list(m_coming);
	}
	if (!volumes.empty())
		m_pDeviceContext->WriteBuffer(
		    m_volumes.at(slot), volumes.data(), volumes.size() * sizeof(GpuProbeVolume));
	return {shown, m_fill.Shown()};
}


std::uint32_t ProbeField::Traced() const
{
	std::uint32_t traced = m_part ? m_part->probes : 0;
	for (const std::vector<ProbeKeep::Part> &round : m_rounds)
		for (const ProbeKeep::Part &part : round)
			traced += part.probes;
	return traced;
}


void ProbeField::RecordNew(VkCommandBuffer commandBuffer)
{
	if (!std::exchange(m_new, false))
		return;
	for (const VkImage image : {m_light.image.handle, m_distances.image.handle})
		RecordImageBarrier(
		    commandBuffer, image, kEveryLayer, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL,
		    VK_PIPELINE_STAGE_2_NONE, VK_ACCESS_2_NONE, kReadBy,
		    VK_ACCESS_2_SHADER_SAMPLED_READ_BIT | VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT);
}


void ProbeField::RecordRays(VkCommandBuffer commandBuffer, std::vector<Run> runs) const
{
	if (runs.empty())
		return;
	std::uint32_t place = 0;
	for (Run &run : runs)
	{
		run.push.place = place;
		place += run.probes;
	}
	const auto dispatch = [&](VkPipeline pipeline)
	{
		vkCmdBindPipeline(commandBuffer, VK_PIPELINE_BIND_POINT_COMPUTE, pipeline);
		for (const Run &run : runs)
		{
			vkCmdPushConstants(
			    commandBuffer, m_layout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(run.push), &run.push);
			vkCmdDispatch(commandBuffer, run.probes, 1, 1);
		}
	};
	dispatch(m_pipeline);
	if (!m_gather)
		return;
	Order(
	    commandBuffer, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT,
	    VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_ACCESS_2_SHADER_STORAGE_READ_BIT);
	dispatch(*m_gather);
}


void ProbeField::RecordCopies(
    VkCommandBuffer commandBuffer, const std::vector<ProbeKeep::Part> &round) const
{
	constexpr std::uint32_t kRow = Glsl::kProbesARow;
	for (const auto &[image, tile] :
	     {std::pair{m_light.image.handle, kLightTile},
	      std::pair{m_distances.image.handle, kDistanceTile}})
	{
		std::vector<VkImageCopy> copies;
		for (const ProbeKeep::Part &part : round)
			for (std::uint32_t first = part.stored;
			     part.push.does != ProbeTask::AskBeside && first < part.stored + part.probes;)
			{
				// The rest of a row, or as many whole ones as are left.
				const std::uint32_t left = part.stored + part.probes - first;
				const std::uint32_t across = std::min(left, kRow - first % kRow);
				const std::uint32_t down = across == kRow ? left / kRow : 1;
				VkImageCopy &copy = copies.emplace_back();
				copy.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, part.push.target, 1};
				copy.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, part.push.source, 1};
				copy.srcOffset = {
				    static_cast<std::int32_t>(first % kRow * tile),
				    static_cast<std::int32_t>(first / kRow * tile), 0};
				copy.dstOffset = copy.srcOffset;
				copy.extent = {across * tile, down * tile, 1};
				first += across * down;
			}
		vkCmdCopyImage(
		    commandBuffer, image, VK_IMAGE_LAYOUT_GENERAL, image, VK_IMAGE_LAYOUT_GENERAL,
		    static_cast<std::uint32_t>(copies.size()), copies.data());
	}
}


void ProbeField::Record(
    VkCommandBuffer commandBuffer, VkDescriptorSet frame, VkDescriptorSet textures,
    VkDescriptorSet rays) const
{
	if (!m_part && m_rounds.empty())
		return;

	// After what the frame before wrote and read.
	Order(
	    commandBuffer, kReadBy | VK_PIPELINE_STAGE_2_COPY_BIT,
	    VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT | VK_ACCESS_2_TRANSFER_WRITE_BIT,
	    VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_2_CLEAR_BIT,
	    VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT | VK_ACCESS_2_SHADER_SAMPLED_READ_BIT |
	        VK_ACCESS_2_TRANSFER_WRITE_BIT);
	if (m_part && m_part->first)
	{
		// No light, and nothing seen: a hit adds what comes to it straight from the lamps alone.
		constexpr VkClearColorValue kNothing{};
		const VkImageSubresourceRange source{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, m_part->push.source, 1};
		for (const VkImage image : {m_light.image.handle, m_distances.image.handle})
			vkCmdClearColorImage(commandBuffer, image, VK_IMAGE_LAYOUT_GENERAL, &kNothing, 1, &source);
		Order(
		    commandBuffer, VK_PIPELINE_STAGE_2_CLEAR_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT,
		    VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
	}
	const std::array<VkDescriptorSet, 4> sets{frame, textures, rays, m_set};
	vkCmdBindDescriptorSets(
	    commandBuffer, VK_PIPELINE_BIND_POINT_COMPUTE, m_layout, 0,
	    static_cast<std::uint32_t>(sets.size()), sets.data(), 0, nullptr);
	if (m_part)
	{
		RecordRays(commandBuffer, {{m_part->push, m_part->probes}});
		Order(
		    commandBuffer, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT,
		    kReadBy, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
		return;
	}
	for (const std::vector<ProbeKeep::Part> &round : m_rounds)
	{
		std::vector<Run> followed;
		std::vector<Run> besides;
		for (const ProbeKeep::Part &part : round)
			(part.push.does == ProbeTask::AskBeside ? besides : followed)
			    .push_back({part.push, part.probes});
		RecordRays(commandBuffer, std::move(followed));
		if (!besides.empty())
		{
			// Those asked besides go on from what those followed left of the mean.
			Order(
			    commandBuffer, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
			    VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
			    VK_ACCESS_2_SHADER_SAMPLED_READ_BIT | VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT);
			RecordRays(commandBuffer, std::move(besides));
		}
		Order(
		    commandBuffer, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT,
		    VK_PIPELINE_STAGE_2_COPY_BIT | VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
		    VK_ACCESS_2_TRANSFER_READ_BIT | VK_ACCESS_2_TRANSFER_WRITE_BIT |
		        VK_ACCESS_2_SHADER_SAMPLED_READ_BIT | VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT);
		RecordCopies(commandBuffer, round);

		// The next round's rays read them too, and write where they were worked out.
		Order(
		    commandBuffer, VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT, kReadBy,
		    VK_ACCESS_2_SHADER_SAMPLED_READ_BIT | VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT);
	}
}
} // namespace Jettison::Render
