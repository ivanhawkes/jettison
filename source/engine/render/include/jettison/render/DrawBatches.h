#pragma once

#include <cstdint>
#include <span>
#include <vector>

namespace Jettison::Render
{
class Model;

// Instancing (docs/rendering.md, "The frame"): the draws that share a model, a level of detail and
// a material become one instanced draw, each instance's transform read from the frame's instance
// buffer by gl_InstanceIndex: a deformed draw's too, whose instance says where its own pose's vertices
// are (GpuInstance::skin), and its wrinkles' weights. Nothing here touches the device, so the render
// suite checks the grouping and the order.

// Which of a draw's primitives its batch records: every one, or, for a draw of its model's own
// materials whose level has primitives of both passes, those of one pass (docs/rendering.md, "The
// material library"): the opaque ones in the view and the shadow cascades, the transparent ones in the
// transparent pass.
enum class BatchPrimitives : std::uint8_t
{
	All,
	Opaque,
	Transparent,
};

struct BatchKey
{
	const Model *model{};
	std::uint32_t lod{0};

	// The draw's named material, or null for the model's own; the shadow pass, which binds none,
	// passes null for every draw.
	const void *material{};

	// The stencil bits its draws write (render/PostProcess.h), which are the draw's reference, so
	// draws that differ in them are not one draw; the passes that write none pass 0, but for a
	// transparent draw's outlined bit, which marks its object ID for the depth prepass.
	std::uint8_t stencil{0};
	BatchPrimitives primitives{BatchPrimitives::All};

	// Drawn by its finest level's meshlets (docs/rendering.md, "Culling meshlets"), whose cut stands
	// for the level of detail, which is then 0; indexed otherwise.
	bool meshlets{false};

	// Its transform mirrors, reversing its triangles' winding, so its batch is drawn with the front
	// face turned with it.
	bool mirrored{false};

	// Drawn in the depth prepass once the particles have landed on the rest (Renderer's debris
	// prepass).
	bool late{false};

	// A member added here is compared by operator== and has to be by DrawBatches.cpp's KeyLess too,
	// or keys equal to KeyLess but not to == break std::sort's order; the size is asserted below
	// so that adding one stops the build until it is.
	friend bool operator==(const BatchKey &, const BatchKey &) = default;
};
static_assert(sizeof(BatchKey) == 32, "a BatchKey member KeyLess does not order");

struct BatchInput
{
	BatchKey key;

	// The draw's index in the frame's draw list.
	std::uint32_t draw{0};

	// How far its bounds' nearest point is from the camera, in metres; what the batches are ordered by.
	double distance{0.0};
};

struct DrawBatch
{
	BatchKey key;

	// A run of the frame's instances, from this index of BuildBatches' `instances`.
	std::uint32_t firstInstance{0};
	std::uint32_t instanceCount{0};

	// How far its nearest instance is, in metres, which BuildBatches orders them by.
	double distance{0.0};

	// For still things the GPU chooses, whose count is the GPU's and so 0 here, one more than their
	// place among StillRenderer's; 0 for any other.
	std::uint32_t indirect{0};
};

// The transparent draws (docs/rendering-effects.md, "Transparency"): each of a mesh's instances, or an
// emitter's particles, which the transparent pass blends over what is behind it, and so draws back to
// front. A particle draw has no key; its index is the emitter's in the frame's list of them.
struct SortedInput
{
	BatchKey key;

	// The draw's index in the frame's draw list, or the emitter's.
	std::uint32_t index{0};

	// How far its centre is from the camera, in metres.
	double distance{0.0};
	bool particles{false};

	// Whether it may share an instanced draw with its neighbours of the same key: a level of one
	// primitive, since an instanced draw lays down each primitive for every instance before the next,
	// and the far instance's second would land over the near one's first.
	bool mergeable{true};
};

struct SortedBatch
{
	// An emitter's particles, or a run of mesh instances.
	bool particles{false};
	std::uint32_t emitter{0};
	DrawBatch batch;
};

// Orders the transparent draws furthest first, ties broken by kind (meshes first) and index, so the
// order is the same every frame for the same scene, and makes each run of mergeable draws of one key
// that are neighbours in that order one instanced draw, its instances appended to `instances`, still
// furthest first, after what is there.
void BuildBackToFront(
    std::span<const SortedInput> inputs, std::vector<SortedBatch> &batches,
    std::vector<std::uint32_t> &instances);

// Groups the draws into batches, ordered front to back by each batch's nearest instance so the depth
// test rejects what is behind before it is shaded, and appends each instance's draw index to
// `instances`, nearest first within its batch: the frame's view and its shadow cascades share one
// list. Ties are broken by draw index, so the order is the same every frame for the same scene.
void BuildBatches(
    std::span<const BatchInput> inputs, std::vector<DrawBatch> &batches,
    std::vector<std::uint32_t> &instances);
} // namespace Jettison::Render
