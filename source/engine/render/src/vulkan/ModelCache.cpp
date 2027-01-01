#include "vulkan/ModelCache.h"

#include <algorithm>
#include <cstddef>
#include <exception>
#include <format>
#include <memory>
#include <numeric>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include <jettison/core/Bytes.h>
#include <jettison/core/Log.h>
#include <jettison/geometry/GltfFile.h>
#include <jettison/render/Procedural.h>
#include <jettison/resource/ResourceManager.h>
#include <jettison/scene/Components.h>

#include "RenderLog.h"
#include "vulkan/MaterialCache.h"

namespace Jettison::Render
{
namespace
{
// One model per shape and colour, shared by every entity that asks for it, as a model file is.
std::string ShapeName(const Scene::MeshComponent &mesh)
{
	std::string name = "procedural:" + std::string{Scene::ShapeName(*mesh.shape)} + ":" +
	                   std::to_string(mesh.color.r) + "," + std::to_string(mesh.color.g) + "," +
	                   std::to_string(mesh.color.b);
	if (*mesh.shape == Scene::Shape::Ring)
		name += ":" + std::to_string(mesh.innerRadius);
	return name;
}


// What one is known by, as the cache keeps them.
std::tuple<std::string_view, float, float, float, float> ShapeKey(const Scene::MeshComponent &mesh)
{
	return {
	    Scene::ShapeName(*mesh.shape), mesh.color.r, mesh.color.g, mesh.color.b,
	    *mesh.shape == Scene::Shape::Ring ? mesh.innerRadius : 0.0f};
}


// Each primitive's embedded base colour decoded as the model loads, on the I/O worker, so a frame
// only reads the texture slot its upload placed (MaterialCache::PlaceBaseColors). An image refused
// (one past the decoder's limits, or not an image) is logged, naming the model's path and the
// primitive, and its primitive draws white.
void DecodeBaseColors(Model &model, TranscodeTarget target, std::string_view path)
{
	const std::size_t count = std::min(model.MaterialPrimitiveCount(), model.m_primitives.size());
	for (std::size_t index = 0; index < count; ++index)
	{
		ModelPrimitive &primitive = model.m_primitives[index];
		if (primitive.baseColorImageData.empty())
			continue;
		try
		{
			primitive.baseColor =
			    primitive.DecodeBaseColor(target, std::format("{} primitive {}", path, index));
		}
		catch (const std::exception &error)
		{
			Core::Log(
			    Core::Severity::Warning, kRender,
			    "model '{}' primitive {} draws white: its base colour image was refused: {}", path,
			    index, error.what());
		}
		std::vector<std::byte>{}.swap(primitive.baseColorImageData);
	}
}
} // namespace


ModelCache::ModelCache(
    std::shared_ptr<DeviceContext> pDeviceContext, const Vfs::FileSystem &files,
    Resource::ResourceManager &resources, MaterialCache &materials, std::uint32_t framesInFlight)
    : m_pDeviceContext{std::move(pDeviceContext)}, m_fileSystem{files}, m_resources{resources},
      m_materials{materials}, m_framesInFlight{framesInFlight}
{
}


void ModelCache::Init(bool meshlets, std::uint32_t poolSlots, std::uint64_t budget, bool opacity)
{
	if (m_loaderRegistered)
		return;
	m_budget = budget != 0 ? budget : kDefaultGeometryBudget;

	// The pool is a share of the budget unless given its slots: the cooked test content's 13 page
	// files together are 14.5 MB encoded. It is one buffer, so a large budget's share stops at the most
	// the device gives one.
	if (meshlets)
		m_pStreamer = std::make_unique<MeshletStreamer>(
		    m_pDeviceContext, m_fileSystem, m_resources.Worker(),
		    poolSlots != 0
		        ? poolSlots
		        : static_cast<std::uint32_t>(std::max<std::uint64_t>(
		              std::min(m_budget / kMeshletPoolShare, m_pDeviceContext->LargestBuffer()) /
		                  kMeshletSlotBytes,
		              1)),
		    m_framesInFlight);
	m_resources.RegisterLoader(
	    Resource::DerivedLoader<ModelSet, Geometry::GltfFile>{
	        [&files = m_fileSystem, meshlets, opacity,
	         target = m_materials.Target()](const Geometry::GltfFile &file, std::string_view path)
	        {
		        std::unique_ptr<ModelSet> pSet = ModelSet::FromGltf(file);
		        for (const std::unique_ptr<Model> &pModel : pSet->meshes)
			        if (pModel)
				        DecodeBaseColors(*pModel, target, path);
		        if (opacity)
			        ReadModelOpacity(files, file, *pSet);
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
	        [this](ModelSet &models, std::string_view path) { Upload(models, path); },
	        [this](ModelSet &models) { Retire(models); }});
	m_loaderRegistered = true;
}


void ModelCache::Upload(ModelSet &models, std::string_view path)
{
	// Idle models make room for the set's pinned pages, which would otherwise draw indexed. Not the
	// file's own: a reload's finish runs while its slot is still held.
	std::uint32_t pinned = 0;
	if (m_pStreamer)
	{
		for (const std::unique_ptr<Model> &pModel : models.meshes)
			if (pModel)
				pinned += pModel->PinnedPages();
		while (m_pStreamer->UsedSlots() - RetiredSlots() + pinned > m_pStreamer->SlotCount() &&
		       EvictIdle(path))
		{
		}
	}

	// Models retired before (evicted, or an earlier reload's) wait out the frames in flight, and their
	// meshlet slots may leave the new models' pinned pages no room. Only then does the upload wait for
	// them: once the device is idle, all that is retired is free. A reload's own previous
	// revision is retired after this, as the resource manager publishes before it retires, so a model
	// that needs its slots waits for them (BeginFrame).
	if (m_pStreamer && m_pStreamer->UsedSlots() + pinned > m_pStreamer->SlotCount() &&
	    std::ranges::any_of(
	        m_retired, [](const Retired &retired) { return !retired.meshletSlots.empty(); }))
	{
		m_pDeviceContext->Finish();
		for (Retired &retired : m_retired)
			Free(retired);
		m_retired.clear();
	}

	// A set the resource manager refuses is never retired, so what its models made before one failed
	// is here: no frame has drawn it, but its copies may still be ahead of the next.
	try
	{
		for (const std::unique_ptr<Model> &pModel : models.meshes)
			if (pModel)
				pModel->Upload(*m_pDeviceContext, "model-" + pModel->Name(), m_pStreamer.get());
		m_levelsBusy = true;
	}
	catch (...)
	{
		Retire(models);
		throw;
	}
	for (const std::unique_ptr<Model> &pModel : models.meshes)
		if (pModel)
		{
			m_materials.PlaceBaseColors(*pModel, path);
			if (pModel->MeshletsWaiting())
				m_waiting.push_back(pModel.get());
		}
}


ModelCache::~ModelCache()
{
	// The files' handles first: their release retires the models into the queue, the material cache
	// and the streamer, which the members after them are, and which go before them.
	m_files.clear();
	if (m_loaderRegistered)
		Core::Log(
		    Core::Severity::Info, kRender, "Geometry: at most {:.1f} MiB of the budget's {:.1f} MiB",
		    static_cast<double>(m_peakBytes) / static_cast<double>(Core::kMebibyte),
		    static_cast<double>(m_budget) / static_cast<double>(Core::kMebibyte));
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
	std::erase_if(
	    m_waiting,
	    [&](Model *pModel) { return pModel->PlaceMeshlets(*m_pDeviceContext, m_pStreamer.get()); });
	ReleaseStoodInFor();
}


void ModelCache::ReleaseStoodInFor()
{
	std::set<std::string> materials;
	const auto eachMaterial = [](const ModelSet &set, const auto &function)
	{
		for (const std::unique_ptr<Model> &pModel : set.meshes)
			if (pModel)
			{
				for (const ModelPrimitive &primitive : pModel->m_primitives)
					if (!primitive.material.empty())
						function(primitive.material);
				if (!pModel->m_pictures.empty())
					function(pModel->m_pictures);
			}
	};
	std::size_t released = 0;
	std::erase_if(
	    m_files,
	    [&](const auto &entry)
	    {
		    const FileModel &file = entry.second;
		    if (!file.stoodInFor || file.resolvedFrame + 1 >= m_frame ||
		        released == kFilesReleasedAFrame)
			    return false;
		    ++released;
		    if (const ModelSet *pSet = m_resources.TryGet(file.handle.Handle()))
			    eachMaterial(*pSet, [&](const std::string &path) { materials.insert(path); });
		    return true;
	    });
	if (released == 0)
		return;
	for (const auto &[path, file] : m_files)
		if (const ModelSet *pSet = m_resources.TryGet(file.handle.Handle()))
			eachMaterial(*pSet, [&](const std::string &material) { materials.erase(material); });
	for (const std::string &material : materials)
		m_materials.Release(material);
}


const ModelSet *ModelCache::Loaded(const Scene::MeshComponent &mesh) const
{
	if (mesh.shape)
	{
		const auto found = m_shapes.find(ShapeKey(mesh));
		return found != m_shapes.end() ? found->second.models.get() : nullptr;
	}
	const auto found = m_files.find(mesh.model);
	return found != m_files.end() && found->second.materialsSettled
	           ? m_resources.TryGet(found->second.handle.Handle())
	           : nullptr;
}


const ModelSet *ModelCache::Resolve(const Scene::MeshComponent &mesh)
{
	if (mesh.shape)
	{
		const auto key = ShapeKey(mesh);
		auto found = m_shapes.find(key);
		if (found == m_shapes.end())
		{
			std::vector<Model::MeshLevel> levels;
			for (MeshLod &lod : GenerateLods(*mesh.shape, mesh.innerRadius))
				levels.push_back(
				    {std::move(lod.mesh.vertices), std::move(lod.mesh.texCoords),
				     std::move(lod.mesh.indices), lod.error});
			auto pModels = std::make_unique<ModelSet>();
			const std::string name = ShapeName(mesh);
			pModels->meshes.push_back(Model::FromMeshes(std::move(levels), mesh.color, name));
			pModels->meshes.front()->Upload(*m_pDeviceContext, name);
			found = m_shapes.emplace(key, ShapeModel{std::move(pModels), m_frame}).first;
			m_levelsBusy = true;
		}
		found->second.resolvedFrame = m_frame;
		return found->second.models.get();
	}
	auto found = m_files.find(mesh.model);
	if (found == m_files.end())
		found = m_files.emplace(mesh.model, FileModel{{m_resources, mesh.model}, m_frame}).first;
	found->second.resolvedFrame = m_frame;
	return Settled(found->second);
}


bool ModelCache::MaterialsIn(const ModelSet &set)
{
	bool in = true;
	for (const std::unique_ptr<Model> &pModel : set.meshes)
		if (pModel)
			for (const ModelPrimitive &primitive : pModel->m_primitives)
				if (!primitive.material.empty())
					in = m_materials.Prefetch(primitive.material) && in;
	return in;
}


bool ModelCache::MaterialsFailed(const ModelSet &set) const
{
	return std::ranges::any_of(
	    set.meshes,
	    [this](const std::unique_ptr<Model> &pModel)
	    {
		    return pModel && std::ranges::any_of(
		                         pModel->m_primitives,
		                         [this](const ModelPrimitive &primitive)
		                         {
			                         return !primitive.material.empty() &&
			                                m_materials.Failed(primitive.material);
		                         });
	    });
}


const ModelSet *ModelCache::Settled(FileModel &file)
{
	const ModelSet *pSet = m_resources.TryGet(file.handle.Handle());
	if (pSet != nullptr && (!file.materialsSettled || file.broken))
	{
		file.materialsSettled = MaterialsIn(*pSet) || file.materialsSettled;
		file.broken = file.stoodInFor && file.materialsSettled && MaterialsFailed(*pSet);
	}
	return file.materialsSettled && !file.broken ? pSet : nullptr;
}


void ModelCache::ResolveAll(
    std::span<const Scene::MeshComponent *const> meshes, std::span<const ModelSet *> sets,
    Jobs::WorkerPool &workers, std::span<const std::uint8_t> stoodInFor)
{
	// The map and the resource manager are only read on the workers: a path's string compares are
	// the cost, ten thousand a frame. A model met for the first time is resolved after, here.
	std::vector<FileModel *> &found = m_found;
	found.resize(meshes.size());
	constexpr std::size_t kMeshesAChunk = 512;
	workers.ParallelFor(
	    meshes.size(), kMeshesAChunk,
	    [&](std::size_t begin, std::size_t end)
	    {
		    for (std::size_t index = begin; index < end; ++index)
		    {
			    found[index] = nullptr;
			    sets[index] = nullptr;
			    if (!meshes[index]->shape)
				    if (const auto entry = m_files.find(meshes[index]->model); entry != m_files.end())
				    {
					    found[index] = &entry->second;
					    if (entry->second.materialsSettled && !entry->second.broken)
						    sets[index] = m_resources.TryGet(entry->second.handle.Handle());
				    }
		    }
	    });
	for (std::size_t index = 0; index < meshes.size(); ++index)
	{
		const bool under = !stoodInFor.empty() && stoodInFor[index] != 0;
		if (found[index] == nullptr)
		{
			sets[index] = Resolve(*meshes[index]);
			if (under && !meshes[index]->shape)
				m_files.at(meshes[index]->model).stoodInFor = true;
			continue;
		}
		found[index]->resolvedFrame = m_frame;

		// First known here for one already in, as from the scene's prefetch: its materials looked at
		// now.
		if (under && !std::exchange(found[index]->stoodInFor, true) && sets[index] != nullptr)
		{
			found[index]->broken = MaterialsFailed(*sets[index]);
			if (found[index]->broken)
				sets[index] = nullptr;
		}
		if (sets[index] == nullptr)
			sets[index] = Settled(*found[index]);

		// Its stand-in stays until the mesh's own material is in too.
		if (under && sets[index] != nullptr && !meshes[index]->material.empty() &&
		    !m_materials.Prefetch(meshes[index]->material))
			sets[index] = nullptr;
	}
}


bool ModelCache::Prefetch(const Scene::MeshComponent &mesh, bool stoodInFor)
{
	// A settled run waits for it as it is first drawn, and asked for here it would come a tick sooner,
	// which moves what the run's frames show.
	const bool own =
	    mesh.material.empty() || m_materials.Settled() || m_materials.Prefetch(mesh.material);
	if (mesh.shape)
		return own;
	auto found = m_files.find(mesh.model);
	if (found == m_files.end())
		found = m_files.emplace(mesh.model, FileModel{{m_resources, mesh.model}, m_frame}).first;
	found->second.resolvedFrame = m_frame;
	found->second.stoodInFor = found->second.stoodInFor || stoodInFor;
	const Resource::Status status = m_resources.StatusOf(found->second.handle.Handle());
	if (status != Resource::Status::Ready)
		return status == Resource::Status::Failed && own;

	// The materials its primitives bind now, every time: the hold Settled latches is the first
	// drawing's, and a scene shown again waits for what has changed since.
	const ModelSet *pSet = m_resources.TryGet(found->second.handle.Handle());
	const bool in = pSet != nullptr && MaterialsIn(*pSet);
	found->second.materialsSettled = found->second.materialsSettled || in;
	found->second.broken = found->second.stoodInFor && in && MaterialsFailed(*pSet);
	return in && own;
}


void ModelCache::ReleaseUnresolved()
{
	std::erase_if(m_files, [this](auto &entry) { return entry.second.resolvedFrame < m_frame; });
	std::erase_if(
	    m_shapes,
	    [this](auto &entry)
	    {
		    if (entry.second.resolvedFrame >= m_frame)
			    return false;
		    Retire(*entry.second.models);
		    return true;
	    });
}


bool ModelCache::EvictIdle(std::string_view keep)
{
	const std::uint64_t idleBefore = m_frame > kModelIdleFrames ? m_frame - kModelIdleFrames : 0;
	auto file = m_files.end();
	for (auto entry = m_files.begin(); entry != m_files.end(); ++entry)
		if (entry->first != keep && entry->second.resolvedFrame < idleBefore &&
		    (file == m_files.end() || entry->second.resolvedFrame < file->second.resolvedFrame))
			file = entry;
	auto shape = m_shapes.end();
	for (auto entry = m_shapes.begin(); entry != m_shapes.end(); ++entry)
		if (entry->second.resolvedFrame < idleBefore &&
		    (shape == m_shapes.end() || entry->second.resolvedFrame < shape->second.resolvedFrame))
			shape = entry;
	if (shape != m_shapes.end() &&
	    (file == m_files.end() || shape->second.resolvedFrame < file->second.resolvedFrame))
	{
		Retire(*shape->second.models);
		m_shapes.erase(shape);
		return true;
	}
	if (file == m_files.end())
		return false;
	m_files.erase(file);
	return true;
}


std::uint32_t ModelCache::RetiredSlots() const
{
	std::size_t slots = 0;
	for (const Retired &retired : m_retired)
		slots += retired.meshletSlots.size();
	return static_cast<std::uint32_t>(slots);
}


void ModelCache::Stream(double now, float fadeSeconds)
{
	// One idle model a frame while the view wants pages the pool has no room for, or a model waits for
	// its pinned ones: its slots are free once the frames in flight are done with them.
	if (!m_pStreamer)
		return;
	const bool lacksRoom = std::ranges::any_of(
	    m_waiting,
	    [this](const Model *pModel)
	    {
		    return m_pStreamer->UsedSlots() - RetiredSlots() + pModel->PinnedPages() >
		           m_pStreamer->SlotCount();
	    });
	if (m_pStreamer->Full() || lacksRoom)
		EvictIdle();
	m_pStreamer->Stream(now, fadeSeconds);
}


void ModelCache::RetimeFades(double now, float from, float to)
{
	if (m_pStreamer)
		m_pStreamer->RetimeFades(now, from, to);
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


bool ModelCache::ReadFeedback(std::uint32_t slot)
{
	return m_pStreamer && m_pStreamer->ReadFeedback(slot);
}


bool ModelCache::WantsLevels() const
{
	return std::ranges::any_of(
	    m_levelUse,
	    [this](const auto &entry)
	    {
		    const auto &[pModel, use] = entry;
		    return use.lastWant == m_frame &&
		           std::min<std::size_t>(use.wanted, pModel->LevelBytes().size()) >
		               pModel->LevelsLoaded();
	    });
}


bool ModelCache::Streaming() const
{
	return m_levelsBusy || (m_pStreamer && m_pStreamer->Busy());
}


template <typename Function> void ModelCache::ForEachModel(Function function) const
{
	for (const auto &[path, file] : m_files)
		if (const ModelSet *pSet = m_resources.TryGet(file.handle.Handle()))
			for (const std::unique_ptr<Model> &pModel : pSet->meshes)
				if (pModel)
					function(*pModel);
	for (const auto &[key, shape] : m_shapes)
		for (const std::unique_ptr<Model> &pModel : shape.models->meshes)
			if (pModel)
				function(*pModel);
}


void ModelCache::WantLevels(const Model &model, std::uint32_t levels)
{
	LevelUse &use = m_levelUse[&model];
	use.wanted = use.lastWant == m_frame ? std::max(use.wanted, levels) : levels;
	use.lastWant = m_frame;
}


void ModelCache::LoadLevels(std::uint64_t otherBytes)
{
	while (FixedBytes() + otherBytes > m_budget && EvictIdle()) {}
	std::erase_if(m_levelsHeld, [this](const auto &held) { return held.second <= m_frame; });
	std::vector<Model *> models;
	std::vector<LevelUse> uses;
	std::uint64_t used = otherBytes;
	if (m_pStreamer)
		used += std::uint64_t{m_pStreamer->SlotCount()} * kMeshletSlotBytes;
	ForEachModel(
	    [&](Model &model)
	    {
		    used += model.m_meshletBuffer.size;
		    if (model.LevelsLoaded() == 0)
			    return;
		    used += model.LevelBytes()[model.LevelsLoaded() - 1];
		    if (model.LevelBytes().size() <= 1)
			    return;
		    LevelUse use = m_levelUse[&model];
		    use.fixed = m_levelsHeld.contains(&model);
		    use.bytes = model.LevelBytes();
		    use.loaded = model.LevelsLoaded();
		    models.push_back(&model);
		    uses.push_back(std::move(use));
	    });
	const LevelPlan plan = PlanLevels(uses, m_budget, used, m_wantFrame);
	m_wantFrame = m_frame;
	m_levelsBusy = false;

	// The levels given up first: where one model keeps its own after all, the room planned from it is
	// not there, and the rest wait for the next frame's plan.
	std::vector<std::size_t> changes(models.size());
	std::iota(changes.begin(), changes.end(), std::size_t{0});
	const auto shrinks = [&](std::size_t index)
	{ return plan.loaded[index] < models[index]->LevelsLoaded(); };
	std::ranges::stable_partition(changes, shrinks);
	std::uint32_t grown = 0;
	for (const std::size_t index : changes)
	{
		Model &model = *models[index];
		if (plan.loaded[index] == model.LevelsLoaded())
			continue;
		const bool shrinking = shrinks(index);
		if (!shrinking && ++grown > kModelsGrownAFrame)
		{
			m_levelsBusy = true;
			break;
		}
		const std::uint64_t before = model.LevelBytes()[model.LevelsLoaded() - 1];
		Retired retired{m_frame};
		try
		{
			model.LoadLevels(
			    *m_pDeviceContext, plan.loaded[index], retired.vertexBuffer, retired.indexBuffer,
			    retired.streamBuffer);
		}
		catch (const std::exception &error)
		{
			// It keeps the levels it had, and is not asked to change them again for a while: a run
			// that waits for the levels to settle would wait as long as the device has no room.
			m_levelsHeld[&model] = m_frame + kModelIdleFrames;
			Core::Log(
			    Core::Severity::Warning, kRender, "model {} keeps {} levels: {}", model.Name(),
			    model.LevelsLoaded(), error.what());
			if (!shrinking)
				continue;
			m_levelsBusy = true;
			break;
		}
		m_levelsBusy = m_levelsBusy || !shrinking;
		m_retired.push_back(std::move(retired));
		used = used - before + model.LevelBytes()[model.LevelsLoaded() - 1];
	}
	m_peakBytes = std::max(m_peakBytes, used);
}


void ModelCache::ReportShares(FrameStats &stats) const
{
	stats.geometryBudget = m_budget;
	if (m_pStreamer)
	{
		stats.poolSlots = m_pStreamer->SlotCount();
		stats.poolUsedSlots = m_pStreamer->UsedSlots();
		stats.poolBytes = std::uint64_t{stats.poolSlots} * kMeshletSlotBytes;
	}
	ForEachModel(
	    [&](const Model &model)
	    {
		    stats.meshletBytes += model.m_meshletBuffer.size;
		    if (model.LevelsLoaded() != 0)
			    stats.levelBytes += model.LevelBytes()[model.LevelsLoaded() - 1];
	    });
}


std::uint64_t ModelCache::FixedBytes() const
{
	std::uint64_t bytes = m_pStreamer ? std::uint64_t{m_pStreamer->SlotCount()} * kMeshletSlotBytes : 0;
	ForEachModel(
	    [&](const Model &model)
	    {
		    bytes += model.m_meshletBuffer.size;
		    if (model.LevelsLoaded() != 0)
			    bytes += model.LevelBytes().front();
	    });
	return bytes;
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
		m_levelUse.erase(pModel.get());
		m_levelsHeld.erase(pModel.get());
		std::erase(m_waiting, pModel.get());

		// The next frame's, which its upload may still be ahead of.
		Retired retired{m_frame + 1};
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
	if (m_pStreamer)
		m_pStreamer->Free(retired.meshletSlots);
}
} // namespace Jettison::Render
