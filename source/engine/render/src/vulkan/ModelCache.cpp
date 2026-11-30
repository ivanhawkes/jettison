#include "vulkan/ModelCache.h"

#include <algorithm>
#include <cstddef>
#include <exception>
#include <memory>
#include <string>
#include <utility>

#include <jettison/animation/ModelFile.h>
#include <jettison/core/Log.h>
#include <jettison/render/Procedural.h>
#include <jettison/resource/ResourceManager.h>
#include <jettison/scene/Components.h>

#include "vulkan/MaterialCache.h"

namespace Jettison::Render
{
namespace
{
constexpr Core::Category kRender{"render"};

// The page pool's slots unless the renderer is given others, at kMeshletSlotBytes each 129 MiB: the
// cooked test content's 13 page files together are 14.5 MB encoded. Until the geometry budget (J43)
// sizes it.
constexpr std::uint32_t kMeshletPoolSlots = 1024;

// One model per shape and colour, shared by every entity that asks for it, as a model file is.
std::string ShapeKey(const Scene::MeshComponent &mesh)
{
	std::string key = "procedural:" + std::string{Scene::ShapeName(*mesh.shape)} + ":" +
	                  std::to_string(mesh.color.r) + "," + std::to_string(mesh.color.g) + "," +
	                  std::to_string(mesh.color.b);
	if (*mesh.shape == Scene::Shape::Ring)
		key += ":" + std::to_string(mesh.innerRadius);
	return key;
}
} // namespace


ModelCache::ModelCache(
    std::shared_ptr<DeviceContext> pDeviceContext, const Vfs::FileSystem &files,
    Resource::ResourceManager &resources, MaterialCache &materials, std::uint32_t framesInFlight)
    : m_pDeviceContext{std::move(pDeviceContext)}, m_fileSystem{files}, m_resources{resources},
      m_materials{materials}, m_framesInFlight{framesInFlight}
{
}


void ModelCache::Init(bool meshlets, std::uint32_t poolSlots)
{
	if (m_loaderRegistered)
		return;
	if (meshlets)
		m_pStreamer = std::make_unique<MeshletStreamer>(
		    m_pDeviceContext, m_fileSystem, m_resources.Worker(),
		    poolSlots != 0 ? poolSlots : kMeshletPoolSlots, m_framesInFlight);
	m_resources.RegisterLoader(
	    Resource::DerivedLoader<ModelSet, Animation::ModelFile>{
	        [&files = m_fileSystem, meshlets](const Animation::ModelFile &file, std::string_view)
	        {
		        std::unique_ptr<ModelSet> pSet = ModelSet::FromGltf(file);
		        if (!meshlets)
			        return pSet;
		        const std::unique_ptr<const ModelMeshlets> pMeshlets = ReadModelMeshlets(files, file);
		        if (!pMeshlets)
			        return pSet;
		        for (std::size_t mesh = 0; mesh < pSet->meshes.size(); ++mesh)
		        {
			        if (!pSet->meshes[mesh])
				        continue;
			        try
			        {
				        pSet->meshes[mesh]->SetMeshlets(PackMeshlets(*pMeshlets, file, mesh));
			        }
			        catch (const std::exception &error)
			        {
				        Core::Log(
				            Core::Severity::Warning, kRender, "model {} draws on the indexed path: {}",
				            file.Name(), error.what());
			        }
		        }
		        return pSet;
	        },
	        [this](ModelSet &models, std::string_view)
	        {
		        // A set the resource manager refuses is never retired, so what its models made before
		        // one failed is freed here; no frame has drawn it.
		        try
		        {
			        for (const std::unique_ptr<Model> &pModel : models.meshes)
				        if (pModel)
					        pModel->Upload(
					            *m_pDeviceContext, "model-" + pModel->Name(), m_pStreamer.get());
		        }
		        catch (...)
		        {
			        for (const std::unique_ptr<Model> &pModel : models.meshes)
			        {
				        if (!pModel)
					        continue;
				        Retired made{m_frame};
				        std::uint64_t stream = 0;
				        pModel->TakeBuffers(
				            made.vertexBuffer, made.indexBuffer, made.streamBuffer, made.meshletBuffer,
				            stream);
				        if (stream != 0)
					        made.meshletSlots = m_pStreamer->Remove(stream);
				        Free(made);
			        }
			        throw;
		        }
	        },
	        [this](ModelSet &models) { Retire(models); }});
	m_loaderRegistered = true;
}


void ModelCache::Destroy()
{
	for (auto &[path, file] : m_files)
	{
		(void)path;
		m_resources.Release(file.handle);
	}
	m_files.clear();
	for (auto &[key, shape] : m_shapes)
	{
		(void)key;
		Retire(*shape.models);
	}
	m_shapes.clear();
	for (Retired &retired : m_retired)
		Free(retired);
	m_retired.clear();
	if (m_pStreamer)
		m_pStreamer->Destroy();
	m_pStreamer.reset();
}


void ModelCache::BeginFrame(std::uint64_t frameNumber, std::uint32_t slot)
{
	m_frame = frameNumber;
	if (m_pStreamer)
		m_pStreamer->BeginFrame(frameNumber, slot);

	// As the material cache's: frame N's slot fence has been waited on, so frames up to
	// N - kFramesInFlight are done, and an item retired at frame R was last recorded by frame R.
	const auto done = std::stable_partition(
	    m_retired.begin(), m_retired.end(),
	    [&](const Retired &retired) { return retired.frame + m_framesInFlight > frameNumber; });
	for (auto item = done; item != m_retired.end(); ++item)
		Free(*item);
	m_retired.erase(done, m_retired.end());
}


const ModelSet *ModelCache::Resolve(const Scene::MeshComponent &mesh)
{
	if (mesh.shape)
	{
		const std::string key = ShapeKey(mesh);
		auto found = m_shapes.find(key);
		if (found == m_shapes.end())
		{
			std::vector<Model::MeshLevel> levels;
			for (MeshLod &lod : GenerateLods(*mesh.shape, mesh.innerRadius))
				levels.push_back(
				    {std::move(lod.mesh.vertices), std::move(lod.mesh.texCoords),
				     std::move(lod.mesh.indices), lod.error});
			auto pModels = std::make_unique<ModelSet>();
			pModels->meshes.push_back(Model::FromMeshes(std::move(levels), mesh.color, key));
			pModels->meshes.front()->Upload(*m_pDeviceContext, key);
			found = m_shapes.emplace(key, ShapeModel{std::move(pModels), m_frame}).first;
		}
		found->second.resolvedFrame = m_frame;
		return found->second.models.get();
	}
	auto found = m_files.find(mesh.model);
	if (found == m_files.end())
		found = m_files.emplace(mesh.model, FileModel{m_resources.Load<ModelSet>(mesh.model), m_frame})
		            .first;
	found->second.resolvedFrame = m_frame;
	return m_resources.TryGet(found->second.handle);
}


bool ModelCache::Prefetch(const Scene::MeshComponent &mesh)
{
	if (mesh.shape)
		return true;
	auto found = m_files.find(mesh.model);
	if (found == m_files.end())
		found = m_files.emplace(mesh.model, FileModel{m_resources.Load<ModelSet>(mesh.model), m_frame})
		            .first;
	found->second.resolvedFrame = m_frame;
	const Resource::Status status = m_resources.StatusOf(found->second.handle);
	if (status != Resource::Status::Ready)
		return status == Resource::Status::Failed;

	// Its library materials and their textures load with it, so no primitive draws the default for
	// the frames they take.
	bool settled = true;
	for (const std::unique_ptr<Model> &pModel : m_resources.TryGet(found->second.handle)->meshes)
		if (pModel)
			for (const ModelPrimitive &primitive : pModel->m_primitives)
				if (!primitive.material.empty())
					settled = m_materials.Prefetch(primitive.material) && settled;
	return settled;
}


void ModelCache::ReleaseUnresolved()
{
	std::erase_if(
	    m_files,
	    [this](auto &entry)
	    {
		    if (entry.second.resolvedFrame == m_frame)
			    return false;
		    m_resources.Release(entry.second.handle);
		    return true;
	    });
	std::erase_if(
	    m_shapes,
	    [this](auto &entry)
	    {
		    if (entry.second.resolvedFrame == m_frame)
			    return false;
		    Retire(*entry.second.models);
		    return true;
	    });
}


void ModelCache::Stream()
{
	if (m_pStreamer)
		m_pStreamer->Stream();
}


void ModelCache::RecordUploads(VkCommandBuffer commandBuffer) const
{
	if (m_pStreamer)
		m_pStreamer->RecordUploads(commandBuffer);
}


void ModelCache::RecordFeedback(VkCommandBuffer commandBuffer)
{
	if (m_pStreamer)
		m_pStreamer->RecordFeedback(commandBuffer);
}


bool ModelCache::Streaming() const
{
	return m_pStreamer && m_pStreamer->Busy();
}


void ModelCache::Retire(ModelSet &models)
{
	for (const std::unique_ptr<Model> &pModel : models.meshes)
	{
		if (!pModel)
			continue;

		// A model's own materials are keyed on its address, which the next model may be given once
		// this one is gone, so they go with it, now.
		m_materials.Forget(*pModel);
		Retired retired{m_frame};
		std::uint64_t stream = 0;
		pModel->TakeBuffers(
		    retired.vertexBuffer, retired.indexBuffer, retired.streamBuffer, retired.meshletBuffer,
		    stream);
		if (stream != 0)
			retired.meshletSlots = m_pStreamer->Remove(stream);
		m_retired.push_back(std::move(retired));
	}
}


void ModelCache::Free(Retired &retired)
{
	m_pDeviceContext->DestroyBuffer(retired.meshletBuffer);
	if (m_pStreamer)
		m_pStreamer->Free(retired.meshletSlots);
	m_pDeviceContext->DestroyBuffer(retired.streamBuffer);
	m_pDeviceContext->DestroyBuffer(retired.indexBuffer);
	m_pDeviceContext->DestroyBuffer(retired.vertexBuffer);
}
} // namespace Jettison::Render
