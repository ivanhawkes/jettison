#include "vulkan/MeshletStreamer.h"

#include <algorithm>
#include <cstring>
#include <exception>
#include <format>
#include <stdexcept>
#include <utility>

#include <jettison/core/Log.h>
#include <jettison/jobs/IoWorker.h>
#include <jettison/vfs/FileSystem.h>

#include "vulkan/SceneDraws.h"

namespace Jettison::Render
{
namespace
{
constexpr Core::Category kRender{"render"};

// The pages being read at once, and the most a frame places: 32 slots is 4 MiB of staging a frame in
// flight, and a few frames bring a model from its coarsest level to the view's.
constexpr std::size_t kMaxPagesReading = 64;
constexpr std::size_t kMaxPagesPlaced = 32;


// A page's slot bytes, read from its page file by range and decoded, on the worker. The page file is
// read from the mount its model's was, whatever a mount above it holds, or not at all.
// shortcut: a page file rewritten in place since its model was read (a cook during a hot reload) is
// read as it now is until the model reloads, which the cook's GLB write brings; its cook key checked
// on each read when a page file changes alone.
std::vector<std::byte> ReadPageSlot(
    const Vfs::FileSystem &files, const MeshletPageSource &source, std::uint32_t page)
{
	const std::uint32_t filePage = source.filePages.at(page);
	const Geometry::MeshletPage &entry = source.file.pages.at(filePage);
	const std::optional<std::vector<std::byte>> encoded =
	    files.ReadRangeInMount(source.mount, source.path, source.dataOffset + entry.offset, entry.size);
	if (!encoded)
		throw std::runtime_error(
		    std::format("{} is no longer in the mount its model was read from", source.path));
	const std::vector<std::byte> decoded =
	    Geometry::DecodeMeshletPage(source.file, filePage, *encoded, source.path);
	const std::size_t dataBytes = source.dataBytes.at(page);
	if (decoded.size() < dataBytes)
		throw std::runtime_error(
		    std::format(
		        "{}: its page {} decodes to less than its meshlets hold", source.path, filePage));
	std::vector<std::byte> slot = source.heads.at(page);
	slot.insert(slot.end(), decoded.begin(), decoded.begin() + static_cast<std::ptrdiff_t>(dataBytes));
	return slot;
}


void Barrier(
    VkCommandBuffer commandBuffer, VkPipelineStageFlags2 srcStages, VkAccessFlags2 srcAccess,
    VkPipelineStageFlags2 dstStages, VkAccessFlags2 dstAccess)
{
	VkMemoryBarrier2 barrier{};
	barrier.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER_2;
	barrier.srcStageMask = srcStages;
	barrier.srcAccessMask = srcAccess;
	barrier.dstStageMask = dstStages;
	barrier.dstAccessMask = dstAccess;
	VkDependencyInfo dependency{};
	dependency.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO;
	dependency.memoryBarrierCount = 1;
	dependency.pMemoryBarriers = &barrier;
	vkCmdPipelineBarrier2(commandBuffer, &dependency);
}


// A frame's buffer at least size bytes: the frame's last use of it is done, so a smaller one goes.
void Ensure(
    DeviceContext &deviceContext, Buffer &buffer, VkDeviceSize size, VkBufferUsageFlags usage,
    MemoryUse use, const std::string &name)
{
	if (buffer.handle != VK_NULL_HANDLE && buffer.size >= size)
		return;
	deviceContext.DestroyBuffer(buffer);
	buffer = deviceContext.CreateBuffer(size, usage, use, name);
}
} // namespace


MeshletStreamer::MeshletStreamer(
    std::shared_ptr<DeviceContext> pDeviceContext, const Vfs::FileSystem &files, Jobs::IoWorker &worker,
    std::uint32_t slotCount, std::uint32_t framesInFlight)
    : m_pDeviceContext{std::move(pDeviceContext)}, m_files{files}, m_worker{worker},
      m_pool{m_pDeviceContext, slotCount}, m_residency{slotCount}, m_frames(framesInFlight),
      m_pRead{std::make_shared<std::deque<ReadPage>>()}
{
}


void MeshletStreamer::Destroy()
{
	Core::Log(
	    Core::Severity::Info, kRender,
	    "Meshlet streaming: {} pages read and placed, {} evicted; at most {} of the pool's {} slots in "
	    "use",
	    m_placed, m_residency.Evicted(), m_mostUsed, m_residency.SlotCount());
	m_pool.Destroy();
	for (FrameSlot &frame : m_frames)
	{
		m_pDeviceContext->DestroyBuffer(frame.staging);
		m_pDeviceContext->DestroyBuffer(frame.readback);
	}
	m_models.clear();
}


std::optional<MeshletStreamer::Added> MeshletStreamer::Add(
    Model &model, MeshletPageMap map, std::span<const std::vector<std::byte>> pages,
    std::shared_ptr<const MeshletPageSource> pSource)
{
	if (pages.size() != map.pinned.size() || !pSource)
		throw std::invalid_argument(
		    "a model's meshlet pages not one a flag, or no source to read them");
	const auto groupCount = static_cast<std::uint32_t>(map.tables ? map.tables->groups.size() : 0);
	std::optional<MeshletResidency::Added> added = m_residency.Add(std::move(map), m_frame);
	if (!added)
		return std::nullopt;
	std::vector<std::uint32_t> slots;
	std::vector<std::span<const std::byte>> written;
	std::vector<std::uint64_t> taken;
	Added result{added->id, std::vector<GpuMeshletPage>(pages.size(), 0), std::move(added->tables)};
	for (std::size_t page = 0; page < pages.size(); ++page)
		if (added->slots[page] != MeshletResidency::kNoSlot)
		{
			slots.push_back(added->slots[page]);
			written.emplace_back(pages[page]);
			result.addresses[page] = m_pool.Address(added->slots[page]);
		}
	try
	{
		if (std::ranges::any_of(
		        written, [](std::span<const std::byte> bytes) { return bytes.empty(); }))
			throw std::logic_error("a pinned meshlet page was not decoded with its model");

		// Each model whose streamed pages gave way has its groups marked again on the device before
		// its slots are written, as the frame recorded next draws with them.
		for (auto &[id, streamed] : m_models)
			if (std::shared_ptr<const MeshletCullTables> pTables = m_residency.TakeTables(id))
			{
				taken.push_back(id);
				const VkDeviceSize size = pTables->groups.size() * sizeof(GpuMeshletGroup);
				Buffer staging = m_pDeviceContext->CreateBuffer(
				    size, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, MemoryUse::Upload,
				    "meshlet-groups-staging");
				m_pDeviceContext->WriteBuffer(staging, pTables->groups.data(), size);
				const VkBufferCopy region{0, streamed.header.groupOffset, size};
				m_pDeviceContext->CopyBuffer(staging.handle, streamed.buffer, std::span{&region, 1});
				m_pDeviceContext->DestroyBuffer(staging);
				streamed.pModel->m_meshletTables = std::move(pTables);
			}
		m_pool.Write(slots, written);
	}
	catch (...)
	{
		// Nothing has drawn from the slots: they are free at once. The models whose pages gave way
		// have their tables copied in again by the next frame, before anything is placed in them.
		for (const std::uint64_t id : taken)
			m_residency.Retake(id);
		m_residency.Free(m_residency.Remove(added->id));
		throw;
	}
	m_models.emplace(added->id, Streamed{&model, std::move(pSource), VK_NULL_HANDLE, {}, groupCount});
	return result;
}


void MeshletStreamer::Attach(std::uint64_t id, VkBuffer buffer, const GpuMeshletHeader &header)
{
	Streamed &model = m_models.at(id);
	model.buffer = buffer;
	model.header = header;
}


std::vector<std::uint32_t> MeshletStreamer::Remove(std::uint64_t id)
{
	m_models.erase(id);
	return m_residency.Remove(id);
}


void MeshletStreamer::Free(std::span<const std::uint32_t> slots)
{
	m_residency.Free(slots);
}


void MeshletStreamer::BeginFrame(std::uint64_t frame, std::uint32_t slot)
{
	m_frame = frame;
	m_slot = slot;
	FrameSlot &done = m_frames.at(slot);
	if (done.feedback.empty())
		return;
	const Feedback &last = done.feedback.back();
	std::vector<std::uint32_t> words((last.offset / sizeof(std::uint32_t)) + last.words);
	m_pDeviceContext->ReadBuffer(done.readback, words.data(), words.size() * sizeof(std::uint32_t));
	for (const Feedback &feedback : done.feedback)
		m_residency.Feedback(
		    feedback.id,
		    std::span{words}.subspan(feedback.offset / sizeof(std::uint32_t), feedback.words),
		    Stamp(done.feedbackFrame), done.feedbackFrame);
	done.feedback.clear();
}


void MeshletStreamer::Stream(double now, float fadeSeconds)
{
	const std::size_t reading = m_residency.Reading();
	for (const MeshletResidency::Request &request :
	     m_residency.Requests(reading < kMaxPagesReading ? kMaxPagesReading - reading : 0))
	{
		auto pPage = std::make_shared<ReadPage>(ReadPage{request.id, request.page, {}, {}});
		m_worker.Enqueue(
		    [pPage, pSource = m_models.at(request.id).pSource, &files = m_files]
		    {
			    try
			    {
				    pPage->bytes = ReadPageSlot(files, *pSource, pPage->page);
			    }
			    catch (const std::exception &error)
			    {
				    pPage->error = error.what();
			    }
		    },
		    [pPage, pRead = m_pRead] { pRead->push_back(std::move(*pPage)); });
	}
	if (m_residency.Full() && !m_warnedFull)
	{
		Core::Log(
		    Core::Severity::Warning, kRender,
		    "the meshlet page pool's {} slots are full: pages the view wants wait for room, and draw "
		    "coarser",
		    m_residency.SlotCount());
		m_warnedFull = true;
	}

	FrameSlot &frame = m_frames.at(m_slot);
	frame.poolCopies.clear();
	frame.modelCopies.clear();
	std::vector<std::byte> staged;
	const auto stage = [&](const void *pData, std::size_t size)
	{
		const VkDeviceSize offset = staged.size();
		staged.resize(staged.size() + size);
		std::memcpy(staged.data() + offset, pData, size);
		return offset;
	};
	for (std::size_t placed = 0; placed < kMaxPagesPlaced && !m_pRead->empty();)
	{
		ReadPage page = std::move(m_pRead->front());
		m_pRead->pop_front();
		const auto found = m_models.find(page.id);
		if (found == m_models.end())
			continue;
		if (!page.error.empty())
		{
			m_residency.Fail(page.id, page.page);
			Core::Log(
			    Core::Severity::Warning, kRender,
			    "model {} draws coarser where its meshlet page {} is: {}", found->second.pModel->Name(),
			    page.page, page.error);
			continue;
		}
		const std::optional<std::uint32_t> slot = m_residency.Place(page.id, page.page, m_frame);
		if (!slot)
			continue;
		++placed;
		++m_placed;
		frame.poolCopies.push_back(
		    {stage(page.bytes.data(), page.bytes.size()), VkDeviceSize{*slot} * kMeshletSlotBytes,
		     page.bytes.size()});
		const GpuMeshletPage address = m_pool.Address(*slot);
		frame.modelCopies.push_back(
		    {found->second.buffer,
		     {stage(&address, sizeof address),
		      found->second.header.pageOffset + (VkDeviceSize{page.page} * sizeof address),
		      sizeof address}});
	}

	m_mostUsed = std::max(m_mostUsed, m_residency.UsedSlots());

	// Each model whose pages came or went, or whose cross-fade is done: its groups marked again, on
	// the CPU for the meshlet check and on the device for the cull.
	for (auto &[id, model] : m_models)
	{
		if (m_residency.Fading(id) && FadeIn(m_residency.FadeBegan(id, now), now, fadeSeconds) >= 1.0f)
			m_residency.Settle(id);
		if (std::shared_ptr<const MeshletCullTables> pTables = m_residency.TakeTables(id))
		{
			const std::size_t size = pTables->groups.size() * sizeof(GpuMeshletGroup);
			frame.modelCopies.push_back(
			    {model.buffer, {stage(pTables->groups.data(), size), model.header.groupOffset, size}});
			model.pModel->m_meshletTables = std::move(pTables);
		}
		model.pModel->m_meshletFade =
		    m_residency.Fading(id) ? FadeIn(m_residency.FadeBegan(id, now), now, fadeSeconds) : 1.0f;
	}
	if (staged.empty())
		return;
	Ensure(
	    *m_pDeviceContext, frame.staging, staged.size(), VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
	    MemoryUse::Upload, "meshlet-staging-" + std::to_string(m_slot));
	m_pDeviceContext->WriteBuffer(frame.staging, staged.data(), staged.size());
}


void MeshletStreamer::RetimeFades(double now, float from, float to)
{
	for (const auto &[id, model] : m_models)
		if (m_residency.Fading(id))
			m_residency.Retime(id, RetimeFade(m_residency.FadeBegan(id, now), now, from, to));
}


void MeshletStreamer::RecordUploads(VkCommandBuffer commandBuffer) const
{
	const FrameSlot &frame = m_frames.at(m_slot);
	if (frame.poolCopies.empty() && frame.modelCopies.empty())
		return;

	// A slot evicted, a page table entry or a group table may be read by a frame queued before this
	// one: the copies wait for it. One queue orders every frame's commands.
	Barrier(
	    commandBuffer, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, VK_ACCESS_2_NONE,
	    VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT);
	if (!frame.poolCopies.empty())
		vkCmdCopyBuffer(
		    commandBuffer, frame.staging.handle, m_pool.Handle(),
		    static_cast<std::uint32_t>(frame.poolCopies.size()), frame.poolCopies.data());
	for (const auto &[buffer, region] : frame.modelCopies)
		vkCmdCopyBuffer(commandBuffer, frame.staging.handle, buffer, 1, &region);
	Barrier(
	    commandBuffer, VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT,
	    VK_PIPELINE_STAGE_2_TASK_SHADER_BIT_EXT | VK_PIPELINE_STAGE_2_MESH_SHADER_BIT_EXT,
	    VK_ACCESS_2_SHADER_STORAGE_READ_BIT);
}


void MeshletStreamer::RecordFeedback(VkCommandBuffer commandBuffer)
{
	FrameSlot &frame = m_frames.at(m_slot);
	frame.feedback.clear();
	frame.feedbackFrame = m_frame;
	VkDeviceSize total = 0;
	for (const auto &[id, model] : m_models)
	{
		if (model.buffer == VK_NULL_HANDLE)
			continue;
		const std::uint32_t words = model.header.pageCount + model.groupCount;
		frame.feedback.push_back({id, total, words});
		total += VkDeviceSize{words} * sizeof(std::uint32_t);
	}
	if (total == 0)
		return;
	Ensure(
	    *m_pDeviceContext, frame.readback, total, VK_BUFFER_USAGE_TRANSFER_DST_BIT, MemoryUse::Readback,
	    "meshlet-feedback-" + std::to_string(m_slot));
	Barrier(
	    commandBuffer, VK_PIPELINE_STAGE_2_TASK_SHADER_BIT_EXT, VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT,
	    VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_READ_BIT);
	for (const Feedback &feedback : frame.feedback)
	{
		const Streamed &model = m_models.at(feedback.id);
		const VkBufferCopy region{
		    model.header.feedbackOffset, feedback.offset,
		    VkDeviceSize{feedback.words} * sizeof(std::uint32_t)};
		vkCmdCopyBuffer(commandBuffer, model.buffer, frame.readback.handle, 1, &region);
	}

	// To the host once the fence says the frame is done, and before the next frame's task stage
	// writes the feedback again.
	Barrier(
	    commandBuffer, VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT,
	    VK_PIPELINE_STAGE_2_HOST_BIT | VK_PIPELINE_STAGE_2_TASK_SHADER_BIT_EXT,
	    VK_ACCESS_2_HOST_READ_BIT);
}
} // namespace Jettison::Render
