#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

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
// Nothing a frame in flight may read is freed on the spot. A model that a reload replaced, or that no
// scene draws any more, hands its buffers to a queue that waits out kFramesInFlight frames, and its
// own materials to the material cache's, which waits the same.
class ModelCache
{
  public:
	// The files are the resource manager's, which the loader reads each model's page file from
	// beside its GLB (ReadModelMeshlets).
	ModelCache(
	    std::shared_ptr<DeviceContext> pDeviceContext, const Vfs::FileSystem &files,
	    Resource::ResourceManager &resources, MaterialCache &materials, std::uint32_t framesInFlight);

	ModelCache(const ModelCache &) = delete;

	ModelCache &operator=(const ModelCache &) = delete;

	// Registers the model loader, so a renderer is made once per resource manager. The model file's
	// own loader is the animation module's (Animation::RegisterRigLoader), registered before a model
	// is first resolved. Where the meshlet path is on, it makes the streamer, whose page pool has
	// poolSlots slots (0 for the default), which the models' pages stream into; where it is off, no
	// page file is read, decoded or uploaded.
	void Init(bool meshlets, std::uint32_t poolSlots = 0);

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

	// Whether meshlet pages the view wants are being read, or wait to be asked for.
	bool Streaming() const;

	// The models the mesh draws this frame, one for each of its file's meshes, or one for a shape:
	// null while its file loads for the first time, and after it failed, which the resource manager
	// reports.
	const ModelSet *Resolve(const Scene::MeshComponent &mesh);

	// Releases every model this frame did not resolve: after a scene reload, the ones the new scene
	// does not draw.
	void ReleaseUnresolved();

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

	void Free(Retired &retired);

	std::shared_ptr<DeviceContext> m_pDeviceContext;
	const Vfs::FileSystem &m_fileSystem;
	Resource::ResourceManager &m_resources;
	MaterialCache &m_materials;
	const std::uint32_t m_framesInFlight;

	std::unordered_map<std::string, FileModel> m_files;
	std::unordered_map<std::string, ShapeModel> m_shapes;
	std::vector<Retired> m_retired;

	// Null where the meshlet path is off.
	std::unique_ptr<MeshletStreamer> m_pStreamer;
	std::uint64_t m_frame{0};
	bool m_loaderRegistered{false};
};
} // namespace Jettison::Render
