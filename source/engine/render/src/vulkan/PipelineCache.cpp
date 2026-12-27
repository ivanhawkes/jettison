#include "vulkan/PipelineCache.h"

#include <array>
#include <cstddef>
#include <exception>
#include <format>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "RenderLog.h"
#include "vulkan/DeviceContext.h"
#include "vulkan/Model.h"
#include <jettison/core/Log.h>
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
} // namespace


PipelineCache::PipelineCache(
    std::shared_ptr<DeviceContext> pDeviceContext, const Vfs::FileSystem &assets)
    : m_pDeviceContext{std::move(pDeviceContext)}, m_files{assets}
{
}


PipelineRef PipelineCache::Get(const PipelineKey &key)
{
	if (const auto found = m_pipelines.find(key); found != m_pipelines.end())
		return PipelineRef{found->second};
	return PipelineRef{m_pipelines.emplace(key, Create(key)).first->second};
}


PipelineRef PipelineCache::GetCompute(const std::string &program, VkPipelineLayout layout)
{
	const auto key = std::make_pair(program, layout);
	if (const auto found = m_computePipelines.find(key); found != m_computePipelines.end())
		return PipelineRef{found->second};
	return PipelineRef{m_computePipelines.emplace(key, CreateCompute(program, layout)).first->second};
}


std::vector<std::string> PipelineCache::ReloadChanged()
{
	std::vector<Owned<VkPipeline>> replaced;
	std::vector<std::string> reloaded;
	for (const auto &[program, paths] : m_files.TakeChanged())
	{
		// Every pipeline of the program built before any is replaced, so one that fails leaves the
		// program as it was rather than half new.
		std::vector<std::pair<Owned<VkPipeline> *, Owned<VkPipeline>>> built;
		try
		{
			// The task stage is every meshlet program's.
			for (auto &[key, pipeline] : m_pipelines)
				if (key.program == program ||
				    (program == kMeshletTaskProgram && key.state.vertices == VertexLayout::Meshlets))
					built.emplace_back(&pipeline, Create(key));
			for (auto &[key, pipeline] : m_computePipelines)
				if (key.first == program)
					built.emplace_back(&pipeline, CreateCompute(key.first, key.second));
		}
		catch (const std::exception &error)
		{
			Core::Log(
			    Core::Severity::Warning, kRender,
			    "'{}' changed, and program '{}' did not build again ({}); it keeps its pipelines",
			    paths.front(), program, error.what());
			continue;
		}
		for (auto &[pSlot, pipeline] : built)
		{
			replaced.push_back(std::move(*pSlot));
			*pSlot = std::move(pipeline);
		}
		reloaded.push_back(program);
		for (const std::string &path : paths)
			Core::Log(Core::Severity::Debug, Core::kResourceLog, "'{}' reloaded", path);
	}

	// The frames in flight may still be drawing with what was replaced. A reload is a developer's
	// edit, rare enough for a wait on the device rather than a queue of retired pipelines.
	if (!replaced.empty())
		check_vk_result(m_pDeviceContext->WaitIdle());
	replaced.clear();
	return reloaded;
}


Owned<VkShaderModule> PipelineCache::LoadModule(const std::string &program, ShaderStage stage)
{
	const auto code = m_files.Read(program, stage);
	const std::string path = ProgramFilePath(program, stage);
	Owned<VkShaderModule> module = m_pDeviceContext->CreateShaderModule(code, path);
	m_pDeviceContext->SetDebugName(module, path);
	return module;
}


Owned<VkPipeline> PipelineCache::Create(const PipelineKey &key)
{
	const std::string name = EventName(key);
	const Profile::ScopedEvent event{kPipelineEvents, name};
	const RenderState &state = key.state;
	const VkDevice device = m_pDeviceContext->GetLogicalDevice();

	// A depth-only pass writes no colour, and a program for it has no fragment stage to load unless it
	// tests what it draws, as an alpha-tested cascade's does. A meshlet program's task and mesh stages
	// stand where the vertex stage would.
	const bool depthOnly = state.colorFormat == VK_FORMAT_UNDEFINED;
	const bool meshlets = state.vertices == VertexLayout::Meshlets;
	std::vector<std::pair<VkShaderStageFlagBits, Owned<VkShaderModule>>> modules;
	const auto load = [&](const std::string &program, ShaderStage stage, VkShaderStageFlagBits bit)
	{ modules.emplace_back(bit, LoadModule(program, stage)); };
	if (meshlets)
	{
		load(kMeshletTaskProgram, ShaderStage::Task, VK_SHADER_STAGE_TASK_BIT_EXT);
		load(key.program, ShaderStage::Mesh, VK_SHADER_STAGE_MESH_BIT_EXT);
	}
	else
		load(key.program, ShaderStage::Vertex, VK_SHADER_STAGE_VERTEX_BIT);
	if (!depthOnly || m_files.Has(key.program, ShaderStage::Fragment))
		load(key.program, ShaderStage::Fragment, VK_SHADER_STAGE_FRAGMENT_BIT);

	// A stage that declares no such constant ignores it.
	const std::array<std::uint32_t, 3> constants{
	    key.variants, key.depthLaid ? VK_TRUE : VK_FALSE, key.mirrors ? VK_TRUE : VK_FALSE};
	const std::array<VkSpecializationMapEntry, 3> entries{{
	    {kVariantsConstant, 0, sizeof(std::uint32_t)},
	    {kDepthLaidConstant, sizeof(std::uint32_t), sizeof(VkBool32)},
	    {kMirrorsConstant, 2 * sizeof(std::uint32_t), sizeof(VkBool32)},
	}};
	const VkSpecializationInfo specialisation{
	    entries.size(), entries.data(), sizeof(constants), constants.data()};
	std::vector<VkPipelineShaderStageCreateInfo> stages;
	for (const auto &[stage, module] : modules)
	{
		VkPipelineShaderStageCreateInfo &info = stages.emplace_back();
		info.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
		info.stage = stage;
		info.module = module;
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
	if (state.vertices == VertexLayout::Mesh)
	{
		vertexInput.vertexBindingDescriptionCount = 1;
		vertexInput.pVertexBindingDescriptions = &meshBinding;
		vertexInput.vertexAttributeDescriptionCount = static_cast<uint32_t>(meshAttributes.size());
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

	VkPipelineRenderingCreateInfo rendering{};
	rendering.sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO;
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
	if (vkCreateGraphicsPipelines(device, VK_NULL_HANDLE, 1, &pipelineInfo, nullptr, &pipeline) !=
	    VK_SUCCESS)
		throw std::runtime_error("failed to create the pipeline for program '" + key.program + "'");
	m_pDeviceContext->SetDebugName(pipeline, "pipeline-" + key.program);
	return {device, pipeline};
}


Owned<VkPipeline> PipelineCache::CreateCompute(const std::string &program, VkPipelineLayout layout)
{
	const Profile::ScopedEvent event{kPipelineEvents, program};
	const VkDevice device = m_pDeviceContext->GetLogicalDevice();
	const Owned<VkShaderModule> module = LoadModule(program, ShaderStage::Compute);

	VkComputePipelineCreateInfo pipelineInfo{};
	pipelineInfo.sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO;
	pipelineInfo.stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
	pipelineInfo.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
	pipelineInfo.stage.module = module;
	pipelineInfo.stage.pName = "main";
	pipelineInfo.layout = layout;

	VkPipeline pipeline = VK_NULL_HANDLE;
	if (vkCreateComputePipelines(device, VK_NULL_HANDLE, 1, &pipelineInfo, nullptr, &pipeline) !=
	    VK_SUCCESS)
		throw std::runtime_error("failed to create the compute pipeline for program '" + program + "'");
	m_pDeviceContext->SetDebugName(pipeline, "pipeline-" + program);
	return {device, pipeline};
}
} // namespace Jettison::Render
