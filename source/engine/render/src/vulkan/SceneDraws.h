#pragma once

#include <entt/entt.hpp>
#include <glm/glm.hpp>
#include <vulkan/vulkan.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <limits>
#include <span>
#include <string>
#include <unordered_map>
#include <vector>

#include <jettison/animation/Components.h>
#include <jettison/geometry/GltfFile.h>
#include <jettison/jobs/WorkerPool.h>
#include <jettison/render/Culling.h>
#include <jettison/render/DrawBatches.h>
#include <jettison/render/FrameData.h>
#include <jettison/scene/Components.h>

namespace Jettison::Render
{
// assets/shaders/include/draw.glsl. What differs between the instances of a draw is in the instance
// buffer (GpuInstance).
struct DrawPushConstants
{
	uint32_t materialOffset{};
	uint32_t shadowCascade{};
	VkDeviceAddress streams{0};
};
static_assert(sizeof(DrawPushConstants) == 16);
static_assert(offsetof(DrawPushConstants, streams) == 8);

// A batch's front face, dynamic state of every mesh pipeline (PipelineCache::Create): a mirrored
// transform reverses its triangles' winding, so its fronts are wound the other way.
inline VkFrontFace FrontFace(const BatchKey &key)
{
	return key.mirrored ? VK_FRONT_FACE_CLOCKWISE : VK_FRONT_FACE_COUNTER_CLOCKWISE;
}

class Model;
class ModelCache;
struct ModelSet;

// The draws a worker takes at a time from the frame's loops over every draw: enough that handing
// them out costs little beside their work, few enough that ten thousand spread over every core.
inline constexpr std::size_t kDrawsAChunk = 512;

struct SceneDrawCommand
{
	const Model *model{};

	// The mesh's entity, and the place of its mesh node among the entity's (its SkeletonComponent's
	// order, 0 for a shape), which together tell one draw from another across frames. A still thing's
	// entity is its holder, and its part has the thing in it too (StillPart).
	entt::entity entity{entt::null};
	std::uint32_t part{0};

	// In render space: metres from the camera, as a float.
	glm::mat4 renderTransform{1.0f};

	// The mesh node's pose, which a skinned one's joint matrices are in; null for a shape.
	const Animation::MeshPose *pose{};

	// The mesh's material path; null or empty for the model's own (CollectDraws leaves it null, so
	// the frame need not read the path). Points into the scene, which outlives the frame's draw list.
	const std::string *material{};

	// The model's bounds in render space, taken in double precision, and the transform's largest
	// scale, which its levels' errors are measured in.
	Math::DSphere bounds;
	double scale{1.0};

	// The model's radius times the transform's middle scale: how wide the draw is at its narrowest
	// that a viewer sees (Render::TooSmallToSee).
	double breadth{0.0};

	// A body drawn as a sphere hides what is behind its horizon (Render::Occludes): this is
	// its radius, the transform's smallest scale, before the drawn level's error takes it inside the
	// mesh. Zero for every other draw.
	double occluderRadius{0.0};

	// Such a body's air and rings, which point into the scene, and its spin axis in render space,
	// the transform's Y axis, which the rings' plane is square to.
	const Scene::AtmosphereComponent *atmosphere{};
	const Scene::RingsComponent *rings{};
	glm::vec3 spinAxis{0.0f, 1.0f, 0.0f};

	// The mesh's colour: what it shows without its material, and the albedo the environment's
	// capture draws its sphere with.
	glm::vec3 color{1.0f};

	// The mesh's scale on its material's glow (Scene::MeshComponent::emissiveScale), which goes with
	// the instance rather than the batch.
	glm::vec4 emissiveScale{1.0f};

	// What the mesh's screens show (docs/rendering.md, "A screen in the world"), which points into the
	// scene; null for an entity that shows none.
	const Scene::ScreensComponent *screens{};

	// The outline the mesh is drawn inside, its own or its nearest ancestor's, and the entity that
	// has it, which the frame's outlines are told apart by; and the stencil bits it lays down
	// (render/PostProcess.h), from that outline and from the nearest mask.
	const Scene::OutlineComponent *outline{};
	entt::entity outlineOwner{entt::null};
	std::uint8_t stencil{0};

	// Whether its pose weighs any of its model's morph targets, as MakeDraw finds it: the deform pass
	// then morphs it, and its bounds are widened to hold it (MorphedRadius).
	bool morphed{false};

	// Whether its transform mirrors, as a negative scale does (BatchKey::mirrored).
	bool mirrored{false};

	// The dither's values it draws, from the first to the second (fade_in.glsl): all of them but while
	// a stand-in and what it stands for change places (StandIn). Either is otherwise whole from its
	// first frame.
	bool changesPlaces{false};
	glm::vec2 dither{0.0f, 1.0f};

	// A particle's (Renderer::DebrisDraws). It goes by its levels and not by meshlets, for the prepass
	// it may wait for, and a room's bounced light does not follow it.
	bool debris{false};

	bool Skinned() const
	{
		return pose != nullptr && !pose->jointMatrices.empty();
	}

	// Whether the deform pass poses it, so it draws its own vertices.
	bool Deformed() const
	{
		return Skinned() || morphed;
	}
};

// What the draws are keyed on across frames: their entity and part together.
inline constexpr int kKeyPartBits = 32;
inline std::uint64_t DrawKey(const SceneDrawCommand &draw)
{
	return (std::uint64_t{entt::to_integral(draw.entity)} << kKeyPartBits) | draw.part;
}

inline entt::entity EntityOf(std::uint64_t key)
{
	return static_cast<entt::entity>(key >> kKeyPartBits);
}

// A draw's part with this bit set names an entity's level group (SelectAuthoredLevels), not one of
// its mesh nodes, so the draw keeps its key (Renderer's DrawKey) whichever level it is drawn at.
inline constexpr std::uint32_t kLevelGroupPart = std::uint32_t{1} << 31;

// One with this bit set is of a still thing (Scene::StillThingsComponent), which none of its holder's
// own draws has: the thing's place among all the holder's, above the mesh node or the level group.
inline constexpr std::uint32_t kStillThingPart = std::uint32_t{1} << 30;
static_assert(Scene::kMostStillThings * Scene::kMostStillNodes == kStillThingPart);

inline std::uint32_t StillPart(std::size_t thing, std::size_t node)
{
	return kStillThingPart | static_cast<std::uint32_t>((thing * Scene::kMostStillNodes) + node);
}

// What of a part tells a still thing from its holder's others: 0 for a draw of an entity's own.
inline std::uint32_t ThingOf(std::uint32_t part)
{
	constexpr auto kNodes = static_cast<std::uint32_t>(Scene::kMostStillNodes - 1);
	return (part & kStillThingPart) != 0 ? part & ~(kLevelGroupPart | kNodes) : 0;
}

// A morphed draw's radius in its model's space: its model's bounds widened by each target's longest
// position delta times the absolute value of its weight, which holds whatever the weights, negative or
// past 1. The model's own radius for no weights.
float MorphedRadius(const Model &model, std::span<const float> weights);

// How far a stand-in (Scene::StandInComponent) has given way to what is drawn under it, kept from frame
// to frame: from 0, when it alone is drawn, to 1, when it is not. Between, what is under it draws the
// dither's values below that and it the rest, so that no pixel is of neither or of both.
struct StandIn
{
	float given{0.0f};

	// The meshes under it this frame, and whether every one of them could be drawn.
	std::size_t meshes{0};
	bool in{true};
};

// A transform's first three rows.
std::array<glm::vec4, 3> RowsOf(const glm::dmat4 &transform);

// A holder's rows to render space, and what is left of its place there past a float.
struct HolderRows
{
	std::array<glm::vec4, 3> rows{};
	glm::vec4 low{0.0f};
};
HolderRows RowsFrom(const glm::dvec3 &camera, const glm::dmat4 &world);

// Where a still thing's mesh node, the pose's transform, is drawn, to the bit wherever it is worked
// out: the pass has the same source (still_place.glsl).
glm::mat4 StillTransform(
    const HolderRows &holder, const Scene::StillPlace &thing, const glm::mat4 &node);

// What CollectDraws fills, kept from frame to frame, so ten thousand draws a frame are written into
// memory already in use rather than lists made again: the draws, and the lists it works in.
struct DrawCollection
{
	// A holder's still things of one model, and how many of its things come before them.
	struct Still
	{
		const Scene::StillModel *model{nullptr};
		std::size_t firstThing{0};
	};

	// A mesh to draw, or a holder's still things of one model, its model resolved, and its slots in
	// draws, from its first: a slot a mesh node of its rig's pose, for each thing, and one for a shape.
	struct Drawn
	{
		entt::entity entity{entt::null};
		const Scene::MeshComponent *mesh{nullptr};
		const ModelSet *set{nullptr};
		const Animation::SkeletonComponent *skeleton{nullptr};
		const glm::dmat4 *world{nullptr};
		Still still;

		// Of still things, to place each as the GPU does (still_place.glsl).
		HolderRows holder;
		std::size_t first{0};
		std::size_t slots{0};
		bool changesPlaces{false};
		glm::vec2 dither{0.0f, 1.0f};

		// What its draws have of its own and of what it is under (SceneDrawCommand).
		const Scene::ScreensComponent *screens{nullptr};
		const Scene::OutlineComponent *outline{nullptr};
		entt::entity outlineOwner{entt::null};
		std::uint8_t stencil{0};

		// Still things the GPU chooses (StillRenderer).
		bool byGpu{false};
	};

	// The frame's, but those of still things the GPU chooses.
	std::vector<SceneDrawCommand> draws;

	// The still things of one model each that are drawn, whichever way, in order.
	std::vector<Drawn> things;

	std::vector<entt::entity> entities;
	std::vector<const Scene::MeshComponent *> meshes;
	std::vector<const ModelSet *> sets;
	std::vector<Drawn> drawn;

	// The still models, whose holders and meshes are the first of entities and meshes, and a mesh of
	// each one's model, as the cache is asked by.
	std::vector<Still> stills;
	std::vector<Scene::MeshComponent> stillMeshes;

	// The stand-ins there are, by their entities; and for each mesh the one it is or is under, null for
	// neither, and whether it is under one.
	std::unordered_map<entt::entity, StandIn> standIns;
	std::vector<entt::entity> standInOf;
	std::vector<std::uint8_t> stoodInFor;

	// Whether each slot of draws was made, before the list is closed up.
	std::vector<std::uint8_t> made;
};

// Whether the GPU chooses among a holder's still things of a model, which then have no draws; none for
// null. What is inside an outline or a mask with its holder is the CPU's, and not asked about.
using StillChoice = std::function<bool(const DrawCollection::Drawn &)>;

// Draws that are no mesh's of the scene, after all those that are: how many, and each by its number,
// which the workers ask for.
struct DrawsAfter
{
	std::size_t count{0};
	std::function<SceneDrawCommand(std::size_t)> make;
};

// Every mesh the scene draws this frame into collection.draws, made camera-relative against the
// camera's position, with the model the cache has for it: a draw for each mesh node of a model file,
// and one for a shape. A mesh whose model is still loading is left out, and so is a model file's mesh
// until its rig has posed it (Scene::SceneUpdateSystem): the rig is what places each mesh within its
// file. The models are resolved through the cache (ModelCache::ResolveAll); each mesh's draws are then
// made on the workers, in the order the meshes are walked, whatever the threads. Before them come the
// still things (Scene::StillThingsComponent), a holder's in their arrays' order, each drawn as an
// entity of its model there, under the holder, would be. One that glows with a light does as that
// shines at the moment given. Of a stand-in and what is under it, the one is drawn or the other, or
// both by their shares of the dither, which move by at most fadeStep of it. The draws of `after` come
// last.
void CollectDraws(
    const entt::registry &registry, const glm::dvec3 &camera, const Scene::LightMoment &moment,
    float fadeStep, ModelCache &models, Jobs::WorkerPool &workers, DrawCollection &collection,
    const StillChoice &byGpu = {}, const DrawsAfter &after = {});

// What a mesh's glow, or a particle's, is scaled by for the light it goes with: rgb: the light's colour
// against the one the scene gives it, a: its share. As it is, for no light.
glm::vec4 GlowWith(
    const entt::registry &registry, entt::entity entity, const Scene::LightMoment &moment);

// The entity an emitter's particles are at rest in the frame of: the one it names, or its own when that
// has gone or is not placed.
entt::entity ParticleFrame(
    const entt::registry &registry, entt::entity entity,
    const Scene::ParticleEmitterComponent &emitter);

// Whether an entity is under a stand-in (Scene::StandInComponent), and not one itself.
bool StoodInFor(const entt::registry &registry, entt::entity entity);

// The deform pass's workgroup (deform.glsl).
inline constexpr std::uint32_t kDeformGroupSize = 64;

// The level an entity's level group wanted last frame, for the hysteresis: the entity's and the
// group's key, and the level.
struct GroupLevel
{
	std::uint64_t key{};
	std::uint32_t level{};
};

// Of each entity's, or still thing's, draws of one level group, authored levels of detail each a mesh
// of its own (Model::m_groupLods), leaves the one its distance picks: SelectLod over the group's errors
// at the bounds and scale of its finest member drawn, kept within the hysteresis band of the level it
// wanted last frame (last, sorted by key). Where that level's draw is missing, the nearest finer level
// drawn is left, or where none is, the finest drawn. The draw left takes the group's part
// (kLevelGroupPart); the others, which nothing then deforms or draws, are closed up, the rest kept in
// order. Debris, the last of the draws, is of no entity's group. chosen is what each group wanted,
// sorted by key.
void SelectAuthoredLevels(
    std::vector<SceneDrawCommand> &draws, const LodSelection &selection,
    std::span<const GroupLevel> last, std::vector<GroupLevel> &chosen);

// An entity's level of its authored levels (FinestDrawnLevels).
struct EntityLevel
{
	entt::entity entity{entt::null};
	std::uint32_t level{};
};

// For each entity with a level group's draw that SelectAuthoredLevels left, the finest level of those
// draws, sorted by entity: the level its control rigs evaluate at next frame, a DNA's level N being its
// meshes named _lod<N> (docs/characters.md, "RigLogic in the engine"). The finest, so no member drawn
// is posed by a coarser level than its own. Still things have no control rigs, and are passed by.
void FinestDrawnLevels(std::span<const SceneDrawCommand> draws, std::vector<EntityLevel> &levels);

// What every Vulkan device gives at least (the specification's required limits): groups in one
// dispatch along X (maxComputeWorkGroupCount[0]), and the bytes one storage buffer binding reaches
// (maxStorageBufferRange). The deform pass dispatches each draw along X and binds the frame's deformed
// vertices and its joint palette each whole, so it plans within both.
inline constexpr std::uint32_t kMinComputeGroups = 65'535;
inline constexpr std::uint64_t kMinStorageBufferRange = std::uint64_t{1} << 27;

// The most vertices one draw deforms, the frame's draws together, and their joints together.
inline constexpr std::uint32_t kMaxDeformDrawVertices = kMinComputeGroups * kDeformGroupSize;
inline constexpr auto kMaxDeformedVertices =
    static_cast<std::uint32_t>(kMinStorageBufferRange / sizeof(GpuDeformedVertex));
inline constexpr auto kMaxPaletteJoints =
    static_cast<std::uint32_t>(kMinStorageBufferRange / sizeof(glm::mat4));

// The size a frame buffer grows to for this many bytes, doubling from what it has so it seldom grows,
// but no further than a storage binding is sure to reach while the bytes asked for fit within it.
std::uint64_t GrownCapacity(std::uint64_t current, std::uint64_t bytes);

// How a skinned draw gave way to the geometry budget (docs/rendering.md, "The geometry budget").
enum class DeformGiveWay : std::uint8_t
{
	None,
	// It deforms, and is drawn at, a coarser level than it was given.
	Coarser,
	// It is drawn at rest.
	Rest,
};

// A draw's share of the deform pass (docs/characters.md, "The deform pass"): where its joint matrices
// start in the frame's skin palette, none for a draw without a skin; for a morphed draw, the shapes it
// weighs and where they start in the palette, in floats after its joints, each its target's index as
// bits and its weight, in target order, eight to a matrix's place; and where its deformed vertices
// start in the frame's and how many there are, those of the level it is drawn at
// (Model::DrawnVertices). No vertices for a draw at rest. And, for any draw whose pose weighs any of
// its wrinkle regions, deformed or not, one more than the first of the palette's matrices that hold
// those weights (kWrinkleMatrices).
struct DeformRange
{
	// The model whose vertices it deforms, null for a draw at rest.
	const Model *model{};
	bool skinned{false};
	// The shapes it weighs, none for a draw not morphed.
	std::uint32_t weighed{0};
	std::uint32_t firstJoint{0};
	std::uint32_t firstWeight{0};
	std::uint32_t firstVertex{0};
	std::uint32_t vertices{0};
	DeformGiveWay giveWay{DeformGiveWay::None};
	std::uint32_t wrinkles{0};
};

// Each deformed draw's range (SceneDrawCommand::Deformed), in draw order, its joint matrices appended
// to the palette and then its weighed shapes, those of a weight not 0, eight a matrix; every other
// draw's is empty. A draw that weighs no shape is not morphed. A morphed draw whose pose has not a
// weight for each of its model's targets (a pose of the rig before a reload) is not morphed, and drawn
// at rest if it is not skinned. Returns the deformed vertices of every draw together, at most
// maxVertices and kMaxDeformedVertices. Each draw deforms the level lods gives it; past the most, the
// draws give way farthest first, by the distance of their bounds' centre from the origin, the camera's
// in render space: each to coarser levels, down to its coarsest, its level in lods made coarser with
// it, then, farthest first again, to rest. A skinned draw is left at rest, its giveWay None, whose pose
// has fewer joints than its model's vertices name (a pose of the rig before a reload, for the frame
// until the new rig's), or which would take the draw or the frame past what every device takes
// (kMaxDeformDrawVertices, kMaxPaletteJoints). Then each draw's wrinkle regions' weights
// (Animation::MeshPose::regions), kWrinkleMatrices matrices' places each, for every draw that weighs
// any, while the palette has room; a draw past it is drawn without its wrinkles.
std::uint32_t PlanDeforms(
    const std::vector<SceneDrawCommand> &draws, std::span<std::uint32_t> lods,
    std::uint32_t maxVertices, std::vector<DeformRange> &ranges, std::vector<glm::mat4> &palette);

// deform.comp's push constants: a deformed draw's model's vertices, its morph targets (0 for a draw
// not morphed: Model::m_morphAddress) and its ranges (DeformRange), whether it is skinned, and the
// shapes it weighs.
struct DeformPushConstants
{
	VkDeviceAddress vertices{0};
	VkDeviceAddress morph{0};
	std::uint32_t vertexCount{0};
	std::uint32_t firstJoint{0};
	std::uint32_t firstVertex{0};
	std::uint32_t firstWeight{0};
	std::uint32_t skinned{0};
	std::uint32_t weighed{0};
};
static_assert(sizeof(DeformPushConstants) == 40);
static_assert(offsetof(DeformPushConstants, morph) == 8);
static_assert(offsetof(DeformPushConstants, vertexCount) == 16);
static_assert(offsetof(DeformPushConstants, firstVertex) == 24);
static_assert(offsetof(DeformPushConstants, firstWeight) == 28);
static_assert(offsetof(DeformPushConstants, skinned) == 32);
static_assert(offsetof(DeformPushConstants, weighed) == 36);

// The push constant block's bytes, which end at its last member, before the struct's tail.
inline constexpr std::uint32_t kDeformPushBytes =
    offsetof(DeformPushConstants, weighed) + sizeof(std::uint32_t);

// The floats a palette matrix's place holds (DeformRange::firstWeight).
inline constexpr std::uint32_t kWeightsPerPaletteMatrix = sizeof(glm::mat4) / sizeof(float);

// The palette matrices a wrinkled draw's region weights take, every draw alike, so wrinkles.glsl reads
// the most regions a material's masks name without reading past the draw's (DeformRange::wrinkles).
inline constexpr std::size_t kWrinkleMatrices = Geometry::kMaxWrinkleRegions / kWeightsPerPaletteMatrix;
static_assert(kWrinkleMatrices * kWeightsPerPaletteMatrix == Geometry::kMaxWrinkleRegions);

// A dispatch for each range that deforms, with the deform pipeline and its descriptor set already bound
// (the frame's, or a test's of the same two buffers). Each draw writes its own share of the deformed
// vertices alone, so none waits on another.
void RecordDeformDispatches(
    VkCommandBuffer commandBuffer, VkPipelineLayout layout, const std::vector<DeformRange> &ranges);

// A level of a model's that is none: of a draw not drawn, or not cross-fading from one.
inline constexpr std::uint32_t kNoLevel = std::numeric_limits<std::uint32_t>::max();

// When a draw that is whole from its first frame was first drawn: long enough ago for any fade.
inline constexpr double kShownWhole = -std::numeric_limits<double>::infinity();

// How far a draw first drawn at shown has faded in at now, both in seconds of presentation time, over
// a fade of seconds (docs/rendering.md, "Fading in what loads late"): 0 at its first frame, rising
// evenly to 1 once seconds have passed, and 1 always for a fade of 0.
float FadeIn(double shown, double now, float seconds);

// When a fade begun at since must have begun, at now, to be as far in over a fade of to seconds as it
// is over one of from: kShownWhole for a fade of 0, and since itself where it is not finite (one
// whole, or not begun).
double RetimeFade(double since, double now, float from, float to);

// A draw's change of level of detail (docs/rendering.md, "Fading in what loads late"): the level it
// draws, the one it is cross-fading from, kNoLevel for none, and the dither's value between them,
// fade: the level drawn takes the values below it, rising from start at changed till it is 1; or,
// for a change gone back, the values above it, falling from start till it is 0, so each level keeps
// its pixels as the change turns, the value the same to the bit at the turn.
struct LevelChange
{
	std::uint32_t drawn{kNoLevel};
	std::uint32_t from{kNoLevel};
	double changed{kShownWhole};
	float start{0.0f};
	float fade{1.0f};
	bool reversed{false};
};

// The draw's change this frame, given last frame's (a default one for a draw new, or whose levels are
// another model's), the level it would draw now, the finest its model has loaded, now, when a change
// begun now begins (now, or kShownWhole where it shows whole at once), the fade's seconds, and whether
// it is deformed. A level that changes cross-fades from the one drawn; one that goes back to the
// level being faded from keeps the pixels each draws, the fade run backwards; and a third waits, the
// pair drawn on, till the change under way is done, unless the level drawn is no longer loaded. A
// deformed draw, a frame shown whole and a fade of 0 change to the level at once.
LevelChange ChangeLevel(
    const LevelChange &last, std::uint32_t level, std::uint32_t finestLoaded, double now, double begins,
    float seconds, bool deformed);

// The dither's values an instance of a draw changing level draws, [from, to) (fade_in.glsl): of those
// the draw has faded in, below fadeIn, its new level those below the change's value between them
// (LevelChange::fade) and its old one, outgoing, the rest; the other way about for a change gone back.
struct DitherRange
{
	float from{0.0f};
	float to{1.0f};
};
DitherRange LevelRange(float fadeIn, float level, bool reversed, bool outgoing);

// The value between a level change's two levels at now: LevelChange::start moved by the share of
// seconds past since changed, up, or down for a change gone back, within 0 and 1.
float LevelBoundary(const LevelChange &change, double now, float seconds);

// The draw's entry in the frame's instance buffer: its transform and glow, where its deformed vertices
// start, its body's place in the frame's list of them (0 for none), its object ID, where its wrinkle
// regions' weights are and how far it has faded in.
GpuInstance PackInstance(
    const SceneDrawCommand &draw, const DeformRange &deform, std::uint32_t body, std::uint32_t objectId,
    float fadeIn);
} // namespace Jettison::Render
