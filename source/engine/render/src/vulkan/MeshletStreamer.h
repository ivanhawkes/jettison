#pragma once

#include <vulkan/vulkan.h>

#include <cstddef>
#include <cstdint>
#include <deque>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include <jettison/render/MeshletResidency.h>

#include "vulkan/DeviceContext.h"
#include "vulkan/MeshletPagePool.h"
#include "vulkan/Model.h"

namespace Jettison::Jobs
{
class IoWorker;
}
namespace Jettison::Vfs
{
class FileSystem;
}

namespace Jettison::Render
{
// Streams the models' meshlet pages (docs/rendering.md, "Streaming meshlets"): the page pool and its
// residency, the reads on the I/O worker, and the copies each frame records. In a frame, BeginFrame
// reads the feedback its slot's last frame copied out, once that frame's fence is waited on; Stream
// asks for the pages the feedback wanted, places the pages read, in free or evicted slots, and marks
// each changed model's groups, setting its tables; RecordUploads copies the pages, their page table
// entries and the group tables first in the frame's commands, and RecordFeedback copies each model's
// feedback out last. Main thread only; the reads run on the worker, and complete on its Drain.
class MeshletStreamer
{
  public:
	// Makes the pool. Throws when the device cannot hold it.
	MeshletStreamer(
	    std::shared_ptr<DeviceContext> pDeviceContext, const Vfs::FileSystem &files,
	    Jobs::IoWorker &worker, std::uint32_t slotCount, std::uint32_t framesInFlight);

	MeshletStreamer(const MeshletStreamer &) = delete;

	MeshletStreamer &operator=(const MeshletStreamer &) = delete;

	// Once no frame in flight reads the pool or the frames' buffers: its owner (ModelCache, then
	// Renderer) waits for the device first. Reads in flight complete into nothing. Logs what was
	// streamed: the pages read, evicted, and the most slots in use.
	~MeshletStreamer();

	// A model added: its id, each page's address for its page table (0 for a page left to stream), and
	// its tables.
	struct Added
	{
		std::uint64_t id{0};
		std::vector<GpuMeshletPage> addresses;
		std::shared_ptr<const MeshletCullTables> tables;
	};

	// Places the model's pinned pages and writes them (MeshletPagePool::Write), their bytes in pages,
	// a page each; the rest are read from the source as the view wants them, and the model's tables
	// set as they arrive. Streamed pages give way to the pinned ones, in use or not
	// (MeshletResidency::Add), their models' group tables copied in first. Nullopt when the pool cannot
	// hold its pinned pages. Throws as the write does, having placed nothing.
	std::optional<Added> Add(
	    Model &model, MeshletPageMap map, std::span<const std::vector<std::byte>> pages,
	    std::shared_ptr<const MeshletPageSource> pSource);

	// The model's meshlet buffer, once made, which its page table, group table and feedback are in.
	void Attach(std::uint64_t id, VkBuffer buffer, const GpuMeshletHeader &header);

	// Stops streaming the model, and hands back its slots, to Free once no frame in flight reads them.
	std::vector<std::uint32_t> Remove(std::uint64_t id);

	void Free(std::span<const std::uint32_t> slots);

	// The frame's start, after its slot's fence: reads the feedback the slot's last frame copied out.
	void BeginFrame(std::uint64_t frame, std::uint32_t slot);

	// The feedback the slot's last frame copied out read, once: by BeginFrame, or sooner for a frame that
	// has been waited for.
	void ReadFeedback(std::uint32_t slot);

	// Reads, places and marks for the frame, which is then recorded, at now in seconds of presentation
	// time: a model whose cut changed cross-fades from the cut before over fadeSeconds, the share done
	// in its Model::m_meshletFade, and its next change waits till it is done (MeshletResidency).
	void Stream(double now, float fadeSeconds);

	// Each cross-fade under way placed back in time, at now, so it is as far in over a fade of to
	// seconds as it is over one of from (RetimeFade).
	void RetimeFades(double now, float from, float to);

	// The frame's copies, before anything that draws.
	void RecordUploads(VkCommandBuffer commandBuffer) const;

	// The models' feedback copied out, after everything that draws.
	void RecordFeedback(VkCommandBuffer commandBuffer);

	// Whether pages are being read, or wanted beyond what one frame asks for (MeshletResidency::Busy).
	bool Busy() const
	{
		return m_residency.Busy();
	}

	// Whether the last feedback read wanted a group that was not in (MeshletResidency::WantsMore).
	bool WantsMore() const
	{
		return m_residency.WantsMore();
	}

	// Whether the last Stream left wanted pages unread for want of room in the pool.
	bool Full() const
	{
		return m_residency.Full();
	}

	std::uint32_t SlotCount() const
	{
		return m_residency.SlotCount();
	}

	std::uint32_t UsedSlots() const
	{
		return m_residency.UsedSlots();
	}

	// What the task stage writes to the feedback in a frame (meshlets.glsl's MeshletFeedback), never
	// 0, which a model's feedback starts as.
	static std::uint32_t Stamp(std::uint64_t frame)
	{
		return static_cast<std::uint32_t>(frame) + 1u;
	}

  private:
	struct Streamed
	{
		Model *pModel{nullptr};
		std::shared_ptr<const MeshletPageSource> pSource;
		VkBuffer buffer{VK_NULL_HANDLE};
		GpuMeshletHeader header{};
		std::uint32_t groupCount{0};
	};

	// A page read on the worker: its slot's bytes, or why it could not be read.
	struct ReadPage
	{
		std::uint64_t id{0};
		std::uint32_t page{0};
		std::vector<std::byte> bytes;
		std::string error;
	};

	// A model's feedback in a frame's readback: its words from offset.
	struct Feedback
	{
		std::uint64_t id{0};
		VkDeviceSize offset{0};
		std::uint32_t words{0};
	};

	// What a frame in flight holds: the bytes its copies read and their regions, and the feedback it
	// copied out and the frame that wrote it.
	struct FrameSlot
	{
		Buffer staging{};
		std::vector<VkBufferCopy> poolCopies;
		std::vector<std::pair<VkBuffer, VkBufferCopy>> modelCopies;
		Buffer readback{};
		std::vector<Feedback> feedback;
		std::uint64_t feedbackFrame{0};
	};

	std::shared_ptr<DeviceContext> m_pDeviceContext;
	const Vfs::FileSystem &m_files;
	Jobs::IoWorker &m_worker;
	MeshletPagePool m_pool;
	MeshletResidency m_residency;
	std::map<std::uint64_t, Streamed> m_models;
	std::vector<FrameSlot> m_frames;

	// The worker's completions put the pages read here, for Stream to place; shared, so a read that
	// completes after the streamer is gone has somewhere to go.
	std::shared_ptr<std::deque<ReadPage>> m_pRead;
	std::uint64_t m_frame{0};
	std::uint32_t m_slot{0};
	std::uint64_t m_placed{0};
	std::uint32_t m_mostUsed{0};

	// Said once: a pool too small for the view stays so.
	bool m_warnedFull{false};
};
} // namespace Jettison::Render
