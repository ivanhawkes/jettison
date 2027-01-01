#include "vulkan/PipelineCache.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <exception>
#include <format>
#include <iterator>
#include <stdexcept>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

#include "RenderLog.h"
#include "vulkan/DeviceContext.h"
#include "vulkan/Model.h"
#include "vulkan/PipelineCacheFile.h"
#include <jettison/core/File.h>
#include <jettison/core/Log.h>
#include <jettison/jobs/WorkerPool.h>
#include <jettison/platform/Cores.h>
#include <jettison/platform/Crash.h>
#include <jettison/profile/FrameEvents.h>
#include <jettison/render/DebugDraw.h>
#include <jettison/render/Overlay.h>

namespace Jettison::Render
{
namespace
{
constexpr std::string_view kPipelineEvents{"pipelines"};


// "mesh_rays/meshlets/0x5": the program, and what of its key tells its pipelines apart in a slow
// frame's line, the variants by their bits.
std::string EventName(const PipelineKey &key)
{
	return key.program + (key.state.vertices == VertexLayout::Meshlets ? "/meshlets" : "") +
	       (key.variants != 0 ? std::format("/{:#x}", key.variants) : "");
}


// How long after the last pipeline is made what is new is written, so a scene's are written once.
constexpr std::chrono::seconds kSaveAfter{2};


// Half the threads a frame's own work is spread over (Jobs::WorkerPool), so a frame drawn meanwhile
// keeps most of the cores.
std::size_t Makers()
{
	return std::max<std::size_t>(Jobs::WorkerPool::DefaultThreads() / 2, 1);
}
} // namespace


struct PipelineBuild
{
	struct Stage
	{
		VkShaderStageFlagBits stage;
		std::string path;
		std::vector<std::byte> code;
	};

	// Its program and layout alone, for a compute program.
	PipelineKey key;

	// Specialisation constant kFitsLightsConstant.
	std::uint32_t fitsLights{0};
	std::vector<Stage> stages;

	// The worker's until done, which is under the cache's mutex.
	Owned<VkPipeline> pipeline;
	std::optional<std::string> failure;
	bool done{false};
};


namespace
{
VkShaderStageFlagBits StageBit(ShaderStage stage)
{
	switch (stage)
	{
		case ShaderStage::Vertex: return VK_SHADER_STAGE_VERTEX_BIT;
		case ShaderStage::Geometry: return VK_SHADER_STAGE_GEOMETRY_BIT;
		case ShaderStage::Fragment: return VK_SHADER_STAGE_FRAGMENT_BIT;
		case ShaderStage::Compute: return VK_SHADER_STAGE_COMPUTE_BIT;
		case ShaderStage::Task: return VK_SHADER_STAGE_TASK_BIT_EXT;
		case ShaderStage::Mesh: return VK_SHADER_STAGE_MESH_BIT_EXT;
	}
	return VK_SHADER_STAGE_VERTEX_BIT;
}


Owned<VkShaderModule> MakeModule(DeviceContext &context, const PipelineBuild::Stage &stage)
{
	Owned<VkShaderModule> module = context.CreateShaderModule(stage.code, stage.path);
	context.SetDebugName(module, stage.path);
	return module;
}


// Asks a pipeline's creation whether it was in the cache it was given.
struct CacheHit
{
	CacheHit() = default;

	CacheHit(const CacheHit &) = delete;

	CacheHit &operator=(const CacheHit &) = delete;

	bool Hit() const
	{
		return (feedback.flags & VK_PIPELINE_CREATION_FEEDBACK_VALID_BIT) != 0 &&
		       (feedback.flags & VK_PIPELINE_CREATION_FEEDBACK_APPLICATION_PIPELINE_CACHE_HIT_BIT) != 0;
	}

	VkPipelineCreationFeedback feedback{};
	VkPipelineCreationFeedbackCreateInfo info{
	    VK_STRUCTURE_TYPE_PIPELINE_CREATION_FEEDBACK_CREATE_INFO, nullptr, &feedback, 0, nullptr};
};


// What FitLights has built again, in a program's place.
constexpr const char *kLitPrograms = "all that light";

// And what HoldCulling has.
constexpr const char *kHeldPrograms = "all that choose what is drawn";


std::string HeldVariant(const std::string &program)
{
	return program + std::string{kHeldVariantSuffix};
}


// A program that changed and did not build again.
void SayKept(const std::string &path, const std::string &program, std::string_view why)
{
	Core::Log(
	    Core::Severity::Warning, kRender,
	    "'{}' changed, and program '{}' did not build again ({}); it keeps its pipelines", path,
	    program, why);
}
} // namespace


bool PipelineRef::Made() const
{
	if (m_pSlot == nullptr)
		return true;
	if (m_pSlot->failure)
		throw std::runtime_error(*m_pSlot->failure);
	return static_cast<VkPipeline>(m_pSlot->pipeline) != VK_NULL_HANDLE;
}


PipelineCache::PipelineCache(
    std::shared_ptr<DeviceContext> pDeviceContext, const Vfs::FileSystem &assets,
    const Options &options)
    : m_pDeviceContext{std::move(pDeviceContext)}, m_files{assets}, m_settled{options.settled}
{
	if (!options.directory.empty())
		Open(options.directory);
	for (std::size_t index = 0; index < Makers(); ++index)
		m_workers.emplace_back([this](const std::stop_token &stop) { Serve(stop); });
}


PipelineCache::PipelineCache(
    std::shared_ptr<DeviceContext> pDeviceContext, const Vfs::FileSystem &assets)
    : PipelineCache{std::move(pDeviceContext), assets, Options{}}
{
}


void PipelineCache::Stop()
{
	for (std::jthread &worker : m_workers)
		worker.request_stop();
	m_workers.clear();
}


PipelineCache::~PipelineCache()
{
	Stop();
	if (m_unsaved)
		(void)Save();
	if (m_cache != VK_NULL_HANDLE)
		Core::Log(
		    Core::Severity::Info, kRender, "Pipelines: {} made, {} of them found in the cache", m_made,
		    m_kept);
}


PipelineRef PipelineCache::Ask(const PipelineKey &key)
{
	if (const auto found = m_pipelines.find(key); found != m_pipelines.end())
		return PipelineRef{found->second};
	std::shared_ptr<PipelineBuild> pBuild = Start(key);
	PipelineSlot &slot = m_pipelines[key];
	slot.pBuild = std::move(pBuild);
	m_making.push_back(&slot);
	return PipelineRef{slot};
}


PipelineRef PipelineCache::AskCompute(const std::string &program, VkPipelineLayout layout)
{
	const auto key = std::make_pair(program, layout);
	if (const auto found = m_computePipelines.find(key); found != m_computePipelines.end())
		return PipelineRef{found->second};
	std::shared_ptr<PipelineBuild> pBuild = StartCompute(program, layout);
	PipelineSlot &slot = m_computePipelines[key];
	slot.pBuild = std::move(pBuild);
	m_making.push_back(&slot);
	return PipelineRef{slot};
}


PipelineRef PipelineCache::Get(const PipelineKey &key)
{
	(void)Ask(key);
	return Finish(m_pipelines.at(key));
}


PipelineRef PipelineCache::GetCompute(const std::string &program, VkPipelineLayout layout)
{
	(void)AskCompute(program, layout);
	return Finish(m_computePipelines.at({program, layout}));
}


PipelineRef PipelineCache::Finish(const PipelineSlot &slot)
{
	if (slot.pBuild)
	{
		{
			const Profile::ScopedEvent event{kPipelineEvents, "waited for"};
			std::unique_lock lock{m_mutex};
			m_finished.wait(lock, [&] { return slot.pBuild->done; });
		}
		Take();
	}
	const PipelineRef made{slot};
	(void)made.Made();
	return made;
}


void PipelineCache::Take()
{
	if (m_making.empty())
		return;
	const std::scoped_lock lock{m_mutex};
	std::erase_if(
	    m_making,
	    [](PipelineSlot *pSlot)
	    {
		    // A reload of its program made it first.
		    if (!pSlot->pBuild)
			    return true;
		    if (!pSlot->pBuild->done)
			    return false;
		    pSlot->pipeline = std::move(pSlot->pBuild->pipeline);
		    pSlot->failure = std::move(pSlot->pBuild->failure);
		    pSlot->pBuild.reset();
		    return true;
	    });
}


void PipelineCache::Wait()
{
	{
		const Profile::ScopedEvent event{kPipelineEvents, "waited for"};
		std::unique_lock lock{m_mutex};
		m_finished.wait(lock, [this] { return m_queue.empty() && m_busy == 0; });
	}
	Take();
}


void PipelineCache::Require()
{
	const std::vector<PipelineSlot *> asked = m_making;
	Wait();
	for (const PipelineSlot *pSlot : asked)
		(void)PipelineRef{*pSlot}.Made();
}


void PipelineCache::FitLights(std::uint32_t kinds)
{
	if ((kinds & ~m_fitsLights) != 0)
	{
		m_fitsLights |= kinds;
		Reload reload{
		    kLitPrograms, {"a new kind of light, a decal, haze, water or a pane before a light"}, {}};
		for (auto &[key, slot] : m_pipelines)
		{
			std::shared_ptr<PipelineBuild> pBuild = Start(key, true);
			if (pBuild)
				reload.builds.emplace_back(&slot, std::move(pBuild));
		}
		m_reloads.push_back(std::move(reload));
		if (m_settled)
			Wait();
	}
	if (!m_reloads.empty())
		std::ranges::move(TakeReloads(), std::back_inserter(m_reloaded));
}


bool PipelineCache::HoldCulling(bool held)
{
	if (std::exchange(m_held, held) != held)
	{
		Reload reload{kHeldPrograms, {"the culling held still, or let go,"}, {}};
		for (auto &[key, slot] : m_pipelines)
			if (key.state.vertices == VertexLayout::Meshlets)
				reload.builds.emplace_back(&slot, Start(key));
		for (auto &[key, slot] : m_computePipelines)
			if (m_files.Has(HeldVariant(key.first), ShaderStage::Compute))
				reload.builds.emplace_back(&slot, StartCompute(key.first, key.second));
		m_reloads.push_back(std::move(reload));
		if (m_settled)
			Wait();
	}
	if (!m_reloads.empty())
		std::ranges::move(TakeReloads(), std::back_inserter(m_reloaded));
	return std::ranges::find(m_reloads, kHeldPrograms, &Reload::program) == m_reloads.end();
}


std::vector<std::string> PipelineCache::ReloadChanged()
{
	for (auto &[program, paths] : m_files.TakeChanged())
	{
		Reload reload{program, std::move(paths), {}};

		// A held variant's are the program's it stands in for.
		std::string_view of{program};
		if (of.ends_with(kHeldVariantSuffix))
			of.remove_suffix(kHeldVariantSuffix.size());
		try
		{
			// The task stage is every meshlet program's.
			for (auto &[key, slot] : m_pipelines)
				if (key.program == program ||
				    (of == kMeshletTaskProgram && key.state.vertices == VertexLayout::Meshlets))
					reload.builds.emplace_back(&slot, Start(key));
			for (auto &[key, slot] : m_computePipelines)
				if (key.first == of)
					reload.builds.emplace_back(&slot, StartCompute(key.first, key.second));
		}
		catch (const std::exception &error)
		{
			SayKept(reload.paths.front(), program, error.what());
			continue;
		}
		m_reloads.push_back(std::move(reload));
	}
	if (m_settled)
		Wait();
	std::vector<std::string> reloaded = std::exchange(m_reloaded, {});
	std::ranges::move(TakeReloads(), std::back_inserter(reloaded));
	return reloaded;
}


std::vector<std::string> PipelineCache::TakeReloads()
{
	// In the order asked for, so of two that share a pipeline the later has the last word.
	std::vector<Owned<VkPipeline>> replaced;
	std::vector<std::string> reloaded;
	while (!m_reloads.empty())
	{
		Reload &reload = m_reloads.front();
		{
			const std::scoped_lock lock{m_mutex};
			if (!std::ranges::all_of(
			        reload.builds, [](const auto &build) { return build.second->done; }))
				break;
		}
		if (Replace(reload, replaced) && reload.program != kLitPrograms &&
		    reload.program != kHeldPrograms)
			reloaded.push_back(reload.program);
		m_reloads.pop_front();
	}

	// The frames in flight may still be drawing with what was replaced. A reload is a developer's
	// edit, rare enough for a wait on the device rather than a queue of retired pipelines.
	if (!replaced.empty())
		check_vk_result(m_pDeviceContext->WaitIdle());
	replaced.clear();
	return reloaded;
}


bool PipelineCache::Replace(Reload &reload, std::vector<Owned<VkPipeline>> &replaced)
{
	// Every pipeline of the program built before any is replaced, so one that fails leaves the
	// program as it was rather than half new.
	for (const auto &[pSlot, pBuild] : reload.builds)
		if (pBuild->failure)
		{
			SayKept(reload.paths.front(), reload.program, *pBuild->failure);
			return false;
		}
	for (const auto &[pSlot, pBuild] : reload.builds)
	{
		if (pSlot->pipeline != VK_NULL_HANDLE)
			replaced.push_back(std::move(pSlot->pipeline));
		pSlot->pipeline = std::move(pBuild->pipeline);
		pSlot->failure.reset();

		// Its first, still being made from the files before, is not wanted.
		pSlot->pBuild.reset();
	}
	for (const std::string &path : reload.paths)
		Core::Log(Core::Severity::Debug, Core::kResourceLog, "'{}' reloaded", path);
	return true;
}


void PipelineCache::AddStage(PipelineBuild &build, const std::string &program, ShaderStage stage)
{
	const bool held = m_held && m_files.Has(HeldVariant(program), stage);
	const std::string &read = held ? HeldVariant(program) : program;
	build.stages.push_back({StageBit(stage), ProgramFilePath(read, stage), m_files.Read(read, stage)});
}


std::shared_ptr<PipelineBuild> PipelineCache::Start(const PipelineKey &key, bool lightingAlone)
{
	const std::string name = EventName(key) + " read";
	const Profile::ScopedEvent event{kPipelineEvents, name};

	// A depth-only pass writes no colour, and a program for it has no fragment stage to load unless it
	// tests what it draws, as an alpha-tested cascade's does. A meshlet program's task and mesh stages
	// stand where the vertex stage would.
	PipelineBuild build;
	build.key = key;
	if (key.state.vertices == VertexLayout::Meshlets)
	{
		AddStage(build, kMeshletTaskProgram, ShaderStage::Task);
		AddStage(build, key.program, ShaderStage::Mesh);
	}
	else
	{
		AddStage(build, key.program, ShaderStage::Vertex);
		if (m_files.Has(key.program, ShaderStage::Geometry))
			AddStage(build, key.program, ShaderStage::Geometry);
	}
	if (key.state.colorFormat != VK_FORMAT_UNDEFINED || m_files.Has(key.program, ShaderStage::Fragment))
		AddStage(build, key.program, ShaderStage::Fragment);
	const auto lights = [](const PipelineBuild::Stage &stage)
	{ return UintConstant(stage.code, kFitsLightsConstant).has_value(); };
	if (lightingAlone && std::ranges::none_of(build.stages, lights))
		return nullptr;
	build.fitsLights = m_fitsLights;
	return Enqueue(std::move(build));
}


std::shared_ptr<PipelineBuild> PipelineCache::StartCompute(
    const std::string &program, VkPipelineLayout layout)
{
	PipelineBuild build;
	build.key.program = program;
	build.key.layout = layout;
	AddStage(build, program, ShaderStage::Compute);
	return Enqueue(std::move(build));
}


std::shared_ptr<PipelineBuild> PipelineCache::Enqueue(PipelineBuild build)
{
	auto pBuild = std::make_shared<PipelineBuild>(std::move(build));
	{
		const std::scoped_lock lock{m_mutex};
		m_queue.push_back(pBuild);
	}
	m_asked.notify_one();
	return pBuild;
}


void PipelineCache::Serve(const std::stop_token &stop)
{
	const Platform::ThreadCrashStack crashStack;
	Platform::NameThread("pipelines");
	const auto asked = [this] { return !m_queue.empty(); };
	std::unique_lock lock{m_mutex};
	for (;;)
	{
		if (m_unsaved)
			(void)m_asked.wait_for(lock, stop, kSaveAfter, asked);
		else
			(void)m_asked.wait(lock, stop, asked);
		if (stop.stop_requested())
			return;
		if (m_queue.empty())
		{
			if (!m_unsaved || m_saving || m_busy != 0)
				continue;
			m_unsaved = false;
			m_saving = true;
			lock.unlock();
			const bool saved = Save();
			lock.lock();
			m_saving = false;
			m_unsaved = m_unsaved || !saved;
			continue;
		}
		const std::shared_ptr<PipelineBuild> pBuild = std::move(m_queue.front());
		m_queue.pop_front();
		++m_busy;
		lock.unlock();
		bool kept = false;
		try
		{
			const std::string name = EventName(pBuild->key);
			const Profile::ScopedEvent event{kPipelineEvents, name};
			std::tie(pBuild->pipeline, kept) =
			    pBuild->stages.front().stage == VK_SHADER_STAGE_COMPUTE_BIT ? CreateCompute(*pBuild)
			                                                                : Create(*pBuild);
		}
		catch (const std::exception &error)
		{
			pBuild->failure = error.what();
		}

		// NVIDIA's compiler takes SIGABRT for itself at the first program it compiles in a process.
		Platform::KeepAbortSignal();
		pBuild->stages = {};
		lock.lock();
		--m_busy;
		pBuild->done = true;
		if (!pBuild->failure)
		{
			++m_made;
			m_kept += kept ? 1 : 0;
			m_unsaved = m_unsaved || (!kept && m_cache != VK_NULL_HANDLE);
		}
		m_finished.notify_all();
	}
}


void PipelineCache::Open(const std::filesystem::path &directory)
{
	VkPhysicalDeviceProperties properties{};
	vkGetPhysicalDeviceProperties(m_pDeviceContext->GetPhysicalDevice(), &properties);
	m_file = directory / PipelineCacheFileName(properties);
	std::vector<std::byte> kept;
	try
	{
		if (const std::optional<std::vector<std::byte>> file = Core::TryReadFile(m_file))
			kept = ReadPipelineCacheFile(*file, properties);
	}
	catch (const std::exception &error)
	{
		Core::Log(
		    Core::Severity::Info, kRender, "'{}' is not used, and is made anew: {}", m_file.string(),
		    error.what());
	}
	const VkDevice device = m_pDeviceContext->GetLogicalDevice();
	VkPipelineCacheCreateInfo info{};
	info.sType = VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO;
	info.initialDataSize = kept.size();
	info.pInitialData = kept.data();
	VkPipelineCache cache = VK_NULL_HANDLE;
	if (vkCreatePipelineCache(device, &info, nullptr, &cache) != VK_SUCCESS)
	{
		Core::Log(Core::Severity::Warning, kRender, "No pipeline is kept: the device makes no cache");
		return;
	}
	m_cache = {device, cache};
}


bool PipelineCache::Save()
{
	if (m_file.empty())
		return true;
	const VkDevice device = m_pDeviceContext->GetLogicalDevice();
	std::size_t size = 0;
	std::vector<std::byte> data;
	VkResult result = vkGetPipelineCacheData(device, m_cache, &size, nullptr);
	if (result == VK_SUCCESS)
	{
		data.resize(size);
		result = vkGetPipelineCacheData(device, m_cache, &size, data.data());
	}
	if (result == VK_INCOMPLETE)
		return false;
	try
	{
		if (result != VK_SUCCESS)
			throw std::runtime_error(
			    std::format("the device does not give them (VkResult {})", int{result}));
		data.resize(size);

		// A driver that keeps nothing, as lavapipe, gives not even its header.
		if (data.size() < sizeof(VkPipelineCacheHeaderVersionOne))
		{
			m_file.clear();
			return true;
		}
		Core::CreateDirectoriesDurably(m_file.parent_path(), std::filesystem::perms::owner_all);
		Core::WriteFileDurably(m_file, PipelineCacheFile(data));
	}
	catch (const std::exception &error)
	{
		Core::Log(
		    Core::Severity::Warning, kRender, "The pipelines made are not kept for the next run: {}",
		    error.what());
		m_file.clear();
	}
	return true;
}


std::pair<Owned<VkPipeline>, bool> PipelineCache::Create(const PipelineBuild &build) const
{
	const PipelineKey &key = build.key;
	const RenderState &state = key.state;
	const VkDevice device = m_pDeviceContext->GetLogicalDevice();

	const bool depthOnly = state.colorFormat == VK_FORMAT_UNDEFINED;
	const bool meshlets = state.vertices == VertexLayout::Meshlets;
	// A stage that declares no such constant ignores it.
	const std::array<std::uint32_t, 5> constants{
	    key.variants, key.depthLaid ? VK_TRUE : VK_FALSE, key.mirrors ? VK_TRUE : VK_FALSE, state.reads,
	    build.fitsLights};
	const std::array<VkSpecializationMapEntry, 5> entries{{
	    {kVariantsConstant, 0, sizeof(std::uint32_t)},
	    {kDepthLaidConstant, sizeof(std::uint32_t), sizeof(VkBool32)},
	    {kMirrorsConstant, 2 * sizeof(std::uint32_t), sizeof(VkBool32)},
	    {kVertexReadsConstant, 3 * sizeof(std::uint32_t), sizeof(std::uint32_t)},
	    {kFitsLightsConstant, 4 * sizeof(std::uint32_t), sizeof(std::uint32_t)},
	}};
	const VkSpecializationInfo specialisation{
	    entries.size(), entries.data(), sizeof(constants), constants.data()};
	std::vector<Owned<VkShaderModule>> modules;
	std::vector<VkPipelineShaderStageCreateInfo> stages;
	for (const PipelineBuild::Stage &stage : build.stages)
	{
		VkPipelineShaderStageCreateInfo &info = stages.emplace_back();
		info.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
		info.stage = stage.stage;
		info.module = modules.emplace_back(MakeModule(*m_pDeviceContext, stage));
		info.pName = "main";
		info.pSpecializationInfo = &specialisation;
	}

	VkPipelineVertexInputStateCreateInfo vertexInput{};
	vertexInput.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
	const VkVertexInputBindingDescription meshBinding = VertexBindingDescription();
	const auto meshAttributes = VertexAttributeDescriptions();
	const VkVertexInputBindingDescription lineBinding{
	    0, sizeof(LineVertex), VK_VERTEX_INPUT_RATE_VERTEX};
	const std::array<VkVertexInputAttributeDescription, 2> lineAttributes{{
	    {0, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(LineVertex, position)},
	    {1, 0, VK_FORMAT_R32G32B32A32_SFLOAT, offsetof(LineVertex, color)},
	}};
	const VkVertexInputBindingDescription overlayBinding{
	    0, sizeof(OverlayVertex), VK_VERTEX_INPUT_RATE_VERTEX};
	const std::array<VkVertexInputAttributeDescription, 3> overlayAttributes{{
	    {0, 0, VK_FORMAT_R32G32_SFLOAT, offsetof(OverlayVertex, position)},
	    {1, 0, VK_FORMAT_R8G8B8A8_UNORM, offsetof(OverlayVertex, color)},
	    {2, 0, VK_FORMAT_R32G32_SFLOAT, offsetof(OverlayVertex, uv)},
	}};
	if (state.vertices == VertexLayout::Mesh || state.vertices == VertexLayout::Plant)
	{
		constexpr std::uint32_t kPlantAttributes = 2;
		vertexInput.vertexBindingDescriptionCount = 1;
		vertexInput.pVertexBindingDescriptions = &meshBinding;
		vertexInput.vertexAttributeDescriptionCount =
		    state.vertices == VertexLayout::Plant ? kPlantAttributes
		                                          : static_cast<uint32_t>(meshAttributes.size());
		vertexInput.pVertexAttributeDescriptions = meshAttributes.data();
	}
	else if (state.vertices == VertexLayout::Line)
	{
		vertexInput.vertexBindingDescriptionCount = 1;
		vertexInput.pVertexBindingDescriptions = &lineBinding;
		vertexInput.vertexAttributeDescriptionCount = static_cast<uint32_t>(lineAttributes.size());
		vertexInput.pVertexAttributeDescriptions = lineAttributes.data();
	}
	else if (state.vertices == VertexLayout::Overlay)
	{
		vertexInput.vertexBindingDescriptionCount = 1;
		vertexInput.pVertexBindingDescriptions = &overlayBinding;
		vertexInput.vertexAttributeDescriptionCount = static_cast<uint32_t>(overlayAttributes.size());
		vertexInput.pVertexAttributeDescriptions = overlayAttributes.data();
	}

	VkPipelineInputAssemblyStateCreateInfo inputAssembly{};
	inputAssembly.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
	inputAssembly.topology = state.topology;

	VkPipelineViewportStateCreateInfo viewportState{};
	viewportState.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
	viewportState.viewportCount = 1;
	viewportState.scissorCount = 1;

	VkPipelineRasterizationStateCreateInfo rasterizer{};
	rasterizer.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
	rasterizer.polygonMode = VK_POLYGON_MODE_FILL;
	rasterizer.lineWidth = 1.0f;
	rasterizer.cullMode = state.cullMode;
	rasterizer.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
	rasterizer.depthClampEnable = state.depthClamp ? VK_TRUE : VK_FALSE;
	if (state.depthBiasConstant != 0.0f || state.depthBiasSlope != 0.0f)
	{
		rasterizer.depthBiasEnable = VK_TRUE;
		rasterizer.depthBiasConstantFactor = state.depthBiasConstant;
		rasterizer.depthBiasSlopeFactor = state.depthBiasSlope;
	}

	VkPipelineMultisampleStateCreateInfo multisampling{};
	multisampling.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
	multisampling.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;

	VkPipelineDepthStencilStateCreateInfo depthStencil{};
	depthStencil.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO;
	depthStencil.depthTestEnable = state.depthTest ? VK_TRUE : VK_FALSE;
	depthStencil.depthWriteEnable = state.depthWrite ? VK_TRUE : VK_FALSE;
	depthStencil.depthCompareOp = state.depthCompare;
	if (state.stencilTest)
	{
		depthStencil.stencilTestEnable = VK_TRUE;
		const VkStencilOpState face{
		    VK_STENCIL_OP_KEEP,
		    state.stencilPass,
		    VK_STENCIL_OP_KEEP,
		    state.stencilCompare,
		    state.stencilCompareMask,
		    state.stencilWriteMask,
		    0};
		depthStencil.front = face;
		depthStencil.back = face;
	}

	VkPipelineColorBlendAttachmentState blendAttachment{};
	blendAttachment.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
	                                 VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
	if (state.blend == BlendMode::Alpha)
	{
		blendAttachment.blendEnable = VK_TRUE;
		blendAttachment.srcColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA;
		blendAttachment.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
		blendAttachment.colorBlendOp = VK_BLEND_OP_ADD;
		blendAttachment.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
		blendAttachment.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
		blendAttachment.alphaBlendOp = VK_BLEND_OP_ADD;
	}
	else if (state.blend == BlendMode::Premultiplied)
	{
		blendAttachment.blendEnable = VK_TRUE;
		blendAttachment.srcColorBlendFactor = VK_BLEND_FACTOR_ONE;
		blendAttachment.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
		blendAttachment.colorBlendOp = VK_BLEND_OP_ADD;
		blendAttachment.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
		blendAttachment.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
		blendAttachment.alphaBlendOp = VK_BLEND_OP_ADD;
	}
	else if (state.blend == BlendMode::Additive)
	{
		blendAttachment.blendEnable = VK_TRUE;
		blendAttachment.srcColorBlendFactor = VK_BLEND_FACTOR_ONE;
		blendAttachment.dstColorBlendFactor = VK_BLEND_FACTOR_ONE;
		blendAttachment.colorBlendOp = VK_BLEND_OP_ADD;
		blendAttachment.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
		blendAttachment.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
		blendAttachment.alphaBlendOp = VK_BLEND_OP_ADD;
	}
	else if (state.blend == BlendMode::Transmissive)
	{
		blendAttachment.blendEnable = VK_TRUE;
		blendAttachment.srcColorBlendFactor = VK_BLEND_FACTOR_ONE;
		blendAttachment.dstColorBlendFactor = VK_BLEND_FACTOR_SRC1_COLOR;
		blendAttachment.colorBlendOp = VK_BLEND_OP_ADD;
		blendAttachment.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
		blendAttachment.dstAlphaBlendFactor = VK_BLEND_FACTOR_SRC1_ALPHA;
		blendAttachment.alphaBlendOp = VK_BLEND_OP_ADD;
	}

	else if (state.blend == BlendMode::Reflected)
	{
		blendAttachment.blendEnable = VK_TRUE;
		blendAttachment.srcColorBlendFactor = VK_BLEND_FACTOR_ONE;
		blendAttachment.dstColorBlendFactor = VK_BLEND_FACTOR_ONE;
		blendAttachment.colorBlendOp = VK_BLEND_OP_ADD;
		blendAttachment.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
		blendAttachment.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
		blendAttachment.alphaBlendOp = VK_BLEND_OP_MIN;
	}

	if (!state.colorWrite)
		blendAttachment.colorWriteMask = 0;

	// The targets after the first, when there are any, take what is written whole.
	VkPipelineColorBlendAttachmentState wholeAttachment{};
	wholeAttachment.colorWriteMask = blendAttachment.colorWriteMask;
	const std::array<VkPipelineColorBlendAttachmentState, 3> blendAttachments{
	    blendAttachment, wholeAttachment, wholeAttachment};
	const std::array<VkFormat, 3> colorFormats{
	    state.colorFormat, state.secondColorFormat, state.thirdColorFormat};
	const uint32_t colorCount = depthOnly                                        ? 0u
	                            : state.thirdColorFormat != VK_FORMAT_UNDEFINED  ? 3u
	                            : state.secondColorFormat != VK_FORMAT_UNDEFINED ? 2u
	                                                                             : 1u;
	VkPipelineColorBlendStateCreateInfo blending{};
	blending.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
	blending.attachmentCount = colorCount;
	blending.pAttachments = blendAttachments.data();

	// The stencil reference is the draw's, so a batch's marks need no pipeline of their own; a mesh's
	// front face is its batch's, turned where its transform mirrors (BatchKey::mirrored), so a
	// mirrored draw needs none either.
	std::vector<VkDynamicState> dynamicStates{VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
	if (state.stencilTest)
		dynamicStates.push_back(VK_DYNAMIC_STATE_STENCIL_REFERENCE);
	if (state.vertices == VertexLayout::Mesh || meshlets)
		dynamicStates.push_back(VK_DYNAMIC_STATE_FRONT_FACE);
	VkPipelineDynamicStateCreateInfo dynamicState{};
	dynamicState.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
	dynamicState.dynamicStateCount = static_cast<uint32_t>(dynamicStates.size());
	dynamicState.pDynamicStates = dynamicStates.data();

	CacheHit hit;
	VkPipelineRenderingCreateInfo rendering{};
	rendering.sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO;
	rendering.pNext = &hit.info;
	rendering.colorAttachmentCount = colorCount;
	rendering.pColorAttachmentFormats = colorFormats.data();
	rendering.depthAttachmentFormat = state.depthFormat;
	rendering.stencilAttachmentFormat = state.stencilFormat;

	VkGraphicsPipelineCreateInfo pipelineInfo{};
	pipelineInfo.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
	pipelineInfo.pNext = &rendering;
	pipelineInfo.stageCount = static_cast<uint32_t>(stages.size());
	pipelineInfo.pStages = stages.data();

	// A mesh pipeline has neither: its stages make their own vertices and primitives.
	pipelineInfo.pVertexInputState = meshlets ? nullptr : &vertexInput;
	pipelineInfo.pInputAssemblyState = meshlets ? nullptr : &inputAssembly;
	pipelineInfo.pViewportState = &viewportState;
	pipelineInfo.pRasterizationState = &rasterizer;
	pipelineInfo.pMultisampleState = &multisampling;
	pipelineInfo.pDepthStencilState = &depthStencil;
	pipelineInfo.pColorBlendState = &blending;
	pipelineInfo.pDynamicState = &dynamicState;
	pipelineInfo.layout = key.layout;

	VkPipeline pipeline = VK_NULL_HANDLE;
	if (vkCreateGraphicsPipelines(device, m_cache, 1, &pipelineInfo, nullptr, &pipeline) != VK_SUCCESS)
		throw std::runtime_error("failed to create the pipeline for program '" + key.program + "'");
	m_pDeviceContext->SetDebugName(pipeline, "pipeline-" + key.program);
	return {Owned<VkPipeline>{device, pipeline}, hit.Hit()};
}


std::pair<Owned<VkPipeline>, bool> PipelineCache::CreateCompute(const PipelineBuild &build) const
{
	const std::string &program = build.key.program;
	const VkDevice device = m_pDeviceContext->GetLogicalDevice();
	const Owned<VkShaderModule> module = MakeModule(*m_pDeviceContext, build.stages.front());

	CacheHit hit;
	VkComputePipelineCreateInfo pipelineInfo{};
	pipelineInfo.sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO;
	pipelineInfo.pNext = &hit.info;
	pipelineInfo.stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
	pipelineInfo.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
	pipelineInfo.stage.module = module;
	pipelineInfo.stage.pName = "main";
	pipelineInfo.layout = build.key.layout;

	VkPipeline pipeline = VK_NULL_HANDLE;
	if (vkCreateComputePipelines(device, m_cache, 1, &pipelineInfo, nullptr, &pipeline) != VK_SUCCESS)
		throw std::runtime_error("failed to create the compute pipeline for program '" + program + "'");
	m_pDeviceContext->SetDebugName(pipeline, "pipeline-" + program);
	return {Owned<VkPipeline>{device, pipeline}, hit.Hit()};
}
} // namespace Jettison::Render
