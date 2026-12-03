#pragma once

#include <vulkan/vulkan.h>

#include <compare>
#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <utility>

#include "vulkan/ProgramFiles.h"

namespace Jettison::Render
{
class DeviceContext;

// The vertex stream a program reads.
enum class VertexLayout
{
	None,    // generated from the vertex index: the fullscreen triangle
	Mesh,    // Render::Vertex
	Line,    // Render::LineVertex
	Overlay, // Render::OverlayVertex

	// None: the meshlet stages fetch their own (meshlets.glsl). The program's task stage is every
	// meshlet program's (kMeshletTaskProgram) and its mesh stage its own, in the vertex stage's place.
	Meshlets,
};

// The specialisation constant a program's stages read their variants from: constant_id 0, a uint.
inline constexpr std::uint32_t kVariantsConstant = 0;

// The specialisation constant a material program reads the material sampler's anisotropy from
// (DeviceContext::MaterialAnisotropy, material.glsl's kMaterialAnisotropy): constant_id 1, a float.
// Only a program whose descriptor asks for it (ProgramDefinition::materialAnisotropy, PipelineKey's)
// is given it, and of its stages only those that declare it a float (DeclaresFloatConstant): a game's
// shader may hold a constant of its own at that id.
inline constexpr std::uint32_t kAnisotropyConstant = 1;

// The program whose task stage every meshlet program has: shaders/meshlet.task.spv.
inline constexpr const char *kMeshletTaskProgram = "meshlet";

enum class BlendMode
{
	Opaque,
	// Straight alpha, composited "over": source alpha, one minus source alpha.
	Alpha,
	// Alpha premultiplied into the colour, composited "over": one, one minus source alpha.
	Premultiplied,
	// Added to what is there: one, one.
	Additive,
	// Dual-source: the first output is the light added, the second what is let through of what is
	// behind, by colour (one, the second source's colour), so tinted glass tints what it is over.
	// The device's dualSrcBlend, which the renderer requires.
	Transmissive,
};

// Everything about a graphics pipeline other than its shaders and layout: the vertex stream, the
// rasteriser, the depth test, blending, and the attachments dynamic rendering will give it.
// Viewport and scissor are dynamic state, so no pipeline depends on the window's size and a
// resize rebuilds none of them. A state with no colour format is depth only, and its program is a
// vertex stage alone unless it has a fragment stage, as an alpha-tested cascade's has.
struct RenderState
{
	VertexLayout vertices{VertexLayout::Mesh};
	VkPrimitiveTopology topology{VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST};
	VkCullModeFlags cullMode{VK_CULL_MODE_BACK_BIT};
	bool depthTest{true};
	bool depthWrite{true};
	VkCompareOp depthCompare{VK_COMPARE_OP_LESS};

	// Depth clamped to the viewport's range rather than clipped by it, so a caster nearer the sun
	// than a shadow map reaches is still drawn (the device is required to have depthClamp).
	bool depthClamp{false};

	// The rasteriser's depth bias, constant and by slope; none when both are zero.
	float depthBiasConstant{0.0f};
	float depthBiasSlope{0.0f};

	// The stencil test, with the reference set per draw as dynamic state when it is on: what a
	// fragment's stencil is compared with, under the compare mask, and what is written, under the
	// write mask, where it passes both tests.
	bool stencilTest{false};
	VkCompareOp stencilCompare{VK_COMPARE_OP_ALWAYS};
	VkStencilOp stencilPass{VK_STENCIL_OP_KEEP};
	std::uint8_t stencilCompareMask{0xff};
	std::uint8_t stencilWriteMask{0};
	BlendMode blend{BlendMode::Opaque};

	// Off for a draw into the stencil alone that still has the rendering's colour attachment, such as
	// the UI's clip mask.
	bool colorWrite{true};
	VkFormat colorFormat{VK_FORMAT_UNDEFINED};

	// A second colour target, written as it is, never blended: the depth prepass's object IDs.
	VkFormat secondColorFormat{VK_FORMAT_UNDEFINED};
	VkFormat depthFormat{VK_FORMAT_UNDEFINED};

	// The rendering's stencil attachment, which is the depth target's own aspect where both are
	// attached.
	VkFormat stencilFormat{VK_FORMAT_UNDEFINED};
	VkSampleCountFlagBits samples{VK_SAMPLE_COUNT_1_BIT};

	// The fragment stage's first output's alpha is its coverage of the pixel's samples, as an
	// alpha-tested surface's is (docs/rendering.md, "Alpha-tested materials").
	bool alphaToCoverage{false};

	friend auto operator<=>(const RenderState &, const RenderState &) = default;
};

// A program is a name: "mesh" is shaders/mesh.vert.spv and shaders/mesh.frag.spv, found through
// the asset tree's mounts, so a mod can supply a program over the base one; a depth-only program,
// such as "shadow_depth", is its vertex stage alone. The layout is the renderer's, made once for
// its lifetime, so keying on its handle cannot outlive it.
struct PipelineKey
{
	std::string program;
	RenderState state;
	VkPipelineLayout layout{VK_NULL_HANDLE};

	// The program's variants (Render::ProgramVariant), given to every stage as specialisation
	// constant kVariantsConstant, so each set of them is a pipeline of its own.
	std::uint32_t variants{0};

	// The program takes the material sampler's anisotropy (kAnisotropyConstant), as its descriptor
	// says, not as its SPIR-V's names do, which an optimiser may strip.
	bool materialAnisotropy{false};

	friend auto operator<=>(const PipelineKey &, const PipelineKey &) = default;
};

// A pipeline of the cache's, read through the cache's slot each time it is bound, so the one a
// program's reload builds (PipelineCache::ReloadChanged) is what every holder binds from then on.
// Valid until the cache's Destroy.
class PipelineRef
{
  public:
	PipelineRef() = default;

	// Empty, as a holder's VK_NULL_HANDLE is.
	PipelineRef(std::nullptr_t)
	{
	}

	explicit PipelineRef(const VkPipeline &slot) : m_pSlot{&slot}
	{
	}

	operator VkPipeline() const
	{
		return m_pSlot != nullptr ? *m_pSlot : VK_NULL_HANDLE;
	}

  private:
	const VkPipeline *m_pSlot{nullptr};
};

// Pipelines by program and render state, made the first time each is asked for and kept until
// Destroy. The renderer asks for its passes' pipelines at start-up, so a missing or broken program
// is a start-up error naming its file, not a frame that throws.
class PipelineCache
{
  public:
	PipelineCache(std::shared_ptr<DeviceContext> pDeviceContext, const Vfs::FileSystem &assets);

	PipelineCache(const PipelineCache &) = delete;

	PipelineCache &operator=(const PipelineCache &) = delete;

	PipelineRef Get(const PipelineKey &key);

	// A compute program is one stage, shaders/<program>.comp.spv, with nothing else to vary.
	PipelineRef GetCompute(const std::string &program, VkPipelineLayout layout);

	// Whether a program has a meshlet variant: a mesh stage (VertexLayout::Meshlets).
	bool HasMeshStage(const std::string &program) const
	{
		return m_files.Has(program, ShaderStage::Mesh);
	}

	// Builds again every pipeline of each program whose SPIR-V changed on the disk, and returns how
	// many programs were. A program's pipelines are replaced together once all of them build, and
	// the old ones destroyed after the device is idle; one that does not build keeps those it had,
	// logged once, naming the file, and is tried again when a file of it changes again. Between
	// frames only: no command buffer may be being recorded.
	std::size_t ReloadChanged();

	std::size_t Size() const
	{
		return m_pipelines.size() + m_computePipelines.size();
	}

	void Destroy();

  private:
	// A stage's module, and whether it declares kAnisotropyConstant a float, as material.glsl does.
	struct Module
	{
		VkShaderModule handle{VK_NULL_HANDLE};
		bool anisotropy{false};
	};

	Module LoadModule(const std::string &program, ShaderStage stage);

	VkPipeline Create(const PipelineKey &key);

	VkPipeline CreateCompute(const std::string &program, VkPipelineLayout layout);

	std::shared_ptr<DeviceContext> m_pDeviceContext;
	ProgramFiles m_files;

	// A map's elements stay where they are as others are added, so a PipelineRef can hold one.
	std::map<PipelineKey, VkPipeline> m_pipelines;
	std::map<std::pair<std::string, VkPipelineLayout>, VkPipeline> m_computePipelines;
};
} // namespace Jettison::Render
