#pragma once

#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

#include <jettison/render/FrameStats.h>
#include <jettison/render/GeometryBudget.h>
#include <jettison/resource/ResourceHandle.h>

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
// from too (Animation::ModelFile), uploaded by its loader's finish, reloaded when its file changes,
// and keyed on its virtual path. A procedural shape is made here on first use, keyed on its
// shape, colour and inner radius. Neither is keyed on an address, so a scene reload that frees one
// model and makes another where it was cannot be mistaken for the old one.
//
// A model that no frame has resolved for kModelIdleFrames is released while the scene runs, so a scene
// that spawns and removes entities of many different models does not fill the page pool with ones
// nothing draws (ReleaseUnresolved); a replaced scene releases the ones its new contents do not
// resolve at once.
//
// Nothing a frame in flight may read is freed on the spot. A model that a reload replaced, or that
// nothing draws any more, hands its buffers to a queue that waits out kFramesInFlight frames, and its
// own materials to the material cache's, which waits the same.
class ModelCache
{
  public:
	// How many frames a model goes unresolved before ReleaseUnresolved lets it go: five seconds at 60
	// frames a second, long enough that a layer hidden for a moment, or a model out of the scene for
	// one, is found loaded when it returns, and short enough that a pool of many models is not held by
	// the ones a scene dropped.
	static constexpr std::uint64_t kModelIdleFrames = 300;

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
	// where it is off, no page file is read, decoded or uploaded.
	void Init(bool meshlets, std::uint32_t poolSlots = 0, std::uint64_t budget = 0);

	// The model loader's finish: makes the buffers of every model of the set. When one throws, the set
	// is left with none, those the models before it made freed on the spot (no frame has drawn it, and
	// the resource manager never retires a set it refused), and the exception goes on.
	void Upload(ModelSet &models);

	// Releases every model and frees everything, queued or not: the device has to be idle.
	void Destroy();

	// The frame's start, after its fence, slot the frame's in flight: what was retired kFramesInFlight
	// frames before is no longer read by any submission, and is freed, and the slot's last feedback is
	// read (MeshletStreamer::BeginFrame).
	void BeginFrame(std::uint64_t frameNumber, std::uint32_t slot);

	// The meshlet pages read, placed and marked for the frame, once it is sure to be recorded; then
	// the frame's copies of them, before anything draws, and of the models' feedback, after
	// everything has (MeshletStreamer).
	void Stream();

	void RecordUploads(VkCommandBuffer commandBuffer) const;

	void RecordFeedback(VkCommandBuffer commandBuffer);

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
	// null while its file loads for the first time, and after it failed, which the resource manager
	// reports.
	const ModelSet *Resolve(const Scene::MeshComponent &mesh);

	// Releases every model that no Resolve or Prefetch has stamped for more than idleFrames frames:
	// with 0, every model this frame did not resolve, as after a scene reload, the ones the new scene
	// does not draw; called each frame with kModelIdleFrames, the ones nothing has asked for in a
	// while. A file's handle is released (so a load in flight is dropped, and a model another handle
	// keeps stays), and a shape retired.
	void ReleaseUnresolved(std::uint64_t idleFrames);

	// Asks for the mesh's model file now, as Resolve does, without drawing it, and once it is loaded
	// for the library materials its primitives bind (MaterialCache::Prefetch), and says whether it is
	// settled: loaded with them, or failed (which draws nothing, and the resource manager reports). A
	// shape is made as it is first resolved, so it is settled.
	bool Prefetch(const Scene::MeshComponent &mesh);

  private:
	struct FileModel
	{
		Resource::ResourceHandle<ModelSet> handle;
		std::uint64_t resolvedFrame{0};
	};
	struct ShapeModel
	{
		std::unique_ptr<ModelSet> models;
		std::uint64_t resolvedFrame{0};
	};
	struct Retired
	{
		std::uint64_t frame{0};
		Buffer vertexBuffer{};
		Buffer indexBuffer{};
		Buffer streamBuffer{};
		Buffer meshletBuffer{};
		std::vector<std::uint32_t> meshletSlots{};
	};

	// The models' buffers and own materials into the queues, as of this frame.
	void Retire(ModelSet &models);

	// Every model drawn now, a file's or a shape's.
	template <typename Function> void ForEachModel(Function function) const;

	void Free(Retired &retired);

	std::shared_ptr<DeviceContext> m_pDeviceContext;
	const Vfs::FileSystem &m_fileSystem;
	Resource::ResourceManager &m_resources;
	MaterialCache &m_materials;
	const std::uint32_t m_framesInFlight;

	// Ordered, so the models are planned in the same order however they were loaded.
	std::map<std::string, FileModel> m_files;
	std::map<std::string, ShapeModel> m_shapes;
	std::vector<Retired> m_retired;

	// Null where the meshlet path is off.
	std::unique_ptr<MeshletStreamer> m_pStreamer;
	std::uint64_t m_frame{0};

	// The geometry budget, the bytes its shares took at most, and each model's levels' wants by the
	// frame they are of (LevelUse's wanted and lastWant), forgotten as a model is retired.
	std::uint64_t m_budget{0};
	std::uint64_t m_peakBytes{0};
	std::unordered_map<const Model *, LevelUse> m_levelUse;
	std::uint64_t m_wantFrame{0};

	// Levels were loaded, or a model was added whose draws' wants are not known yet.
	bool m_levelsBusy{false};
	bool m_loaderRegistered{false};
};
} // namespace Jettison::Render
