#pragma once

#include <cstdint>
#include <map>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <tuple>
#include <unordered_map>
#include <vector>

#include <jettison/jobs/WorkerPool.h>
#include <jettison/render/FrameStats.h>
#include <jettison/render/GeometryBudget.h>
#include <jettison/resource/ResourceManager.h>

#include "vulkan/DeviceContext.h"
#include "vulkan/MeshletStreamer.h"
#include "vulkan/Model.h"

namespace Jettison::Resource
{
class ResourceManager;
}
namespace Jettison::Scene
{
struct MeshComponent;
}
namespace Jettison::Vfs
{
class FileSystem;
}

namespace Jettison::Render
{
class MaterialCache;

// The models a scene draws, by what the scene names (Scene::MeshComponent). A model file is a
// resource: made on the I/O worker from the file's one parse, which the scene's rig of it is made
// from too (Geometry::GltfFile), uploaded by its loader's finish, reloaded when its file changes,
// and keyed on its virtual path. A procedural shape is made here on first use, keyed on its
// shape, colour and inner radius. Neither is keyed on an address, so a scene reload that frees one
// model and makes another where it was cannot be mistaken for the old one.
//
// A model that no frame has resolved for kModelIdleFrames is idle: it stays loaded, as the camera
// may turn back to it, until memory needs its room. Then the idle ones go, the longest unresolved
// first (EvictIdle): for a model whose pinned pages the page pool has no free slots for, for pages
// the view wants that the pool has no room for, and while the budget's fixed share is over the
// budget. A replaced scene releases the ones its new contents do not resolve at once
// (ReleaseUnresolved).
//
// Nothing a frame in flight may read is freed on the spot. A model that a reload replaced, or that
// nothing draws any more, hands its buffers to a queue that waits out kFramesInFlight frames, and its
// own materials to the material cache's, which waits the same.
class ModelCache
{
  public:
	// How many frames a model goes unresolved before it is idle, and memory may take it back: five
	// seconds at 60 frames a second, so a model drawn a moment ago is never what makes room.
	static constexpr std::uint64_t kModelIdleFrames = 300;

	// The models given finer levels in one frame, each packed and copied by the frame: a cluster of
	// ground comes in with sixteen models at once, and all of their levels together would make it late.
	static constexpr std::uint32_t kModelsGrownAFrame = 4;

	// The files stood in for that are let go in one frame, once unused: a cut leaves some hundreds.
	static constexpr std::size_t kFilesReleasedAFrame = 16;

	// The files are the resource manager's, which the loader reads each model's page file from
	// beside its GLB (ReadModelMeshlets).
	ModelCache(
	    std::shared_ptr<DeviceContext> pDeviceContext, const Vfs::FileSystem &files,
	    Resource::ResourceManager &resources, MaterialCache &materials, std::uint32_t framesInFlight);

	ModelCache(const ModelCache &) = delete;

	ModelCache &operator=(const ModelCache &) = delete;

	// Registers the model loader, so a renderer is made once per resource manager. The model file's
	// own loader is the animation module's (Animation::RegisterRigLoader), registered before a model
	// is first resolved. What the models hold on the device is within budget bytes (0 for
	// kDefaultGeometryBudget): where the meshlet path is on, it makes the streamer, whose page pool has
	// poolSlots slots, or kMeshletPoolShare of the budget for 0, which the models' pages stream into;
	// where it is off, no page file is read, decoded or uploaded. A model's embedded base-colour images
	// are decoded as it loads, for the material cache's transcode target, so the material cache's Init
	// comes first. With opacity its models have the bakes beside their files (ReadModelOpacity).
	void Init(
	    bool meshlets, std::uint32_t poolSlots = 0, std::uint64_t budget = 0, bool opacity = false);

	// The model loader's finish: makes the buffers of every model of the set, the file at path's,
	// first evicting idle models other than that file's while the page pool has no free slots for
	// their pinned pages. When one throws, the set is left with none, those the models before it made
	// freed on the spot (no frame has drawn it, and the resource manager never retires a set it
	// refused), and the exception goes on. Once they are made, their base-colour images are placed
	// (MaterialCache::PlaceBaseColors).
	void Upload(ModelSet &models, std::string_view path = {});

	// Releases every model and frees everything, queued or not, once no frame in flight reads any of
	// it: its owner (Renderer) waits for the device first.
	~ModelCache();

	// The frame's start, after its fence, slot the frame's in flight: what was retired kFramesInFlight
	// frames before is no longer read by any submission, and is freed, and the slot's last feedback is
	// read (MeshletStreamer::BeginFrame); then the meshlets of models uploaded when the pool had no
	// room for their pinned pages are placed where the slots freed now make it (Model::PlaceMeshlets):
	// a reload's, whose previous revision held its slots until it was retired after the upload.
	void BeginFrame(std::uint64_t frameNumber, std::uint32_t slot);

	// The meshlet pages read, placed and marked for the frame, once it is sure to be recorded; then
	// the frame's copies of them, before anything draws, and of the models' feedback, after
	// everything has (MeshletStreamer), at now in seconds of presentation time, a model whose cut
	// changes cross-fading over fadeSeconds.
	void Stream(double now, float fadeSeconds);

	// Each cut's cross-fade under way placed back in time for a fade of to seconds in place of from
	// (MeshletStreamer::RetimeFades).
	void RetimeFades(double now, float from, float to);

	void RecordUploads(VkCommandBuffer commandBuffer) const;

	void RecordFeedback(VkCommandBuffer commandBuffer);

	// The slot's last feedback read now, its fence waited on, rather than as its next frame begins
	// (MeshletStreamer::ReadFeedback).
	bool ReadFeedback(std::uint32_t slot);

	// Whether the last frame drew coarser than its view asked for, of indexed levels.
	bool WantsLevels() const;

	// Whether meshlet pages the view wants are being read, or wait to be asked for, or models' indexed
	// levels are loading.
	bool Streaming() const;

	// That the frame's draws want the model's coarsest n levels (Model::LevelsLoaded), drawing it on
	// the indexed path.
	void WantLevels(const Model &model, std::uint32_t levels);

	// The models' levels loaded and unloaded for what the last frame's draws wanted, within the budget
	// (PlanLevels), with otherBytes of it the deformed vertices'; once the frame is sure to be
	// recorded, before its draws are chosen. The buffers replaced wait out the frames in flight.
	void LoadLevels(std::uint64_t otherBytes);

	// The budget and its shares, into the frame's stats.
	void ReportShares(FrameStats &stats) const;

	// The budget's fixed share but the deformed vertices: the page pool, the meshlet buffers and each
	// model's coarsest level, which no model gives up.
	std::uint64_t FixedBytes() const;

	// The models the mesh draws this frame, one for each of its file's meshes, or one for a shape:
	// null while its file loads for the first time, and its library materials with their textures
	// (MaterialCache::Prefetch), so it is first drawn whole and fades in as one, and after it failed,
	// which the resource manager reports.
	const ModelSet *Resolve(const Scene::MeshComponent &mesh);

	// What Resolve gave of late, asking for nothing: null for what no frame has drawn.
	const ModelSet *Loaded(const Scene::MeshComponent &mesh) const;

	// Resolve for many meshes, into sets in their order: the files' models already asked for are
	// found on the workers, and the rest resolved on the calling thread, which may load them. A mesh
	// marked in stoodInFor, which may be empty for none, is drawn whole or not at all: null too for one
	// a material or a texture of which failed. Its model is let go with its materials as soon as no
	// frame resolves it (Scene::StandInComponent).
	void ResolveAll(
	    std::span<const Scene::MeshComponent *const> meshes, std::span<const ModelSet *> sets,
	    Jobs::WorkerPool &workers, std::span<const std::uint8_t> stoodInFor = {});

	// Releases every model this frame did not resolve or prefetch, as after a scene reload, the ones
	// the new scene does not draw. A file's handle is released (so a load in flight is dropped, and a
	// model another handle keeps stays), and a shape retired.
	void ReleaseUnresolved();

	// Asks for the mesh's model file now, as Resolve does, without drawing it, and once it is loaded
	// for the library materials its primitives bind (MaterialCache::Prefetch), and says whether it is
	// settled: loaded with them, or failed (which draws nothing, and the resource manager reports). A
	// shape is made as it is first resolved, so it is settled. The mesh's own material is asked for
	// from the first, and is to settle too, but for a settled run (MaterialCache::Settled). One that is
	// stood in for is let go when nothing asks for it, drawn by then or not.
	bool Prefetch(const Scene::MeshComponent &mesh, bool stoodInFor = false);

  private:
	struct FileModel
	{
		Resource::Held<ModelSet> handle;
		std::uint64_t resolvedFrame{0};

		// Its library materials and their textures have loaded or failed, once; a reload that names
		// others draws its model's own for a primitive until they have.
		bool materialsSettled{false};

		// It comes and goes with a stand-in (ResolveAll), and one of its materials failed.
		bool stoodInFor{false};
		bool broken{false};
	};
	struct ShapeModel
	{
		std::unique_ptr<ModelSet> models;
		std::uint64_t resolvedFrame{0};
	};
	// Drawn last by frame, so freed by the BeginFrame whose slot's fence says frame is done.
	struct Retired
	{
		std::uint64_t frame{0};
		Buffer vertexBuffer{};
		Buffer indexBuffer{};
		Buffer streamBuffer{};
		Buffer meshletBuffer{};
		std::vector<std::uint32_t> meshletSlots{};
	};

	// The file's models, once its library materials have settled (Prefetch), else null: held until
	// then, once.
	const ModelSet *Settled(FileModel &file);

	// Whether the library materials the set's primitives bind, and their textures, have loaded or
	// failed (MaterialCache::Prefetch), asking for them where they have not.
	bool MaterialsIn(const ModelSet &set);

	// Whether one of those materials, or a texture of one, failed.
	bool MaterialsFailed(const ModelSet &set) const;

	// Releases the models stood in for that the last frame did not resolve, and the library materials
	// only they bind.
	void ReleaseStoodInFor();

	// The models' buffers and own materials into the queues, as of this frame.
	void Retire(ModelSet &models);

	// Releases the idle model unresolved the longest, as ReleaseUnresolved does, but not the file at
	// keep: false when there is none.
	bool EvictIdle(std::string_view keep = {});

	// The meshlet slots retired, free once no frame in flight reads them.
	std::uint32_t RetiredSlots() const;

	// Every model drawn now, a file's or a shape's.
	template <typename Function> void ForEachModel(Function function) const;

	// The retired model's meshlet slots given back to the streamer; its buffers go with it.
	void Free(Retired &retired);

	std::shared_ptr<DeviceContext> m_pDeviceContext;
	const Vfs::FileSystem &m_fileSystem;
	Resource::ResourceManager &m_resources;
	MaterialCache &m_materials;
	const std::uint32_t m_framesInFlight;

	// Ordered, so the models are planned in the same order however they were loaded.
	std::map<std::string, FileModel> m_files;

	// ResolveAll's file for each mesh, kept so the workers rather than the caller first write it.
	std::vector<FileModel *> m_found;

	// By shape, colour and, of a ring, inner radius: compared for every one drawn, each frame. By the
	// shape's name, not its number: LoadLevels takes them in this order, which the probes' light shows.
	std::map<std::tuple<std::string_view, float, float, float, float>, ShapeModel> m_shapes;
	std::vector<Retired> m_retired;

	// The models whose meshlets wait for room in the pool (Model::MeshletsWaiting), in upload order.
	std::vector<Model *> m_waiting;

	// Null where the meshlet path is off.
	std::unique_ptr<MeshletStreamer> m_pStreamer;
	std::uint64_t m_frame{0};

	// The geometry budget, the bytes its shares took at most, and each model's levels' wants by the
	// frame they are of (LevelUse's wanted and lastWant), forgotten as a model is retired.
	std::uint64_t m_budget{0};
	std::uint64_t m_peakBytes{0};
	std::unordered_map<const Model *, LevelUse> m_levelUse;
	std::uint64_t m_wantFrame{0};

	// The models whose levels would not load, each kept at what it has until the frame given.
	std::unordered_map<const Model *, std::uint64_t> m_levelsHeld;

	// Levels were loaded, or a model was added whose draws' wants are not known yet.
	bool m_levelsBusy{false};
	bool m_loaderRegistered{false};
};
} // namespace Jettison::Render
