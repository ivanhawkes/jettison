#pragma once

#include <glm/glm.hpp>
#include <vulkan/vulkan.h>

#include <compare>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <map>
#include <memory>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "vulkan/DeviceContext.h"
#include "vulkan/Micromap.h"
#include "vulkan/Owned.h"

namespace Jettison::Jobs
{
class WorkerPool;
}

namespace Jettison::Render
{
class Model;

// Which of a model's surface a structure holds: what a ray is stopped by wherever it is met; what is
// cut out, whose texture a ray that meets it asks (rays.glsl), where the device takes one of the first
// itself; and its panes, what is drawn transparent, which a light's ray alone meets and takes its
// colour from.
enum class RayPart : std::uint8_t
{
	Whole,
	CutOut,
	Pane,
};

// What a bottom-level structure is built of: some of a model's primitives at one of its levels, by
// their places in it, in order (Model::MaterialPrimitive), a geometry each.
struct StructureSource
{
	const Model *model{nullptr};
	std::uint32_t lod{0};
	std::vector<std::uint32_t> places;
	RayPart part{RayPart::Whole};

	// By place, whether the model's bake of it answers for its texture where it can (Model::m_opacity);
	// empty for none.
	std::vector<bool> micromaps{};
};

// An instance of a source in the top-level structure.
struct TracedInstance
{
	// Its source's place in the frame's sources.
	std::uint32_t source{0};

	// Object space to render space, invertible.
	glm::mat4 transform{1.0f};

	// What a hit names it by (gl_InstanceCustomIndexEXT): its draw's index, under kMaxTracedDraws.
	std::uint32_t draw{0};

	// Its back faces are hit by a ray that culls them, as a double-sided material's are drawn.
	bool bothFaces{false};

	// Its source's part, which rays.glsl masks it by, and where its geometries start among those of its
	// draw's instances.
	RayPart part{RayPart::Whole};
	std::uint32_t firstGeometry{0};

	// Every other ray of ambient occlusion's passes it by, where it is whole (rays.glsl's kButPlants).
	bool passedBy{false};

	// A deformed draw's own: its key across frames (a draw's entity and part), and its vertices as the
	// deform pass leaves them (GpuDeformedVertex); no vertices for an instance of the model's own.
	std::uint64_t key{0};
	VkDeviceAddress vertices{0};
	std::uint32_t vertexCount{0};
};

// The draws an instance can name: gl_InstanceCustomIndexEXT has 24 bits.
inline constexpr std::uint32_t kMaxTracedDraws = std::uint32_t{1} << 24;

// Instances of a source that the device writes itself before Record (still_things.comp): like this one,
// each where it stands, or of no structure where a ray is to pass it by.
struct PlacedInstances
{
	TracedInstance like;
	std::uint32_t count{0};

	// What Plan gives of them: the instance to go by, and where the first is written.
	VkAccelerationStructureInstanceKHR written{};
	VkDeviceAddress first{0};
};

// The instances as the device reads them, of their sources' structures at these addresses.
void WriteStructureInstances(
    std::span<const TracedInstance> instances, std::span<const VkDeviceAddress> structures,
    std::span<VkAccelerationStructureInstanceKHR> written);

// What a bottom-level structure takes, as the device says before it is built: the structure, before any
// compaction, the scratch its build needs, and its micromaps, which every structure of the source
// shares.
struct StructureBytes
{
	std::uint64_t structure{0};
	std::uint64_t scratch{0};
	std::uint64_t micromaps{0};
};

// What the structures hold on the device, and what the last Plan has the frame build.
struct StructureStats
{
	std::uint32_t instances{0};
	std::uint32_t builds{0};
	std::uint32_t refits{0};

	// The micromaps with them.
	std::uint64_t modelBytes{0};
	std::uint64_t deformedBytes{0};

	// The top-level structure, its instances' buffers and the scratch.
	std::uint64_t topBytes{0};

	std::uint64_t Bytes() const
	{
		return modelBytes + deformedBytes + topBytes;
	}
};

// The acceleration structures rays are traced against (docs/rendering.md, "Ray tracing"): a
// bottom-level structure for each source the frame's instances share, built once and compacted; one for
// each deformed draw, refitted each frame to its vertices while its level holds, and built again when
// that changes, since an update may change no count; and the top-level structure over them, built every
// frame. A geometry is opaque but where it is cut out, by its bake in a micromap or by the ray's own
// look.
//
// The structures are one set for every frame in flight, on one queue: a frame's builds wait on the last
// frame's rays (the pass list's Usage::StructuresWrite). One replaced or no longer used is kept until
// no frame in flight reads it.
class AccelerationStructures
{
  public:
	AccelerationStructures(std::shared_ptr<DeviceContext> pDeviceContext, std::uint32_t framesInFlight);

	AccelerationStructures(const AccelerationStructures &) = delete;

	AccelerationStructures &operator=(const AccelerationStructures &) = delete;

	// The frame's start, after its fence: what was replaced long enough ago is freed.
	void BeginFrame(std::uint64_t frameNumber);

	// What a structure of the source would take: the models' own, or a deformed draw's.
	StructureBytes Measure(const StructureSource &source, bool deformed) const;

	// What the top-level structure takes with as many instances, scratch and instance buffers included.
	std::uint64_t MeasureTop(std::uint32_t instances) const;

	// What the frame traces against. A source seen for the first time is built ahead of the frame
	// (DeviceContext::Ahead), and compacted once that frame is done; what the frame's own commands
	// build is left for Record. The structures of sources no instance names stay while they fit in room
	// bytes with the rest, for a while.
	void Plan(
	    std::uint32_t slot, std::span<const StructureSource> sources,
	    std::span<const TracedInstance> instances, std::uint64_t room, Jobs::WorkerPool &workers,
	    std::span<PlacedInstances> placed = {});

	// The deformed draws' builds and refits, then the top-level structure's, with the barriers between
	// them: inside no rendering, once the deformed vertices may be read (Usage::StorageReadBuild).
	void Record(VkCommandBuffer commandBuffer) const;

	// Every structure given up, when nothing traces.
	void Release();

	// The top-level structure the last Plan builds, for a descriptor.
	VkAccelerationStructureKHR Top() const
	{
		return m_top.handle;
	}

	const StructureStats &Stats() const
	{
		return m_stats;
	}

	// What those of the model take, its deformed draws' too, without the micromaps they share.
	std::uint64_t BytesOf(const Model &model) const;

  private:
	// By place in a source, its micromap, or null.
	using Micromaps = std::vector<std::shared_ptr<const Micromap>>;

	// A structure and the buffer that holds it, which goes after it, as its micromaps do.
	struct Structure
	{
		Micromaps micromaps;
		Buffer buffer;
		Owned<VkAccelerationStructureKHR> handle;
		VkDeviceAddress address{0};
	};

	// What tells a source from every other across frames.
	struct SourceKey
	{
		std::uint64_t serial{0};
		std::uint32_t lod{0};
		std::vector<std::uint32_t> places;
		RayPart part{RayPart::Whole};
		std::vector<bool> micromaps;

		friend auto operator<=>(const SourceKey &, const SourceKey &) = default;
	};
	struct Shared
	{
		Structure structure;
		std::uint64_t lastFrame{0};
	};
	struct Deformed
	{
		SourceKey source;
		std::uint32_t vertexCount{0};
		Structure structure;
		std::uint64_t lastFrame{0};
	};

	// A source as a build is given it: a geometry and a range a primitive.
	struct Geometries
	{
		std::vector<VkAccelerationStructureGeometryKHR> geometries;
		std::vector<VkAccelerationStructureBuildRangeInfoKHR> ranges;
		std::vector<std::uint32_t> counts;
	};

	// A deformed draw's build this frame, its scratch at an offset in m_scratch.
	struct PlannedBuild
	{
		Geometries geometries;
		VkAccelerationStructureKHR structure{VK_NULL_HANDLE};
		bool refit{false};
		VkDeviceSize scratch{0};
	};

	// What was replaced, last read by the frame.
	struct Retired
	{
		std::uint64_t frame{0};
		Structure structure;
		Buffer buffer;
	};

	static SourceKey KeyOf(const StructureSource &source);

	Geometries Describe(
	    const StructureSource &source, const Micromaps &micromaps, VkDeviceAddress vertices,
	    VkDeviceSize stride, std::uint32_t vertexCount) const;

	// Each source's, those not on the device yet built on the queue and waited for.
	std::vector<Micromaps> FindMicromaps(std::span<const StructureSource> sources);

	VkAccelerationStructureBuildSizesInfoKHR Sizes(
	    const VkAccelerationStructureBuildGeometryInfoKHR &info,
	    std::span<const std::uint32_t> counts) const;

	Structure Create(VkDeviceSize bytes, VkAccelerationStructureTypeKHR type, const std::string &name);

	// Builds the sources' structures ahead of the frame, traced whole until Compact.
	struct Unbuilt
	{
		const StructureSource *source{nullptr};
		const Micromaps *micromaps{nullptr};
	};
	void BuildShared(std::span<const Unbuilt> sources);

	// Those built frames ago, whose sizes the device has said by now, copied each into as much as it
	// takes and that traced in its place: as many frames on every run, not as soon as the device can.
	void Compact();

	// The deformed draw's structure for the frame, made where it has none of its source, and its build
	// planned, its scratch taken from scratch.
	VkDeviceAddress PlanDeformed(
	    const TracedInstance &instance, const StructureSource &source, const Micromaps &micromaps,
	    VkDeviceSize &scratch);

	void PlanTop(std::uint32_t count, std::uint64_t room, VkDeviceSize &scratch);

	void Retire(Structure structure);

	// Grows the buffer to hold the bytes, the one it replaces retired.
	void Ensure(
	    Buffer &buffer, VkDeviceSize bytes, VkBufferUsageFlags usage, MemoryUse use, const char *name,
	    VkDeviceSize alignment);

	VkDeviceSize AlignScratch(VkDeviceSize bytes) const;

	std::shared_ptr<DeviceContext> m_pDeviceContext;
	const std::uint32_t m_framesInFlight;
	std::uint64_t m_frame{0};
	std::map<SourceKey, Shared> m_shared;

	// What one frame built, by the addresses, and the sizes they compact to.
	struct Compacting
	{
		struct Built
		{
			SourceKey key;
			VkDeviceAddress address{0};
			std::string name;
		};
		std::uint64_t frame{0};
		std::vector<Built> built;
		Owned<VkQueryPool> sizes;
	};
	std::deque<Compacting> m_compacting;

	// By the draw's key, and which part of it.
	std::map<std::pair<std::uint64_t, RayPart>, Deformed> m_deformed;

	// By the model's serial and the primitive, for as long as a structure has it.
	std::map<std::pair<std::uint64_t, std::uint32_t>, std::weak_ptr<const Micromap>> m_micromaps;
	Structure m_top;
	std::uint32_t m_topCapacity{0};
	Buffer m_scratch;

	// The top-level structure's instances, a buffer for each frame in flight, and this frame's.
	std::vector<Buffer> m_instances;
	std::vector<VkAccelerationStructureInstanceKHR> m_instanceScratch;
	VkDeviceAddress m_instanceAddress{0};
	std::vector<PlannedBuild> m_builds;
	StructureStats m_stats;
	std::vector<Retired> m_retired;
};
} // namespace Jettison::Render
