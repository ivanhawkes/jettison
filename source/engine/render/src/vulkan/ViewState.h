#pragma once

#include <vulkan/vulkan.h>

#include <entt/entity/entity.hpp>
#include <glm/glm.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

#include "vulkan/DeviceContext.h"
#include "vulkan/Owned.h"
#include "vulkan/PlantRenderer.h"
#include "vulkan/SceneDraws.h"
#include "vulkan/ShaftGrid.h"
#include "vulkan/StillRenderer.h"
#include <jettison/math/Bounds.h>
#include <jettison/render/Camera.h>
#include <jettison/render/Clusters.h>
#include <jettison/render/Culling.h>
#include <jettison/render/DepthPyramid.h>
#include <jettison/render/DrawBatches.h>
#include <jettison/render/FrameData.h>
#include <jettison/render/MeshletCull.h>
#include <jettison/render/Particles.h>
#include <jettison/render/PostProcess.h>
#include <jettison/render/Shadows.h>
#include <jettison/render/Temporal.h>
#include <jettison/scene/Components.h>

namespace Jettison::Render
{
struct MaterialBinding;

// The frames the CPU writes ahead of the GPU, and so the turns a view's state is kept for.
inline constexpr std::uint32_t kViewTurns = 2;

// Set in an instance's draw index (ViewState::instanceDraws) for the level a draw is cross-fading from,
// which no frame's count of draws reaches.
inline constexpr std::uint32_t kOutgoingLevel = std::uint32_t{1} << 31;

struct Target
{
	Image image{};
	Owned<VkImageView> view;
};

// The post passes, each with its own set of the images it reads for each of a view's turns
// (Renderer::WritePostSets): a grade table replaced is named in a turn's own set while the frame before
// still reads the old one from its set, and the turns draw into one image and read the other.
enum PostSet : std::uint32_t
{
	kPostSsao,
	kPostSsaoHalfBlur,
	kPostSsaoBlur,
	kPostBloomDown,
	kPostBloomUp = kPostBloomDown + kBloomLevels,
	kPostOutlineSeed = kPostBloomUp + kBloomLevels - 1,
	// The flood's two targets, each read by the step after the one that wrote it.
	kPostFloodFromFirst,
	kPostFloodFromSecond,
	kPostOutlines,
	kPostTemporal,
	kPostShadowRays,
	kPostShadowChange,
	kPostShadowHistory,
	kPostShadowBlurAcross,
	kPostShadowBlur,
	kPostLampRays,
	kPostLampHistory,
	kPostLampBlurAcross,
	kPostLampBlur,
	kPostGlossyRays,
	kPostGlossyChange,
	kPostGlossyHistory,
	kPostGlossyBlurAcross,
	kPostGlossyBlur,
	kPostHaze,
	kPostLaidAcross,
	kPostLaidDown,
	kPostDepthOfFieldCircles,
	kPostDepthOfFieldTiles,
	kPostDepthOfField,
	kPostDepthOfFieldMix,
	kPostSweeps,
	kPostTileSweeps,
	kPostSweepTiles,
	kPostMotionBlur,
	kPostMotionBlurMix,
	kPostFlareBright,
	kPostFlareDiscs,
	kPostLensFlares,
	kPostFlaresUp,
	kPostOutput,
	kPostSetCount
};

// What a view draws into, and what it keeps there for its next frame.
struct Targets
{
	VkExtent2D extent{0, 0};

	// What the scene is drawn into, which the temporal resolve reads.
	Image sceneColour{};
	Owned<VkImageView> sceneColourView;

	// Depth and stencil: a view of both aspects to render with, and of the depth
	// alone for ambient occlusion to read.
	Image depth{};
	Owned<VkImageView> depthView;
	Owned<VkImageView> depthSampleView;

	// The frame's antialiased colour, which the post chain reads, one for each frame in flight: the
	// temporal resolve writes one and reads the other, the last frame's (Renderer::Hdr).
	std::array<Target, kViewTurns> hdr{};

	// The opaque surfaces with their mips, which the refractive draws read: made the first
	// time a frame has one (EnsureOpaqueCopy), so a scene that never refracts does not hold it, and
	// freed with the other targets.
	Image opaqueCopy{};
	Owned<VkImageView> opaqueCopyView;
	std::uint32_t opaqueCopyLevels{0};

	// The depth prepass's normals and object IDs.
	Target normals;
	Target objectIds;

	// The prepass's motion, and where the frame's surfaces were last
	// frame, a reversed depth a pixel (temporal_depths.comp).
	Target motion;
	Buffer lastDepths{};

	// The depth and stencil copied once the opaque pass ends, for the post passes to test against,
	// and a view of the stencil alone for them to read.
	Image depthCopy{};
	Owned<VkImageView> depthCopyView;
	Owned<VkImageView> stencilCopyView;

	// Its depth alone, which depth of field and the soft particles read.
	Owned<VkImageView> depthCopySampleView;

	// Ambient access, before and after its blur, and at half size (post.glsl's AoSeen) in place of the
	// first.
	Target access;
	Target halfAccess;
	Target halfAccessBlurred;
	Target accessBlurred;

	// The soft shadows': the frame's rays, the tiles about them, what each frame in flight leaves
	// for the next, as hdr does, and the mask the lit programs read, blurred across and then down.
	// The sun's passes are done with the first two and the mask blurred across before a lamp's take
	// them.
	Target shadowRays;
	Target shadowTiles;
	VkExtent2D shadowTilesExtent{0, 0};
	std::array<Target, kViewTurns> shadowHistory{};
	Target maskAcross;
	Target sunMask;

	// The same of a lamp's shadows, and which lamp each pixel's is.
	std::array<Target, kViewTurns> lamps{};
	std::array<Target, kViewTurns> lampHistory{};
	Target lampMask;

	// The glossy reflections': what is traced from each pixel and its weight; the frame's rays, in
	// as many of its image's texels as there are; and what each frame in flight leaves for the
	// next. What their blur leaves across, the image the resolve is about to write holds (Hdr).
	Target glossyPixels;
	Target glossyWeights;
	Target glossyRays;
	VkExtent2D glossyTilesExtent{0, 0};
	std::array<Target, kViewTurns> glossyTiles{};
	std::array<Target, kViewTurns> glossyLight{};
	std::array<Target, kViewTurns> glossySurfaces{};
	std::array<Target, kBloomLevels> bloom{};
	std::array<VkExtent2D, kBloomLevels> bloomExtents{};
	std::array<Target, 2> flood{};

	// Depth of field's blur, at half the frame's size, whose near field bloom's first level holds until
	// bloom takes it; the frame it is gathered from, with its circles; and how far the near field
	// reaches, by tiles.
	Target depthOfField;
	VkExtent2D depthOfFieldExtent{0, 0};
	Target lensCircles;
	Target lensTiles;
	VkExtent2D lensTilesExtent{0, 0};

	// How far the frame's surfaces sweep while the shutter is open, at half its size, and the longest
	// by tiles. Motion blur itself is drawn where depth of field's is, which is done with it.
	Target sweeps;
	Target tileSweeps;
	Target sweepTiles;
	VkExtent2D sweepTilesExtent{0, 0};

	// The lights that flare in the lens, those as discs, and the flares, each at the size of bloom's
	// third level.
	Target flareBright;
	Target flareDiscs;
	Target flares;
};

// What the CPU writes of a view for one frame, and what the GPU leaves the CPU of it: one a turn, so
// that nothing a submission in flight reads is rewritten.
struct ViewFrame
{
	Buffer constants{};

	// Each of the view's opaque instances as the last frame had it (GpuMotions); and the other
	// slot's deformed vertices as the set names them, the last frame's, which that slot's frame
	// grows (WriteMotions).
	Buffer motions{};

	// A still thing's the GPU chose, how far ambient occlusion's rays start off it (ssao.frag).
	Buffer stillLifts{};
	VkBuffer lastDeformed{VK_NULL_HANDLE};
	Buffer lights{};

	// The decals, a GpuDecalHead first, and the slabs of those a mirror's rays may meet, a
	// GpuDecalSlabs first.
	Buffer decals{};
	Buffer decalSlabs{};
	Buffer instances{};

	// The bodies with an atmosphere or rings (GpuBody).
	Buffer bodies{};

	// The particle emitters (GpuEmitter), from the view's camera.
	Buffer emitters{};

	// The outlines drawn this frame (GpuOutline).
	Buffer outlines{};
	VkDescriptorSet frameSet{VK_NULL_HANDLE};

	// The view the set names for the opaque copy: the copy's, or the split sum's table in its place
	// while there is no copy, which no draw of a frame without one reads.
	VkImageView opaqueCopyView{VK_NULL_HANDLE};

	// The sampler it names for water's tiles: their level's, or the shadow maps' while there are none.
	VkSampler waterTilesSampler{VK_NULL_HANDLE};

	// The cluster check: the grid and the index list as this slot's frame left them, and what
	// the CPU needs to assign the same lights. Pending from the frame that copied them out until
	// the slot's fence is next waited on.
	Buffer gridReadback{};
	Buffer indexReadback{};

	// The exposure this slot's frame had, for the frame's stats alone.
	Buffer exposureReadback{};
	bool exposurePending{false};
	bool checkPending{false};
	ClusterView checkView{};
	glm::mat3 checkViewMatrix{1.0f};
	std::vector<GpuLight> checkLights;

	// The meshlet check: a bit for each meshlet of each instance drawn by them, which the task
	// stage sets for one it keeps, and what the CPU needs to cull the same ones, each instance in
	// the view its batch drew it in. Pending from the frame that drew them until the slot's fence
	// is next waited on.
	struct MeshletCheckInstance
	{
		std::shared_ptr<const MeshletCullTables> tables;
		MeshletInstance instance;
		std::uint32_t view{0};
		std::uint32_t firstBit{0};
	};
	Buffer meshletKept{};
	bool meshletCheckPending{false};

	std::array<GpuMeshletView, kMeshletViews> meshletCheckViews{};
	std::vector<MeshletCheckInstance> meshletCheckInstances;
	std::uint32_t meshletCheckWords{0};

	// The meshlets the task stage kept and their triangles, by view (MeshletCounts), counted on
	// the device for the frame's stats and read once the slot's fence is next waited on.
	Buffer meshletCounts{};
	bool meshletCountsPending{false};

	// The depth pyramid this slot's frame builds, which the next frame's reads as the last's. Made
	// with the targets, where the meshlet path is on.
	Buffer pyramid{};
};

// A view of the scene, as Renderer draws it: what is held of it from frame to frame, its histories,
// the levels its draws are at and the images it draws into; and what is planned of the frame before
// any of it is recorded. What all views share is the renderer's: the scene's models and materials, the
// deformed vertices, the structures rays are traced against, the particles and their step, the shadow
// maps, which one view after another draws, and the probes (docs/rendering.md, "Views").
struct ViewState
{
	static constexpr double kNotShown = std::numeric_limits<double>::quiet_NaN();
	struct EntityLod
	{
		std::uint64_t key{};

		// The model drawn, by its Model::m_serial, so a part whose place now draws another model (a
		// mesh node added or reordered, the entity given another model) starts afresh; 0 for a level
		// group's draw, whose model is its level's.
		std::uint64_t model{};
		std::uint32_t level{kNoLevel};
		double shown{kShownWhole};

		// The level drawn, the one cross-faded from, and the model whose levels they are, by its
		// serial, which a level group's draw changes as its level does.
		LevelChange change{};
		std::uint64_t drawnModel{};

		// Its place in the frame's draws.
		std::uint32_t place{};
	};

	struct LastView
	{
		CameraView camera;
		entt::entity entity{entt::null};
		glm::mat4 projection{1.0f};
	};

	struct PyramidCamera
	{
		CameraView camera;
		glm::mat4 projection{1.0f};
	};

	// What the culling is held still by, from the frame it began in: that frame's view, and the pyramid
	// it built, in the slot of its turn, none where it built none (docs/rendering.md, "The culling held
	// still").
	struct Held
	{
		HeldCulling from;
		bool begins{true};
		std::optional<PyramidCamera> pyramid{};
		std::uint32_t pyramidTurn{0};
	};
	std::optional<Held> held;

	// Of a view that draws onto a screen (Scene::ScreenCameraComponent), the screen; null for the
	// window's, and for that of its second half. Its camera, and that as this frame has it.
	Scene::ScreenHandle screen;
	bool half{false};
	entt::entity camera{entt::null};
	CameraView cameraView;

	// When it was last drawn, by the presentation's clock and by the renderer's count of frames, and
	// the seconds since, which are the frame's for the window's view.
	std::optional<double> drawnAt;
	std::uint64_t drawnFrame{0};
	double seconds{0.0};

	// What it has of what costs the most, where the device has it: all of it, for the window's.
	bool reflections{true};
	bool softShadows{true};
	bool ambientOcclusion{true};

	// The screens its draws show, by their elements of the texture table.
	std::vector<std::uint32_t> seenScreens;

	// Whether a draw first drawn this frame is whole (Renderer::Render).
	bool frameShowsWhole{false};

	ViewFrame &Frame()
	{
		return frames[turn];
	}

	// How many times it has been drawn, over kViewTurns: which of its frames, its sets and its
	// histories this frame writes, the others being the last frame's.
	std::uint32_t turn{0};
	std::array<ViewFrame, kViewTurns> frames{};
	Targets targets;

	// Its frame sets and its post sets are freed with it.
	Owned<VkDescriptorPool> descriptorPool;
	std::array<std::array<VkDescriptorSet, kPostSetCount>, kViewTurns> postSets{};

	// A turn's output set names tables replaced since its frame last ran.
	std::array<bool, kViewTurns> gradeSetStale{};

	// The still things and the plants, chosen by its camera.
	std::unique_ptr<StillRenderer> pStills;
	std::unique_ptr<PlantRenderer> pPlants;

	// Its draws, whose lists are kept from frame to frame.
	DrawCollection drawCollection;

	// How the frame's still things are tested, by the camera's view and each shadow map's that may have
	// any; and the instances they have, the CPU's first, then the camera's, then the maps'.
	std::vector<StillRenderer::View> stillViews;
	std::uint32_t stillInstances{0};
	std::uint32_t stillCasters{0};

	// Whether this frame's cascades have anything to draw: a scene with no sun clears them only. And
	// the first of them drawn, the close map alone in a frame that traces.
	bool frameShadows{false};
	std::uint32_t frameFirstMap{0};
	SunShadows frameCascades{};

	// The way to the sun, zero for none; whether a local light near enough casts shadows; whether the
	// frame's shadows are traced, which its lit programs that trace are drawn for even with none to
	// cast, where they trace reflections; whether those are, and its ambient occlusion; and what each
	// was by last, as it was logged.
	glm::dvec3 frameTowardsSun{0.0};
	bool frameLightsCast{false};
	bool frameRayShadows{false};
	bool frameRayOcclusion{false};
	bool frameRayReflections{false};

	// Whether the sun's traced shadows are soft in this frame, which has to have the last one's images:
	// one that has not is hard; and whether the last frame left theirs.
	bool frameSoftShadows{false};
	bool lastSoftShadows{false};

	// The same of the local lights', and whether one that lights the view casts and has a size.
	bool frameLampsSized{false};
	bool frameSoftLamps{false};
	bool lastSoftLamps{false};

	// The same of the glossy reflections, which a frame that draws nothing with one has not either.
	bool frameGlossy{false};
	bool lastGlossy{false};

	// Whether the frame shows any haze (docs/rendering.md, "Haze"), the scene's or a body's air over
	// what stands in it; and whether it has the second.
	bool frameHaze{false};
	bool frameAir{false};

	// Whether its camera is in water.
	bool frameUnderwater{false};

	// The grid its haze is lit in, null where none is (docs/rendering.md, "Light shafts"); whether the
	// frame lights it; and, for the next frame to go on from, the way from the space it goes by to the
	// clip space it was seen in, and whose space that is, null for the world's.
	std::unique_ptr<ShaftGrid> pShafts;
	bool frameShafts{false};
	entt::entity shaftsGoBy{entt::null};
	glm::dmat4 shaftsClip{1.0};
	ShaftsPush shaftsPush;

	// This frame's view, each draw's level of detail and the planets that hide what is behind them;
	// the batches the view and each cascade draw, whose instances are runs of the frame's instance
	// buffer.
	Frustum frameFrustum{};

	// What the view draws is chosen by this frustum, in render space, and as from LodSelection::from:
	// the frame's own, but while the culling is held.
	Frustum chosenFrustum{};
	LodSelection frameLods{};
	std::vector<std::uint32_t> drawLods;

	// How many of its model's coarsest levels each draw wants: those down to the level it would take
	// were every level loaded, which it is drawn at the finest loaded of (Model::FinestLoaded).
	std::vector<std::uint32_t> drawWants;

	// Whether each draw is drawn by meshlets this frame (WriteInstances).
	std::vector<bool> drawMeshlets;

	// Each draw by meshlets with a double-sided material, which culls none of its meshlets by their
	// cones; and each just out of the view, which only asks for its pages (PagesAhead).
	std::vector<bool> drawBothFaces;
	std::vector<bool> drawAhead;

	// Each draw's key (its entity and part, DrawKey), the level it wanted and when it was first drawn,
	// this frame and last, by the draw's place, kNoLevel for a draw that is not drawn, so a draw keeps
	// its level inside the hysteresis band (SelectLod) and fades in from its first frame (FadeIn); the
	// level it drew, and the one it is cross-fading from and since when, so a change of level fades
	// too; and last frame's sorted by key, made only when the draws moved. Cleared with a replaced
	// scene, whose entities are others.
	std::vector<EntityLod> entityLods;
	std::vector<EntityLod> lastEntityLods;
	std::vector<EntityLod> sortedLastLods;

	// The level each entity's level group wanted, this frame and last, sorted by key, so a group keeps
	// its level inside the hysteresis band (SelectAuthoredLevels). Cleared with a replaced scene.
	std::vector<GroupLevel> groupLevels;
	std::vector<GroupLevel> lastGroupLevels;

	// The finest level each entity's level groups were drawn at this frame (FinestDrawnLevels).
	std::vector<EntityLevel> drawnLevels;

	// Each draw's entry last frame, its level kNoLevel and when it was first drawn NaN where it was not
	// drawn or is found by key, and whether it is found by key: SelectLods' own, kept so the workers
	// rather than the caller first write them.
	std::vector<EntityLod> previousLods;
	std::vector<std::uint8_t> lodsMoved;

	// Temporal anti-aliasing: what the last frame was
	// seen by, its scene's camera and the projection without its jitter, none where there is nothing to
	// follow on from (a new scene, new targets); each of its draws' transforms, bounds and deformed
	// vertices, by EntityLod::place; whether this frame has a history, and the last one's clock was
	// held; the frame's place in the jitter's sequence, and the jitter.
	std::optional<LastView> lastView;
	LastView frameView;
	std::vector<glm::mat4> lastTransforms;
	std::vector<Math::DSphere> lastBounds;

	// Whether each emitter is drawn over the frame the resolve made (TakeOutParticleLight), whether any
	// is, and whether each turn's sets have the passes after read what they are drawn over
	// (PresentFrom).
	std::vector<std::uint8_t> lightAlone;
	bool frameParticleLight{false};
	std::array<bool, kViewTurns> fromSceneColour{};
	std::vector<DeformRange> lastDeforms;
	bool frameHistory{false};
	bool lastHeld{true};

	// How the camera last went from one frame to the next, none since it was cut. And whether the last
	// frame's images are there to be read, as they are over a cut too, where no surface's motion leads
	// into them (GpuInstanceMotion::frames): what is made of them each frame begins again there, and is
	// not left out for a frame.
	std::optional<CameraStep> lastStep;
	bool lastImages{false};

	// Whether the frame before was a cut too: a camera that goes as fast as one is cut in each.
	bool lastCut{false};

	// Whether this frame is the first of a shot (Renderer::NoteCut).
	bool frameCut{false};

	// The share of the frame its shutter is open for, 0 where nothing is blurred by its motion, and how
	// strongly lights flare in its lens.
	float shutter{0.0f};
	float flares{0.0f};

	// Whether it ran into both this frame and the last.
	bool clockRuns{false};
	std::uint32_t jitterIndex{0};
	glm::vec2 jitter{0.0f};

	// The targets were made this frame, undefined, and its commands put the history in the layout the
	// resolve reads it in.
	bool historyFresh{false};

	// How far each draw has faded in this frame (FadeIn), in draw order.
	std::vector<float> drawFades;

	// The level each draw drawn indexed is cross-fading from, kNoLevel for none, and how far its new
	// level has faded in over it (FadeIn): the new level draws that share of the dither's values, and
	// the old one the rest (LevelRange).
	std::vector<std::uint32_t> drawFromLods;
	std::vector<float> drawLevelFades;

	// How far each draw by meshlets has cross-faded its model's cut (Model::m_meshletFade): 1 for one
	// whose materials do not leave out the faded pixels, and for a draw drawn indexed.
	std::vector<float> drawCutFades;

	// Each draw's share of the deform pass this frame, in draw order.
	std::vector<DeformRange> deformRanges;

	// Those of them that are its own, and not the window's view's (Renderer::ShareDeforms).
	std::vector<DeformRange> ownDeforms;
	std::vector<HorizonOccluder> occluders;

	// What it and each shadow map draw, whose instances are runs of the frame's instance buffer.
	std::vector<DrawBatch> viewBatches;
	std::array<std::vector<DrawBatch>, kShadowMaps> shadowBatches;
	std::vector<std::uint32_t> instanceDraws;

	// How many of them are the view's, its transparent draws' among them, which are the first; and
	// whether any of those is an opaque material's fringe (MaterialBinding::fringePipeline).
	std::size_t viewInstances{0};
	bool frameFringes{false};

	// The transparent draws and the emitters in view, back to front.
	std::vector<SortedBatch> transparentBatches;

	// Whether this frame leaves out the meshlets it hides, having any in view; the pyramids' layout,
	// for the targets' size; and the camera and projection that drew the last frame's pyramid, none
	// where it built none.
	bool frameOcclusion{false};
	PyramidLayout pyramidLevels{};
	std::optional<PyramidCamera> lastPyramid;

	// What this frame runs: the prepass (asked for, or for ambient occlusion or an outline), ambient
	// occlusion, and the outlines and the glows among them.
	bool frameAmbientOcclusion{false};
	bool frameGlows{false};

	// The outlines of the draws the view keeps, by the entity that has each, and each draw's index
	// among them, or kMaxOutlines for none.
	std::vector<GpuOutline> outlineScratch;
	std::vector<entt::entity> outlineOwners;
	std::vector<std::uint32_t> drawOutlines;

	// The emitters from its camera, and those of them in view that are sorted, by index.
	std::vector<EmitterDraw> emitterDraws;
	std::vector<std::uint32_t> sortedEmitters;

	// The cluster grid: each cluster's view-space bounds, its offset and count into the index list,
	// and the list, its allocator first. Device-local, shared by the frames in flight.
	Buffer clusterBounds{};
	Buffer clusterGrid{};

	// The exposure and its metering (GpuExposure), which every frame hands on to the next.
	Buffer exposure{};
	Buffer lightIndices{};

	// What the bounds were built for, empty until they are; and this frame's grid.
	std::optional<ClusterView> clusterBoundsView;
	ClusterView frameClusterView{};
	std::vector<GpuLight> lightScratch;

	// Each cluster's decals (decals.glsl's DecalClusters), and how many are in view.
	Buffer decalClusters{};
	std::uint32_t frameDecals{0};

	// The lights a reflection's hits are lit by, in view or not, which follow the view's in the light
	// list.
	std::vector<GpuLight> mirroredLights;

	// How much each of the scene's lights gave last frame and gives now, in the order they are walked,
	// and whether one in view has come on, gone out or changed as sharply since, so that no pixel holds
	// what it lit (temporal.frag).
	std::vector<std::pair<entt::entity, float>> lastLightGives;
	std::vector<std::pair<entt::entity, float>> lightGives;
	bool frameLightJumped{false};

	// The bodies with air or rings, and each draw's entry among them, one more than its index, 0 for
	// none.
	std::vector<GpuBody> bodyScratch;
	std::vector<std::uint32_t> drawBodies;

	// The frame's meshlet check bits' address, which each meshlet draw pushes; 0 when it is off.
	VkDeviceAddress meshletKeptAddress{0};

	// The depth prepass's run of them, after the other passes', a second run of meshletCheckWords, so
	// a meshlet one pass dropped and the other kept is not hidden by the other's bit.
	VkDeviceAddress meshletPrepassKeptAddress{0};

	// The frame's meshlet counts' address, which the opaque and shadow passes' meshlet draws push.
	VkDeviceAddress meshletCountsAddress{0};

	// Each draw's named material (null for the model's own).
	std::vector<const MaterialBinding *> drawMaterials;

	// Whether something traces in this frame, whether it has a refractive draw, and whether what is
	// transparent has a pass of its own without one: the plan it runs (Renderer::Plans).
	bool frameRays{false};
	bool frameRefraction{false};

	// Whether some of its refractive draws' rays are laid at half the size, where it has shadows by
	// rays (Renderer::RecordLaidRays).
	bool frameLaidRays{false};
	bool frameSoft{false};

	// The opaque copy was made this frame, undefined, and its first frame's commands put it in the
	// layout its readers sample (EnsureOpaqueCopy).
	bool opaqueCopyFresh{false};

	// The part of the frame this one's refractive draws read of the copy, in pixels, its least corner
	// and its greatest; and whether one of them reads its smaller levels, as rough glass does.
	glm::ivec4 opaqueCopyArea{0};
	bool opaqueCopyLeveled{false};

	// The scene's exposure as the last frame had it, and whether this frame's light is metered for the
	// next's.
	std::optional<Scene::ExposureComponent> sceneExposure;
	bool frameMeters{false};

	// Whether a cut's shot has yet to have its exposure from its own light: from the cut's frame until
	// one that follows on from what it was metered at.
	bool exposureUnsettled{false};
};
} // namespace Jettison::Render
