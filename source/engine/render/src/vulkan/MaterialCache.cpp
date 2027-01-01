#include "vulkan/MaterialCache.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdint>
#include <exception>
#include <format>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

#include "RenderLog.h"
#include "vulkan/Model.h"
#include "vulkan/SceneDraws.h"
#include "vulkan/TextureUpload.h"
#include "vulkan/WaterTiles.h"
#include <glm/gtc/packing.hpp>
#include <jettison/core/Bytes.h>
#include <jettison/core/Log.h>
#include <jettison/jobs/IoWorker.h>
#include <jettison/math/Integer.h>
#include <jettison/profile/FrameEvents.h>
#include <jettison/render/GeometryBudget.h>
#include <jettison/resource/ResourceManager.h>
#include <jettison/vfs/FileSystem.h>

namespace Jettison::Render
{
namespace
{
// The program every draw without a material of its own uses.
constexpr const char *kDefaultProgram = "mesh";

// A refractive program's parameter of this name is water's waves (docs/rendering.md, "Water").
constexpr std::string_view kWavesParameter = "waves";
constexpr std::string_view kSwellParameter = "swell";

// What draws water's surface for a camera in it, whatever program does from above.
constexpr const char *kBeneathProgram = "water_beneath";
constexpr std::string_view kVolumeParameter = "volume";
constexpr std::string_view kDeepParameter = "deep";

// The programs a masked material is drawn by in the depth prepass and the cascades (alpha_test.glsl).
constexpr const char *kPrepassMaskedProgram = "depth_prepass_masked";

// The programs that write the movement of what is drawn over a surface and lays no depth, a refractive
// material and a fringe of soft coverage.
constexpr const char *kOverlaidMotionProgram = "overlaid_motion";
constexpr const char *kOverlaidMotionWaterProgram = "overlaid_motion_water";
constexpr const char *kOverlaidMotionMaskedProgram = "overlaid_motion_masked";
constexpr const char *kShadowMaskedProgram = "shadow_depth_masked";

// How much finer than a pixel the materials' textures are read, in levels: temporal anti-aliasing's
// samples, spread over the pixel, are averaged over it, so what is finer than one of them is
// smoothed as the levels' own filter would smooth it.
constexpr float kTemporalMipBias = -0.5f;

// The shaders' own source, as C++: the slot a masked material's shadow samples (alpha_test.glsl).
namespace Glsl
{
using namespace glm;
#define JETTISON_ALPHA_TEST_LAYOUT
#include "alpha_test.glsl"
#undef JETTISON_ALPHA_TEST_LAYOUT
#define JETTISON_PARTICLE_SHEET_LAYOUT
#include "particle_sheet.glsl"
#undef JETTISON_PARTICLE_SHEET_LAYOUT
#include "cost.glsl"
} // namespace Glsl

// A material block's slot indices go four to a vec4 (assets/shaders/include/material_block.glsl).
constexpr std::size_t kSlotsPerVector = 4;
static_assert(Geometry::kMaterialTextureSlots % kSlotsPerVector == 0);

// Each slot's texture coordinate set takes a nibble of the block's slot sets vector, eight to a word.
constexpr std::uint32_t kSetBitsPerSlot = 4;

constexpr std::size_t kSlotSetsPerWord = 8;
static_assert(Geometry::kMaterialTextureSlots % kSlotSetsPerWord == 0);

// The words the slots' sets take, and the vectors those take, the last padded.
constexpr std::size_t kSlotSetWords = Geometry::kMaterialTextureSlots / kSlotSetsPerWord;
constexpr std::size_t kSlotSetVectors = Math::DivideUp(kSlotSetWords, kSlotsPerVector);
static_assert(
    MaterialCache::kBlockParameters ==
    (Geometry::kMaterialTextureSlots / kSlotsPerVector) + kSlotSetVectors + 1);
static_assert(Geometry::MaterialSets::kNoSet < (1u << kSetBitsPerSlot));

// A slot's word holds its texture's element of the table in its low bits and, above them, the level
// the texture's draws sample no finer than, in steps of a 256th of a level
// (material_block.glsl's kMaterialLodShift and kMaterialLodStep).
constexpr std::uint32_t kSlotLodShift = 16;
constexpr std::uint32_t kSlotElementMask = (1u << kSlotLodShift) - 1u;
constexpr float kSlotLodSteps = 256.0f;
static_assert(DeviceContext::kTextureTableSize <= (1u << kSlotLodShift));


// The address of a Model is the key its materials live under, so it is the identifier a reader of
// a validation message has to go look up. Names built from it point at the same model from the
// set, the texture and the vertex buffer.
// The streamed textures' reads in flight at once: each is a texture's levels, up to a whole 4K
// texture's in a read, so a few keep the worker busy without queueing a scene's worth of them before a
// model's file.
constexpr std::uint32_t kMaxTextureReads = 4;


// The least squarely a surface faces the axis its texture is laid along by the metre, the cosine of 55
// degrees (ground.glsl's kGroundLeastFacing): it stretches the texture so much down a slope, which is
// seen as if it repeated that much less often.
constexpr float kLeastLaidFacing = 0.57735f;


// What a streamed texture takes on the device with its levels from first on (TextureSource::bytes).
std::uint64_t StreamBytes(const TextureStream &stream, std::uint32_t first)
{
	const std::uint32_t coarsest = stream.pSource->levels.loadedFirst;
	return stream.pSource->bytes[first <= coarsest ? coarsest - first : 0];
}


// What a texture takes on the device with its levels from first on, or its last alone.
std::uint64_t BytesFrom(const TextureRun &run, std::uint32_t first)
{
	std::uint64_t bytes = 0;
	for (std::uint32_t level = std::min(first, run.levels - 1); level < run.levels; ++level)
		bytes += TextureLevelBytes(
		    run.format, std::max(run.width >> level, 1u), std::max(run.height >> level, 1u));
	return bytes;
}


// A texture read on the I/O worker from the mount it is found in: a cooked KTX 2 file that streams
// (ReadKtx2Levels) by range, its header, then its coarsest levels, which it is uploaded with; any other
// whole, as is one compressed in its pack, which each range would decompress whole. Null for a file in
// no mount.
std::unique_ptr<TextureResource> LoadTexture(
    const Vfs::FileSystem &files, std::string_view path, TranscodeTarget target)
{
	const std::optional<Vfs::FileInfo> info = files.Find(path);
	if (!info)
		return nullptr;
	const auto read = [&](std::uint64_t offset, std::uint64_t size)
	{
		std::optional<std::vector<std::byte>> bytes = files.ReadRangeOf(*info, path, offset, size);
		if (!bytes)
			throw std::runtime_error(std::format("'{}' left its mount as it was read", path));
		return std::move(*bytes);
	};
	auto pTexture = std::make_unique<TextureResource>();
	pTexture->mount = info->mount;
	if (path.ends_with(".ktx2") && info->size >= kKtx2HeaderBytes && !info->compressed)
	{
		const std::vector<std::byte> header = read(0, kKtx2HeaderBytes);
		const std::vector<std::byte> head = read(0, Ktx2HeadBytes(header, info->size, path));
		if (std::optional<Ktx2Levels> levels = ReadKtx2Levels(head, info->size, path))
		{
			const std::uint32_t first = levels->loadedFirst;
			const auto [offset, size] = Ktx2LevelRange(*levels, first);
			pTexture->data = DecodeKtx2Levels(*levels, first, read(offset, size), target, path);

			// Its bytes with its coarsest n levels, counted from the smallest level up.
			std::vector<std::uint64_t> bytes;
			std::uint64_t total = 0;
			for (auto level = static_cast<std::uint32_t>(levels->levels.size()); level-- > 0;)
			{
				total += TextureLevelBytes(
				    pTexture->data.format, std::max(levels->width >> level, 1u),
				    std::max(levels->height >> level, 1u));
				if (level <= first)
					bytes.push_back(total);
			}
			auto pStream = std::make_shared<TextureStream>();
			pStream->pSource = std::make_shared<const TextureSource>(TextureSource{
			    &files, *info, std::string{path}, std::move(*levels), target, std::move(bytes)});
			pStream->first = first;
			pStream->planned = first;
			pTexture->pStream = std::move(pStream);
			return pTexture;
		}
	}
	pTexture->data = DecodeTexture(read(0, info->size), path, target);
	return pTexture;
}
} // namespace


MaterialCache::MaterialCache(
    std::shared_ptr<DeviceContext> pDeviceContext, const Vfs::FileSystem &assets,
    Resource::ResourceManager &resources, PipelineCache &pipelines, std::uint32_t framesInFlight)
    : m_pDeviceContext{std::move(pDeviceContext)}, m_resources{resources}, m_pipelines{pipelines},
      m_assets{assets}, m_descriptors{assets}, m_framesInFlight{framesInFlight},
      m_elementBytes(DeviceContext::kTextureTableSize), m_staging{*m_pDeviceContext, framesInFlight}
{
}


void MaterialCache::Init(
    VkDescriptorSetLayout textureLayout, VkPipelineLayout sceneLayout, VkPipelineLayout rayLayout,
    const RenderState &sceneState, const RenderState &transparentState,
    const RenderState &refractiveState, const RenderState &prepassState, const RenderState &shadowState,
    bool meshlets, const RenderState &glossyState, float glossyReach)
{
	m_sceneLayout = sceneLayout;
	m_rayLayout = rayLayout;
	m_meshlets = meshlets;
	m_sceneState = sceneState;
	m_glossyState = glossyState;
	m_glossyReach = glossyReach;
	m_transparentState = transparentState;
	m_refractiveState = refractiveState;
	m_prepassState = prepassState;
	m_shadowState = shadowState;
	m_transcodeTarget =
	    m_pDeviceContext->HasBlockCompression() ? TranscodeTarget::Bc7 : TranscodeTarget::Rgba8;
	Core::Log(
	    Core::Severity::Info, kRender, "Basis Universal textures transcode to {}",
	    m_transcodeTarget == TranscodeTarget::Bc7 ? "BC7"
	                                              : "RGBA8 (the device has no BC7 in hardware)");

	VkSamplerCreateInfo samplerInfo{};
	samplerInfo.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
	samplerInfo.magFilter = VK_FILTER_LINEAR;
	samplerInfo.minFilter = VK_FILTER_LINEAR;
	samplerInfo.addressModeU = VK_SAMPLER_ADDRESS_MODE_REPEAT;
	samplerInfo.addressModeV = VK_SAMPLER_ADDRESS_MODE_REPEAT;
	samplerInfo.addressModeW = VK_SAMPLER_ADDRESS_MODE_REPEAT;

	// A CPU takes each anisotropic tap in software, and the triplanar program fetches nine texels a
	// pixel: on lavapipe at 640 x 480, the vehicle plating on the display wing's round shapes, seen at
	// grazing angles from 1.5 km, took the orbit scene's opaque pass from 22 ms to 59 ms at 16x and
	// back to 22 ms without it (9d). A hardware device filters at 16x.
	samplerInfo.anisotropyEnable = m_pDeviceContext->IsCpu() ? VK_FALSE : VK_TRUE;
	samplerInfo.maxAnisotropy = m_pDeviceContext->MaterialAnisotropy();
	samplerInfo.borderColor = VK_BORDER_COLOR_INT_OPAQUE_BLACK;
	samplerInfo.compareOp = VK_COMPARE_OP_ALWAYS;
	samplerInfo.mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR;
	samplerInfo.maxLod = VK_LOD_CLAMP_NONE;
	samplerInfo.mipLodBias = kTemporalMipBias;
	const VkDevice device = m_pDeviceContext->GetLogicalDevice();
	VkSampler sampler = VK_NULL_HANDLE;
	if (vkCreateSampler(device, &samplerInfo, nullptr, &sampler) != VK_SUCCESS)
		throw std::runtime_error("failed to create texture sampler");
	m_sampler = {device, sampler};
	m_pDeviceContext->SetDebugName(m_sampler, "material-sampler");
	samplerInfo.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
	samplerInfo.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
	if (vkCreateSampler(device, &samplerInfo, nullptr, &sampler) != VK_SUCCESS)
		throw std::runtime_error("failed to create the texture sampler held to its edges");
	m_edgeSampler = {device, sampler};
	m_pDeviceContext->SetDebugName(m_edgeSampler, "material-edge-sampler");

	const std::array<VkDescriptorPoolSize, 2> poolSizes{{
	    {VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, DeviceContext::kTextureTableSize},
	    {VK_DESCRIPTOR_TYPE_SAMPLER, 2},
	}};
	VkDescriptorPoolCreateInfo poolInfo{};
	poolInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
	poolInfo.flags = VK_DESCRIPTOR_POOL_CREATE_UPDATE_AFTER_BIND_BIT;
	poolInfo.maxSets = 1;
	poolInfo.poolSizeCount = static_cast<uint32_t>(poolSizes.size());
	poolInfo.pPoolSizes = poolSizes.data();
	VkDescriptorPool pool = VK_NULL_HANDLE;
	if (vkCreateDescriptorPool(device, &poolInfo, nullptr, &pool) != VK_SUCCESS)
		throw std::runtime_error("failed to create the texture table's descriptor pool");
	m_texturePool = {device, pool};
	m_pDeviceContext->SetDebugName(m_texturePool, "texture-table-pool");
	VkDescriptorSetAllocateInfo allocInfo{};
	allocInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
	allocInfo.descriptorPool = m_texturePool;
	allocInfo.descriptorSetCount = 1;
	allocInfo.pSetLayouts = &textureLayout;
	if (vkAllocateDescriptorSets(device, &allocInfo, &m_textureSet) != VK_SUCCESS)
		throw std::runtime_error("failed to allocate the texture table");
	m_pDeviceContext->SetDebugName(m_textureSet, "texture-table");
	const std::array<VkDescriptorImageInfo, 2> samplers{{
	    {m_sampler, VK_NULL_HANDLE, VK_IMAGE_LAYOUT_UNDEFINED},
	    {m_edgeSampler, VK_NULL_HANDLE, VK_IMAGE_LAYOUT_UNDEFINED},
	}};
	std::array<VkWriteDescriptorSet, 2> writes{};
	for (std::uint32_t index = 0; index < writes.size(); ++index)
	{
		VkWriteDescriptorSet &write = writes[index];
		write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
		write.dstSet = m_textureSet;
		write.dstBinding = index + 1;
		write.descriptorCount = 1;
		write.descriptorType = VK_DESCRIPTOR_TYPE_SAMPLER;
		write.pImageInfo = &samplers[index];
	}
	vkUpdateDescriptorSets(
	    device, static_cast<std::uint32_t>(writes.size()), writes.data(), 0, nullptr);

	// By TextureFallback, which is their order in the empty table and so their elements: white,
	// black, and a flat tangent-space normal (0, 0, 1), stored as unsigned bytes and so linear.
	const std::array<TextureData, 3> fallbacks{
	    SolidTexture(255, 255, 255, 255, true), SolidTexture(0, 0, 0, 255, true),
	    SolidTexture(128, 128, 255, 255, false)};
	const std::array<const char *, 3> names{"fallback-white", "fallback-black", "fallback-normal"};
	for (std::size_t index = 0; index < fallbacks.size(); ++index)
		(void)Upload(fallbacks[index], names[index], m_fallbackImages[index], m_fallbackViews[index]);

	RegisterLoaders();
	m_pDefaultProgram = &GetProgram(kDefaultProgram);
	std::vector<PipelineRef> asked;
	m_pDefaultProgram->pipelines =
	    Pipelines(kDefaultProgram, *m_pDefaultProgram, m_pDefaultProgram->defaults, asked);
	if (m_pipelines.Settled())
		(void)AllMade(asked);
}


void MaterialCache::KeepRun(TextureResource &texture, std::string_view path)
{
	TextureRun &run = m_runs[std::string{path}];
	const TextureStream *pStream = texture.pStream.get();
	TextureRun now{
	    .width = pStream ? pStream->pSource->levels.width : texture.data.width,
	    .height = pStream ? pStream->pSource->levels.height : texture.data.height,
	    .levels = static_cast<std::uint32_t>(
	        pStream ? pStream->pSource->levels.levels.size() : texture.data.levels.size()),
	    .format = texture.data.format,
	    .texture = texture.texture,
	    .pStream = texture.pStream};

	// Another file in its place is another texture, whose levels are not those wanted before.
	if (run.width == now.width && run.height == now.height)
		now.everWanted = run.everWanted;
	run = std::move(now);
	texture.pRun = &run;
}


void MaterialCache::RegisterLoaders()
{
	if (m_loadersRegistered)
		return;
	const TranscodeTarget target = m_transcodeTarget;
	m_resources.RegisterLoader(
	    Resource::Loader<TextureResource>{
	        .decode = {},
	        .finish =
	            [this](TextureResource &texture, std::string_view path)
	        {
		        TextureStream *pStream = texture.pStream.get();
		        const std::uint32_t element = Upload(
		            texture.data, "texture-" + std::string{path},
		            pStream ? pStream->image : texture.image, pStream ? pStream->view : texture.view);
		        (pStream ? pStream->texture : texture.texture) = element;
		        KeepRun(texture, path);
		        if (pStream)
			        m_streams.insert(
			            std::ranges::find_if(
			                m_streams,
			                [pStream](const std::weak_ptr<TextureStream> &pWeak)
			                {
				                const std::shared_ptr<TextureStream> pOther = pWeak.lock();
				                return pOther && pOther->pSource->path > pStream->pSource->path;
			                }),
			            texture.pStream);

		        // The device has its copy; the CPU one is a texture's worth of memory for nothing.
		        std::vector<std::byte>{}.swap(texture.data.bytes);
	        },
	        .retire =
	            [this](TextureResource &texture)
	        {
		        Retire({m_frame, std::move(texture.image), std::move(texture.view), texture.texture});

		        // A reload's new texture has its element before the old one goes.
		        if (texture.pRun != nullptr && texture.pRun->texture == texture.texture)
			        texture.pRun->texture = kNoTexture;
		        texture.texture = kNoTexture;
		        if (TextureStream *pStream = texture.pStream.get())
		        {
			        Retire(
			            {m_frame, std::move(pStream->image), std::move(pStream->view),
			             pStream->texture});
			        pStream->texture = kNoTexture;
		        }
	        },
	        .keep = true,
	        .load = [target](const Vfs::FileSystem &files, std::string_view path)
	        { return LoadTexture(files, path, target); },
	        .fits = [this](const TextureResource &texture)
	        { return m_staging.Fits(texture.data.bytes.size()); }});
	m_resources.RegisterLoader(
	    Resource::Loader<Geometry::MaterialDefinition>{
	        [](std::span<const std::byte> bytes, std::string_view path)
	        {
		        return std::make_unique<Geometry::MaterialDefinition>(
		            Geometry::ReadMaterial(Core::AsText(bytes), path));
	        },
	        {},
	        {}});
	m_loadersRegistered = true;
}


MaterialCache::~MaterialCache()
{
	Core::Log(
	    Core::Severity::Info, kRender,
	    "Texture streaming: {} reads of levels placed; textures held {:.1f} MiB on the device at most, "
	    "in a budget of {:.1f} MiB",
	    m_streamedReads, static_cast<double>(m_mostTextureBytes) / static_cast<double>(Core::kMebibyte),
	    static_cast<double>(m_textureBudget) / static_cast<double>(Core::kMebibyte));

	// The named materials first: their textures' release retires them into the queue, which goes
	// before them.
	m_named.clear();
	m_lightPictures.clear();
}


void MaterialCache::Forget(const Model &model)
{
	const auto found = m_models.find(&model);
	if (found == m_models.end())
		return;
	for (ModelMaterial &material : found->second.primitives)
		Retire({m_frame, std::move(material.image), std::move(material.view), material.texture});
	m_models.erase(found);
}


std::uint32_t MaterialCache::LightPicture(const std::string &virtualPath)
{
	HeldPicture &picture = m_lightPictures[virtualPath];
	if (picture.texture.Handle().IsNull())
		picture.texture = Resource::Held<TextureResource>{m_resources, virtualPath};
	picture.askedFrame = m_frame;
	const Resource::Status status = m_resources.StatusOf(picture.texture.Handle());
	if (status == Resource::Status::Loading)
		return kNoTexture;
	const TextureResource *pTexture =
	    status == Resource::Status::Ready ? m_resources.TryGet(picture.texture.Handle()) : nullptr;
	if (pTexture == nullptr)
		return 0;
	if (pTexture->pStream)
	{
		pTexture->pStream->wanted = 0;
		pTexture->pStream->lastWant = m_frame;
	}
	pTexture->pRun->everWanted = 0;
	return pTexture->Element();
}


void MaterialCache::ReleaseUnresolved()
{
	std::erase_if(m_named, [this](const auto &entry) { return entry.second.resolvedFrame != m_frame; });
	std::erase_if(
	    m_lightPictures, [this](const auto &entry) { return entry.second.askedFrame != m_frame; });
}


void MaterialCache::BeginFrame(std::uint64_t frameNumber, std::vector<glm::vec4> &parameters)
{
	m_frame = frameNumber;

	// Frame N's slot fence has been waited on, so frames up to N - kFramesInFlight are done; an
	// item retired at frame R was last recorded by frame R at the latest.
	const auto done = std::stable_partition(
	    m_retired.begin(), m_retired.end(),
	    [&](const Retired &retired) { return retired.frame + m_framesInFlight > frameNumber; });
	for (auto item = done; item != m_retired.end(); ++item)
		Free(*item);
	m_retired.erase(done, m_retired.end());
	StreamTextures();
	m_screenBindings.clear();
	m_waterLengths.clear();
	m_costWords.clear();
	if (m_measuresCosts)
	{
		m_elementCosts.assign(m_elementBytes.size(), 0);
		for (const auto &[path, run] : m_runs)
		{
			const std::shared_ptr<TextureStream> pStream = run.pStream.lock();
			const std::uint32_t element = pStream ? pStream->texture : run.texture;
			if (element == kNoTexture)
				continue;
			const std::uint32_t first = pStream ? pStream->first : 0;
			const std::uint32_t never = run.everWanted == ~std::uint32_t{0}
			                                ? 0
			                                : std::min(run.everWanted, Glsl::kCostLevelMask - 1) + 1;
			m_elementCosts.at(element) =
			    (std::min(first, Glsl::kCostLevelMask) << Glsl::kCostLoadedShift) |
			    (never << Glsl::kCostNeverShift);
		}
	}

	parameters.clear();
	if (m_pDefaultProgram != nullptr)
		AppendBlock(
		    FallbackSlots(m_pDefaultProgram->defaults), {}, m_pDefaultProgram->defaults, 0.0,
		    parameters);
}


MaterialCache::Program &MaterialCache::GetProgram(const std::string &name)
{
	if (const auto found = m_programs.find(name); found != m_programs.end())
		return found->second;
	return m_programs.emplace(name, MakeProgram(name)).first->second;
}


MaterialCache::Program MaterialCache::MakeProgram(const std::string &name)
{
	const std::vector<std::byte> bytes = m_descriptors.ReadDescriptor(name);
	Program program;
	program.definition = Geometry::ReadProgram(Core::AsText(bytes), ProgramDescriptorPath(name));
	if (Geometry::CanBeMasked(program.definition) && name != Geometry::kMaskedProgram)
		throw std::runtime_error(
		    std::format(
		        "program '{}' is masked, and only '{}' may be: the masked depth programs cut out as "
		        "its "
		        "fragment stage does, which no other's is held to",
		        name, Geometry::kMaskedProgram));
	if (Geometry::CanBeMasked(program.definition))
		if (const std::optional<std::string> unpaired = UnpairedCoverage(name, program.definition))
		{
			// Drawn whole, its materials cover what their depth does.
			Core::Log(
			    Core::Severity::Warning, kRender, "program '{}' draws its masked materials opaque: {}",
			    name, *unpaired);
			if (program.definition.blend == Geometry::ProgramBlend::Masked)
				program.definition.blend = Geometry::ProgramBlend::Opaque;
			for (Geometry::ProgramVariant &variant : program.definition.variants)
				if (variant.blend == Geometry::ProgramBlend::Masked)
					variant.blend = Geometry::ProgramBlend::Opaque;
		}
	program.defaults = Geometry::ResolveDefaults(program.definition);
	program.rayVariant =
	    m_rayLayout != VK_NULL_HANDLE &&
	    HasVariant(name, kRayVariantSuffix, "no ray-traced shadow of the sun falls on it");
	program.glossyVariant =
	    m_glossyReach > 0.0f && program.rayVariant &&
	    HasVariant(name, kGlossyVariantSuffix, "what is rough mirrors the environment alone");
	const auto blends = [](Geometry::ProgramBlend blend)
	{
		return blend == Geometry::ProgramBlend::Transparent ||
		       blend == Geometry::ProgramBlend::Refractive;
	};
	program.lensVariant =
	    (blends(program.definition.blend) ||
	     std::ranges::any_of(program.definition.variants, blends, &Geometry::ProgramVariant::blend)) &&
	    HasVariant(name, kLensVariantSuffix, "depth of field blurs it as what is behind it");
	program.viewVariant =
	    HasVariant(name, kViewVariantSuffix, "no view shows its surface's own values");
	program.tracedVariants =
	    program.rayVariant && program.definition.blend == Geometry::ProgramBlend::Refractive &&
	    HasVariant(name, kTracedVariantSuffix, "it traces its rays at every pixel") &&
	    HasVariant(name, kLaidVariantSuffix, "it traces its rays at every pixel");
	return program;
}


bool MaterialCache::HasVariant(const std::string &name, const char *suffix, const char *without)
{
	const std::string path = ProgramFilePath(name + suffix, ShaderStage::Fragment);
	const std::optional<Vfs::FileInfo> own =
	    m_descriptors.Locate(name, ProgramFilePath(name, ShaderStage::Fragment));
	const std::optional<Vfs::FileInfo> variant = m_descriptors.Locate(name, path);
	if (own && variant && own->mount == variant->mount)
		return true;
	Core::Log(
	    Core::Severity::Debug, kRender, "program '{}' has no '{}' of its own mount: {}", name, path,
	    without);
	return false;
}


std::optional<std::string> MaterialCache::UnpairedCoverage(
    const std::string &name, const Geometry::ProgramDefinition &definition)
{
	// One mount's files are taken as one build's, whose fragment stage computes the coverage the masked
	// depth programs do; a mount that replaces some of them alone is not.
	const std::string descriptor = ProgramDescriptorPath(name);
	const std::string fragment = ProgramFilePath(name, ShaderStage::Fragment);
	const std::vector<std::byte> code = m_descriptors.Read(name, ShaderStage::Fragment);
	std::vector<std::pair<std::string, std::optional<Vfs::FileInfo>>> files{
	    {descriptor, m_descriptors.Recorded(descriptor)}, {fragment, m_descriptors.Recorded(fragment)}};
	for (const std::string &path :
	     {ProgramFilePath(name, ShaderStage::Vertex),
	      ProgramFilePath(kPrepassMaskedProgram, ShaderStage::Vertex),
	      ProgramFilePath(kPrepassMaskedProgram, ShaderStage::Fragment),
	      ProgramFilePath(kShadowMaskedProgram, ShaderStage::Vertex),
	      ProgramFilePath(kShadowMaskedProgram, ShaderStage::Fragment)})
		files.emplace_back(path, m_descriptors.Locate(name, path));
	const auto mountName = [&](std::size_t mount) { return m_assets.Mounts().at(mount).name; };
	const std::optional<Vfs::FileInfo> &own = files.front().second;
	for (const auto &[path, info] : files)
	{
		// The descriptor's is first, so own is checked before it is compared with.
		if (!info)
			return std::format("no mount has '{}'", path);
		if (info->mount != own->mount)
			return std::format(
			    "'{}' is mount '{}''s and '{}' mount '{}''s", descriptor, mountName(own->mount), path,
			    mountName(info->mount));
	}

	// The bit the fragment stage tests for coverage is the descriptor's masked variant's.
	const std::optional<std::uint32_t> bit = UintConstant(code, kAlphaTestVariantConstant);
	if (!bit)
		return std::format(
		    "'{}' declares no masked variant's bit (specialisation constant {})", fragment,
		    kAlphaTestVariantConstant);
	if (definition.blend == Geometry::ProgramBlend::Masked)
		return std::format(
		    "'{}' masks it whole, and '{}' tests bit {} alone", descriptor, fragment, *bit);
	for (std::size_t variant = 0; variant < definition.variants.size(); ++variant)
		if (definition.variants[variant].blend == Geometry::ProgramBlend::Masked && variant != *bit)
			return std::format(
			    "'{}' masks variant '{}', bit {}, and '{}' tests bit {}", descriptor,
			    definition.variants[variant].name, variant, fragment, *bit);
	return std::nullopt;
}


void MaterialCache::ShowSurfaces()
{
	if (std::exchange(m_showsSurfaces, true))
		return;
	++m_programsRevision;
	std::vector<PipelineRef> asked;
	const Binding shown =
	    Pipelines(kDefaultProgram, *m_pDefaultProgram, m_pDefaultProgram->defaults, asked);
	m_pDefaultProgram->pipelines.viewPipeline = shown.viewPipeline;
	m_pDefaultProgram->pipelines.viewMeshletPipeline = shown.viewMeshletPipeline;
}


std::size_t MaterialCache::ReloadChangedPrograms(std::span<const std::string> rebuilt)
{
	// A program built again from its stages, or one whose descriptor changed when none could be made
	// from it, is a change a material that failed on it may now resolve with: every material resolves
	// again, as for a descriptor read again.
	std::size_t reloaded = 0;
	if (!rebuilt.empty())
		++m_programsRevision;
	for (const auto &[name, paths] : m_descriptors.TakeChanged())
	{
		// Less the stage files the pipeline cache reads too, which its ReloadChanged says.
		const auto sayReloaded = [&]
		{
			for (const std::string &path : paths)
				if (!m_pipelines.Reads(path))
					Core::Log(Core::Severity::Debug, Core::kResourceLog, "'{}' reloaded", path);
		};
		const auto found = m_programs.find(name);
		if (found == m_programs.end())
		{
			++m_programsRevision;
			++reloaded;
			sayReloaded();
			continue;
		}
		try
		{
			Program program = MakeProgram(name);

			// The default program's are drawn with from the next frame, so an edit of it that changes
			// them is waited for.
			if (&found->second == m_pDefaultProgram)
			{
				std::vector<PipelineRef> asked;
				program.pipelines = Pipelines(name, program, program.defaults, asked);
				m_pipelines.Wait();
				(void)AllMade(asked);
			}
			found->second = std::move(program);
		}
		catch (const std::exception &error)
		{
			Core::Log(
			    Core::Severity::Warning, kRender,
			    "'{}' changed, and program '{}' cannot be read again ({}); it keeps its descriptor",
			    paths.front(), name, error.what());
			continue;
		}
		++m_programsRevision;
		++reloaded;
		sayReloaded();
	}
	return reloaded;
}


RenderState MaterialCache::OverlaidMotionState(VkCullModeFlags cullMode) const
{
	RenderState motion = m_prepassState;
	motion.colorFormat = motion.thirdColorFormat;
	motion.secondColorFormat = VK_FORMAT_UNDEFINED;
	motion.thirdColorFormat = VK_FORMAT_UNDEFINED;
	motion.depthWrite = false;
	motion.cullMode = cullMode;
	return motion;
}


RenderState MaterialCache::LensState(VkCullModeFlags cullMode) const
{
	RenderState lens = m_transparentState;
	lens.colorFormat = kMotionFormat;
	lens.stencilFormat = VK_FORMAT_UNDEFINED;
	lens.blend = BlendMode::Premultiplied;
	lens.cullMode = cullMode;
	return lens;
}


std::size_t MaterialCache::WaterLength(float metres)
{
	auto found = std::ranges::find(m_waterLengths, metres);
	if (found == m_waterLengths.end() && m_waterLengths.size() < WaterTiles::kLengths)
		found = m_waterLengths.insert(found, metres);
	else if (found == m_waterLengths.end())
		found = std::ranges::min_element(
		    m_waterLengths, {}, [metres](float length) { return std::abs(length - metres); });
	return static_cast<std::size_t>(found - m_waterLengths.begin());
}


MaterialCache::Binding MaterialCache::Pipelines(
    const std::string &name, const Program &program, const Geometry::ResolvedMaterial &material,
    std::vector<PipelineRef> &asked, std::uint32_t meshletReads)
{
	const auto ask = [&](const PipelineKey &key) { return asked.emplace_back(m_pipelines.Ask(key)); };
	const std::uint32_t variants = material.variants;
	const bool mirrors = Geometry::MayMirror(program.definition, material);
	const Geometry::ProgramDefinition &definition = program.definition;
	const std::string rayName = name + kRayVariantSuffix;
	const Geometry::ProgramBlend blend = Geometry::BlendOf(definition, variants);
	const bool masked = blend == Geometry::ProgramBlend::Masked;
	Binding binding;
	binding.transparent =
	    blend == Geometry::ProgramBlend::Transparent || blend == Geometry::ProgramBlend::Refractive;
	binding.refractive = Geometry::ReadsOpaqueCopy(definition, variants);
	binding.fades = definition.fades;
	binding.ownAir = definition.ownAir;
	binding.restless = definition.restless;
	const auto named = [&](std::string_view parameter) -> std::optional<std::uint32_t>
	{
		const auto found =
		    std::ranges::find(definition.parameters, parameter, &Geometry::ProgramParameter::name);
		if (!binding.refractive || found == definition.parameters.end())
			return std::nullopt;
		return static_cast<std::uint32_t>(found - definition.parameters.begin());
	};
	binding.waves = named(kWavesParameter);
	if (binding.waves)
	{
		const auto value = [&](std::string_view parameter)
		{
			const auto place = named(parameter);
			return place ? material.parameters.at(*place) : glm::vec4{0.0f};
		};
		binding.water.volume = value(kVolumeParameter);
		binding.water.deep = value(kDeepParameter);
		m_hasWater = true;
	}
	binding.doubleSided = Geometry::DoubleSided(definition, variants);
	binding.leaf = material.hit == Geometry::ProgramHit::Leaf;
	binding.tints = Geometry::TintsLight(definition, material);
	for (std::size_t bit = 0; bit < definition.variants.size(); ++bit)
		if ((variants & (1u << bit)) != 0 &&
		    (definition.variants[bit].name == "skin" || definition.variants[bit].name == "hair"))
			binding.closeShadowed = true;
		else if ((variants & (1u << bit)) != 0 && definition.variants[bit].name == kSwellParameter)
			binding.swell = named(kSwellParameter);
	RenderState state = blend == Geometry::ProgramBlend::Refractive ? m_refractiveState
	                    : binding.transparent                       ? m_transparentState
	                                                                : m_sceneState;
	if (binding.doubleSided)
		state.cullMode = VK_CULL_MODE_NONE;
	const auto viewed = [&](RenderState shown, std::uint32_t drawn, bool laid) -> PipelineRef
	{
		if (!m_showsSurfaces || !program.viewVariant)
			return {};
		shown.blend = BlendMode::Opaque;
		shown.stencilTest = false;
		shown.depthWrite = false;
		return ask({name + kViewVariantSuffix, shown, m_sceneLayout, drawn, laid});
	};
	if (binding.transparent)
	{
		binding.viewPipeline = viewed(state, variants, false);
		binding.pipeline = ask({name, state, m_sceneLayout, variants});
		binding.rayPipeline = program.rayVariant
		                          ? ask({rayName, state, m_rayLayout, variants, false, mirrors})
		                          : binding.pipeline;
		if (blend == Geometry::ProgramBlend::Refractive)
			binding.overlaidMotionPipeline = ask(
			    {binding.swell ? kOverlaidMotionWaterProgram : kOverlaidMotionProgram,
			     OverlaidMotionState(state.cullMode), m_sceneLayout, binding.swell ? variants : 0u});
		if (program.lensVariant)
			binding.lensPipeline =
			    ask({name + kLensVariantSuffix, LensState(state.cullMode), m_sceneLayout, variants});
		if (program.tracedVariants)
		{
			binding.laidPipeline = ask({name + kLaidVariantSuffix, state, m_sceneLayout, variants});

			// It tests the depth copy itself, whose size is not its targets'.
			RenderState traced = state;
			traced.depthTest = false;
			traced.depthFormat = VK_FORMAT_UNDEFINED;
			traced.stencilFormat = VK_FORMAT_UNDEFINED;
			traced.secondColorFormat = traced.colorFormat;
			binding.tracedPipeline =
			    ask({name + kTracedVariantSuffix, traced, m_rayLayout, variants, false, mirrors});
			if (binding.waves)
			{
				const std::string beneath = kBeneathProgram;
				binding.rayBeneathPipeline =
				    ask({beneath + kRayVariantSuffix, state, m_rayLayout, variants, false, mirrors});
				binding.laidBeneathPipeline =
				    ask({beneath + kLaidVariantSuffix, state, m_sceneLayout, variants});
				binding.tracedBeneathPipeline = ask(
				    {beneath + kTracedVariantSuffix, traced, m_rayLayout, variants, false, mirrors});
			}
		}
		if (binding.waves)
			binding.beneathPipeline = ask({kBeneathProgram, state, m_sceneLayout, variants});
		return binding;
	}

	// Drawn where the depth prepass laid its depth (the scene state tests for equal and writes none),
	// an alpha-tested one with its masked variant off, cut out by that depth alone, and given
	// kDepthLaidConstant, so the fragment stage skips its fade's discard, which the prepass made: the
	// depth and stencil tests run before it, and a surface hidden behind another is not shaded.
	std::uint32_t drawn = variants;
	for (std::size_t bit = 0; bit < definition.variants.size(); ++bit)
		if (definition.variants[bit].blend == Geometry::ProgramBlend::Masked)
			drawn &= ~(1u << bit);
	if (definition.laysDepth)
	{
		state.depthCompare = VK_COMPARE_OP_GREATER_OR_EQUAL;
		state.stencilTest = false;
	}
	binding.viewPipeline = viewed(state, drawn, true);
	binding.pipeline = ask({name, state, m_sceneLayout, drawn, true});
	binding.rayPipeline = program.rayVariant ? ask({rayName, state, m_rayLayout, drawn, true, mirrors})
	                                         : binding.pipeline;
	const std::string glossyName = name + kGlossyVariantSuffix;
	const bool glossy =
	    program.glossyVariant && Geometry::MayMirror(definition, material, m_glossyReach);

	// Its sharp ray stays wherever the ray variant has one: a lobe at the very roughness it begins to
	// spread from is still one ray's, and an anisotropic one is never spread.
	if (glossy)
	{
		RenderState spread = m_glossyState;
		spread.cullMode = state.cullMode;
		binding.glossyPipeline = ask({glossyName, spread, m_rayLayout, drawn, true, mirrors});
	}
	RenderState prepass = m_prepassState;
	prepass.cullMode = state.cullMode;

	// shortcut: an alpha-tested material is drawn indexed, its draws off the meshlet path; a meshlet
	// variant of the masked programs would take foliage there (docs/characters.md, J59).
	if (masked)
	{
		binding.prepassPipeline = ask({kPrepassMaskedProgram, prepass, m_sceneLayout});
		binding.shadowPipeline = ask({kShadowMaskedProgram, m_shadowState, m_sceneLayout});

		// Soft coverage's fringe is the material blended (mesh.frag's kFringe).
		const auto blended = std::ranges::find(
		    definition.variants, Geometry::ProgramBlend::Transparent, &Geometry::ProgramVariant::blend);
		if (material.parameters.at(Glsl::kAlphaTestCutoff).y > 0.0f &&
		    blended != definition.variants.end())
		{
			const std::uint32_t fringe =
			    variants | 1u << std::distance(definition.variants.begin(), blended);
			RenderState over = m_transparentState;
			over.cullMode = state.cullMode;
			binding.fringePipeline = ask({name, over, m_sceneLayout, fringe, true});
			binding.overlaidMotionPipeline =
			    ask({kOverlaidMotionMaskedProgram, OverlaidMotionState(state.cullMode), m_sceneLayout});
			if (program.lensVariant)
				binding.lensPipeline = ask(
				    {name + kLensVariantSuffix, LensState(state.cullMode), m_sceneLayout, fringe,
				     true});
			binding.rayFringePipeline = program.rayVariant
			                                ? ask({rayName, over, m_rayLayout, fringe, true, mirrors})
			                                : binding.fringePipeline;
		}
		return binding;
	}
	if (binding.doubleSided)
		binding.prepassPipeline = ask(
		    {definition.laysDepth ? name + kPrepassSuffix : kPrepassProgram, prepass, m_sceneLayout});
	if (m_meshlets && m_pipelines.HasMeshStage(name))
	{
		RenderState meshlets = state;
		meshlets.vertices = VertexLayout::Meshlets;
		meshlets.reads = meshletReads;
		binding.viewMeshletPipeline = viewed(meshlets, drawn, true);
		binding.meshletPipeline = ask({name, meshlets, m_sceneLayout, drawn, true});
		binding.rayMeshletPipeline = program.rayVariant
		                                 ? ask({rayName, meshlets, m_rayLayout, drawn, true, mirrors})
		                                 : binding.meshletPipeline;
		if (glossy)
		{
			RenderState spread = m_glossyState;
			spread.cullMode = state.cullMode;
			spread.vertices = VertexLayout::Meshlets;
			spread.reads = meshletReads;
			binding.glossyMeshletPipeline =
			    ask({glossyName, spread, m_rayLayout, drawn, true, mirrors});
		}
		if (binding.doubleSided)
		{
			prepass.vertices = VertexLayout::Meshlets;
			binding.meshletPrepassPipeline = ask({kPrepassProgram, prepass, m_sceneLayout});
		}
	}
	return binding;
}


bool MaterialCache::AllMade(std::span<const PipelineRef> asked) const
{
	if (m_pipelines.Settled())
		m_pipelines.Wait();
	bool made = true;
	for (const PipelineRef &pipeline : asked)
		made = pipeline.Made() && made;
	return made;
}


MaterialCache::NamedMaterial &MaterialCache::Named(const std::string &virtualPath)
{
	auto [entry, inserted] = m_named.try_emplace(virtualPath);
	NamedMaterial &material = entry->second;
	if (inserted)
		material.definition = Resource::Held<Geometry::MaterialDefinition>{m_resources, virtualPath};
	material.resolvedFrame = m_frame;
	return material;
}


bool MaterialCache::Prefetch(const std::string &virtualPath)
{
	NamedMaterial &material = Named(virtualPath);
	return Refresh(virtualPath, material) || material.failed ||
	       m_resources.StatusOf(material.definition.Handle()) == Resource::Status::Failed;
}


bool MaterialCache::Failed(const std::string &virtualPath) const
{
	const auto found = m_named.find(virtualPath);
	if (found == m_named.end())
		return false;
	const auto failed = [this](const auto &held)
	{
		return !held.Handle().IsNull() &&
		       m_resources.StatusOf(held.Handle()) == Resource::Status::Failed;
	};
	return found->second.failed || failed(found->second.definition) ||
	       std::ranges::any_of(found->second.textures, failed);
}


void MaterialCache::Release(const std::string &virtualPath)
{
	if (const auto found = m_named.find(virtualPath);
	    found != m_named.end() && found->second.resolvedFrame + 1 < m_frame)
		m_named.erase(found);
}


const MaterialCache::Binding *MaterialCache::Resolve(
    const std::string &virtualPath, const Model &model, double time, std::vector<glm::vec4> &parameters,
    double pixelsPerUnit, double castPixelsPerUnit)
{
	NamedMaterial &material = Named(virtualPath);
	if (!Refresh(virtualPath, material))
		return nullptr;

	// By reference, so that one bound already copies no names.
	const auto roles = std::tie(model.m_texCoordRoles, model.m_colorRoles);
	auto found = material.bound.find(roles);
	const bool made = found == material.bound.end();
	if (made)
		found = material.bound.try_emplace(SetRoles{roles}).first;
	BoundMaterial &bound = found->second;
	if (made || (!bound.leanMade && !bound.failed && model.HasMeshlets()))
	{
		try
		{
			if (material.particles)
				throw std::runtime_error("it is a particle's picture");
			if (made)
				bound.sets = Geometry::ResolveSets(
				    material.resolved, model.m_texCoordRoles, model.m_colorRoles, virtualPath);
			if (model.HasMeshlets())
			{
				const Program &program = GetProgram(material.program);
				if (bound.asked.empty())
					bound.lean = Pipelines(
					    material.program, program, material.resolved, bound.asked,
					    Geometry::VertexReads(program.definition, material.resolved, bound.sets));
				bound.leanMade = AllMade(bound.asked);
			}
		}
		catch (const std::exception &error)
		{
			bound.failed = true;
			Core::Log(
			    Core::Severity::Warning, kRender,
			    "material '{}' cannot be drawn on {}, which falls back: {}", virtualPath, model.Name(),
			    error.what());
		}
	}
	if (bound.failed)
		return nullptr;
	WantLevels(material, bound.sets, model, pixelsPerUnit, castPixelsPerUnit);
	if (bound.parameterFrame != m_frame)
	{
		bound.binding = material.binding;
		if (bound.leanMade)
		{
			bound.binding.meshletPipeline = bound.lean.meshletPipeline;
			bound.binding.rayMeshletPipeline = bound.lean.rayMeshletPipeline;
			bound.binding.glossyMeshletPipeline = bound.lean.glossyMeshletPipeline;
		}
		bound.binding.parameterOffset = static_cast<std::uint32_t>(parameters.size());
		AppendBlock(material.slots, bound.sets, material.resolved, time, parameters);

		// The block ends in its parameters, in the program's order.
		const std::size_t first = parameters.size() - material.resolved.parameters.size();
		if (bound.binding.swell)
		{
			glm::vec4 &swell = parameters.at(first + *bound.binding.swell);
			swell.x *= m_swell.height;
			swell.y *= m_swell.spacing;
			bound.binding.rises = SwellRises(swell.x);
			bound.binding.water.swell = swell;
		}
		if (bound.binding.waves)
		{
			glm::vec4 &waves = parameters.at(first + *bound.binding.waves);
			waves.x *= m_ripples.spacing;
			waves.y *= m_ripples.strength;
			waves.w = static_cast<float>(WaterLength(waves.x));
		}
		bound.parameterFrame = m_frame;
	}
	return &bound.binding;
}


std::optional<ParticleMaterial> MaterialCache::ResolvePicture(
    const std::string &virtualPath, double time, std::vector<glm::vec4> &parameters)
{
	NamedMaterial &material = Named(virtualPath);
	if (!Refresh(virtualPath, material))
		return std::nullopt;
	if (!material.particles)
	{
		if (!std::exchange(material.refusedByEmitter, true))
			Core::Log(
			    Core::Severity::Warning, kRender,
			    "material '{}' draws no particles: its program, '{}', is a mesh's", virtualPath,
			    material.program);
		return std::nullopt;
	}
	WantWhole(material);
	const auto offset = static_cast<std::uint32_t>(parameters.size());
	AppendBlock(material.slots, {}, material.resolved, time, parameters);
	parameters.insert(parameters.end(), material.resolved.heat.begin(), material.resolved.heat.end());
	const bool volume = material.resolved.parameters.at(Glsl::kParticleVolume).x > 0.0f;
	return ParticleMaterial{
	    offset, volume,
	    !volume && material.resolved.heat.empty() &&
	        material.resolved.parameters.at(Glsl::kParticleSheet).z == 1.0f};
}


std::optional<std::uint32_t> MaterialCache::ResolveDecal(
    const std::string &virtualPath, double time, std::vector<glm::vec4> &parameters)
{
	NamedMaterial &material = Named(virtualPath);
	if (!Refresh(virtualPath, material))
		return std::nullopt;
	if (material.program != kDefaultProgram)
	{
		if (!std::exchange(material.refusedByDecal, true))
			Core::Log(
			    Core::Severity::Warning, kRender,
			    "material '{}' lays no decal: its program is '{}' and not '{}'", virtualPath,
			    material.program, kDefaultProgram);
		return std::nullopt;
	}
	WantWhole(material);
	const auto offset = static_cast<std::uint32_t>(parameters.size());
	AppendBlock(material.slots, {}, material.resolved, time, parameters);
	return offset;
}


void MaterialCache::WantWhole(const NamedMaterial &material)
{
	for (const Resource::Held<TextureResource> &held : material.textures)
		if (const TextureResource *pTexture =
		        held.Handle().IsNull() ? nullptr : m_resources.TryGet(held.Handle());
		    pTexture != nullptr)
		{
			pTexture->pRun->everWanted = 0;
			if (pTexture->pStream)
			{
				pTexture->pStream->wanted = 0;
				pTexture->pStream->lastWant = m_frame;
			}
		}
}


bool MaterialCache::HoldsFrames(
    const Geometry::ResolvedMaterial &material, const TextureResource &texture)
{
	const glm::uvec2 size =
	    texture.pStream
	        ? glm::
	              uvec2{texture.pStream->pSource->levels.width, texture.pStream->pSource->levels.height}
	        : glm::uvec2{texture.data.width, texture.data.height};
	// Each frame of volumes is as many whole tiles.
	const glm::uvec2 frames = glm::uvec2{material.parameters.at(Glsl::kParticleSheet)} *
	                          glm::max(glm::uvec2{material.parameters.at(Glsl::kParticleVolume)}, 1u);
	return size.x % frames.x == 0 && size.y % frames.y == 0;
}


bool MaterialCache::Refresh(const std::string &virtualPath, NamedMaterial &material)
{
	if (m_frame != 0 && material.readyFrame == m_frame)
		return true;

	// A reload in flight keeps the last value Ready, so Loading and Failed are a first load's.
	if (m_resources.StatusOf(material.definition.Handle()) != Resource::Status::Ready)
		return false;

	const std::uint32_t revision = m_resources.RevisionOf(material.definition.Handle());
	const bool changed =
	    revision != material.definitionRevision || m_programsRevision != material.programsRevision;
	const auto fail = [&](const std::exception &error)
	{
		material.definitionRevision = revision;
		material.programsRevision = m_programsRevision;
		material.failed = true;
		material.made = false;
		Core::Log(
		    Core::Severity::Warning, kRender, "material '{}' cannot be drawn, and falls back: {}",
		    virtualPath, error.what());
	};
	if (changed)
	{
		try
		{
			const Geometry::MaterialDefinition &definition =
			    *m_resources.TryGet(material.definition.Handle());
			const Program &program = GetProgram(definition.program);
			Geometry::ResolvedMaterial resolved =
			    Geometry::ResolveMaterial(program.definition, definition, virtualPath);

			// Every path is checked, and the pipelines built (a variant's for the first time can fail,
			// its SPIR-V mid-edit), before any texture is loaded or released, so a failure cannot
			// strand the handles taken before it or leave the material holding ones it gave back.
			std::vector<PipelineRef> asked;
			const Binding pipelines = program.definition.particles
			                              ? Binding{}
			                              : Pipelines(definition.program, program, resolved, asked);
			const bool made = AllMade(asked);
			for (const std::string &path : resolved.textures)
				if (!path.empty() && !Vfs::FileSystem::IsValidPath(path))
					throw std::runtime_error("texture '" + path + "' is not a virtual path");

			// One drawn already is drawn as it was, looked at again each time, until all of the new are
			// made.
			if (made || !material.made)
			{
				// The new textures are loaded before the old ones are released, so one both name keeps
				// its slot rather than being freed and read again.
				std::array<Resource::Held<TextureResource>, Geometry::kMaterialTextureSlots> textures{};
				for (std::size_t binding = 0; binding < Geometry::kMaterialTextureSlots; ++binding)
					if (!resolved.textures[binding].empty())
						textures[binding] =
						    Resource::Held<TextureResource>{m_resources, resolved.textures[binding]};
				material.textures = std::move(textures);
				material.resolved = std::move(resolved);
				material.bound.clear();
				material.pipelines = pipelines;
				material.program = definition.program;
				material.asked = std::move(asked);
				material.made = made;
				material.streams = program.definition.streams;
				material.particles = program.definition.particles;
				material.refusedByEmitter = false;
				material.masked = Geometry::BlendOf(program.definition, material.resolved.variants) ==
				                  Geometry::ProgramBlend::Masked;
				const std::optional<Geometry::CutOut> cutOut = Geometry::CutOutOf(definition);
				material.cutOut = cutOut ? Geometry::HashOf(*cutOut) : 0;
				material.definitionRevision = revision;
				material.programsRevision = m_programsRevision;
				material.failed = false;
			}
		}
		catch (const std::exception &error)
		{
			fail(error);
		}
	}
	if (material.failed)
		return false;
	if (!material.made)
	{
		try
		{
			material.made = AllMade(material.asked);
		}
		catch (const std::exception &error)
		{
			fail(error);
		}
		if (!material.made)
			return false;
	}

	// A reload's texture replaces its old one's element in the slot, which the old one keeps until no
	// frame in flight reads it.
	TextureSlots slots = FallbackSlots(material.resolved);
	for (std::size_t slot = 0; slot < Geometry::kMaterialTextureSlots; ++slot)
	{
		const Resource::ResourceHandle<TextureResource> texture = material.textures[slot].Handle();
		if (texture.IsNull())
			continue;
		const Resource::Status status = m_resources.StatusOf(texture);
		if (status == Resource::Status::Loading)
			return false;

		// A texture that failed (the resource manager said why) draws as its slot's fallback until a
		// reload fixes it.
		const TextureResource *pLoaded =
		    status == Resource::Status::Ready ? m_resources.TryGet(texture) : nullptr;
		if (material.particles && (pLoaded == nullptr || !HoldsFrames(material.resolved, *pLoaded)))
		{
			const glm::vec4 &sheet = material.resolved.parameters[Glsl::kParticleSheet];
			fail(
			    std::runtime_error{std::format(
			        "its texture '{}' does not hold {} by {} frames of whole texels, or of whole tiles "
			        "of them",
			        material.resolved.textures[slot], sheet.x, sheet.y)});
			return false;
		}
		if (pLoaded != nullptr)
			slots[slot] = SlotWord(*pLoaded);
	}
	material.slots = slots;
	material.binding = material.pipelines;

	// The bake is of the file as it was cooked with the model, not of one edited while the program
	// runs.
	const Resource::ResourceHandle<TextureResource> cutBy =
	    material.textures[Glsl::kAlphaTestBaseColorTexture].Handle();
	if (material.cutOut != 0 && m_resources.RevisionOf(cutBy) == 1)
		material.binding.cutOut = CutOutIn(material.cutOut, m_resources.TryGet(cutBy)->mount);
	material.readyFrame = m_frame;
	return true;
}


const MaterialCache::Binding *MaterialCache::ResolveScreen(
    const std::string *pNamed, const Model &model, std::span<const ShownScreen> shown, double time,
    std::vector<glm::vec4> &parameters, double pixelsPerUnit, double castPixelsPerUnit)
{
	if (pNamed == nullptr)
	{
		const std::span primitives = std::span{model.m_primitives}.first(
		    std::min(model.MaterialPrimitiveCount(), model.m_primitives.size()));
		if (primitives.size() != 1)
		{
			const auto namesScreen = [this](const ModelPrimitive &primitive)
			{
				const auto found = m_named.find(primitive.material);
				return found != m_named.end() && found->second.resolved.screen;
			};
			if (std::ranges::any_of(primitives, namesScreen) &&
			    m_screensRefused.insert(std::string{model.Name()}).second)
				Core::Log(
				    Core::Severity::Warning, kRender,
				    "{} has {} materials, one of which names a screen, which is off: a mesh that shows "
				    "a screen has one material",
				    model.Name(), primitives.size());
			return nullptr;
		}
		pNamed = &primitives.front().material;
		if (pNamed->empty())
			return nullptr;
	}
	const Binding *pShared =
	    Resolve(*pNamed, model, time, parameters, pixelsPerUnit, castPixelsPerUnit);
	if (pShared == nullptr)
		return nullptr;
	const NamedMaterial &material = m_named.at(*pNamed);
	const std::optional<Geometry::ResolvedMaterial::Screen> &names = material.resolved.screen;
	if (!names)
		return nullptr;
	const auto found = std::ranges::find(shown, names->place, &ShownScreen::place);
	if (found == shown.end())
		return nullptr;

	Binding &own = m_screenBindings.emplace_back(*pShared);
	own.parameterOffset = static_cast<std::uint32_t>(parameters.size());
	own.screen = found->texture;
	TextureSlots slots = material.slots;
	slots[names->binding] = found->texture;
	const Geometry::MaterialSets &sets =
	    material.bound.at(SetRoles{model.m_texCoordRoles, model.m_colorRoles}).sets;
	AppendBlock(slots, sets, material.resolved, time, parameters);

	// The block ends in its parameters, in the program's order.
	const std::size_t first = parameters.size() - material.resolved.parameters.size();
	parameters[first + names->parameter].a *= found->brightness;
	return &own;
}


void MaterialCache::EnsureModel(
    const Model &model, double time, std::vector<glm::vec4> &parameters, double pixelsPerUnit,
    double castPixelsPerUnit)
{
	ModelMaterials &materials = m_models[&model];
	if (materials.parameterFrame == m_frame)
		return;
	const std::size_t count = model.MaterialPrimitiveCount();
	if (count > model.m_primitives.size())
		throw std::runtime_error("Model primitive index is out of range");

	// Their base-colour textures were placed as the model loaded (PlaceBaseColors), if it had any.
	if (materials.primitives.size() < count)
		materials.primitives.resize(count);

	// The primitive's base colour reads the set its glTF texture names, and its colour is the model's
	// colour set of the default role, as glTF's COLOR_0 and a shape's colour are.
	const Geometry::ResolvedMaterial &defaults = m_pDefaultProgram->defaults;
	Geometry::MaterialSets sets;
	const auto color = std::ranges::find(model.m_colorRoles, Geometry::kDefaultColorRole);
	if (color != model.m_colorRoles.end())
		sets.color = static_cast<std::uint32_t>(color - model.m_colorRoles.begin());
	for (std::size_t primitive = 0; primitive < materials.primitives.size(); ++primitive)
	{
		ModelMaterial &material = materials.primitives[primitive];
		if (const std::string &library = model.m_primitives[primitive].material; !library.empty())
			if (const Binding *pBound =
			        Resolve(library, model, time, parameters, pixelsPerUnit, castPixelsPerUnit);
			    pBound != nullptr)
			{
				material.binding = *pBound;
				continue;
			}
		TextureSlots slots = FallbackSlots(defaults);
		Geometry::MaterialSets primitiveSets = sets;
		const std::size_t texCoords = model.m_primitives[primitive].baseColorTexCoord;
		if (material.texture != kNoTexture)
		{
			slots[0] = material.texture;
			if (texCoords < model.m_texCoordRoles.size())
			{
				primitiveSets.slotSets[0] = static_cast<std::uint8_t>(texCoords);
				primitiveSets.texCoordMask = 1u << texCoords;
			}
		}
		material.binding = m_pDefaultProgram->pipelines;
		material.binding.parameterOffset = static_cast<std::uint32_t>(parameters.size());
		AppendBlock(slots, primitiveSets, defaults, 0.0, parameters);
	}
	materials.parameterFrame = m_frame;
}


void MaterialCache::PlaceBaseColors(Model &model, std::string_view path)
{
	ModelMaterials &materials = m_models[&model];
	const std::size_t count = std::min(model.MaterialPrimitiveCount(), model.m_primitives.size());
	if (materials.primitives.size() < count)
		materials.primitives.resize(count);
	for (std::size_t primitive = 0; primitive < count; ++primitive)
	{
		TextureData &texture = model.m_primitives[primitive].baseColor;
		if (texture.levels.empty())
			continue;
		ModelMaterial &material = materials.primitives[primitive];
		try
		{
			material.texture = Upload(
			    texture, std::format("texture-{}-p{}", model.Name(), primitive), material.image,
			    material.view);
		}
		catch (const std::exception &error)
		{
			Core::Log(
			    Core::Severity::Warning, kRender,
			    "model '{}' primitive {} draws white: its base colour image was not placed: {}", path,
			    primitive, error.what());
		}
		texture = {};
	}
}


bool MaterialCache::DrawnByMeshlets(const Model &model)
{
	const auto drawable = [](bool transparent, VkPipeline pipeline)
	{ return !transparent && pipeline != VK_NULL_HANDLE; };
	const ModelLod &finest = model.m_lods.front();
	for (std::uint32_t index = 0; index < finest.primitiveCount; ++index)
	{
		const std::string &library =
		    model.m_primitives[model.MaterialPrimitive(finest.firstPrimitive + index)].material;
		if (!library.empty())
		{
			NamedMaterial &material = Named(library);
			const bool in = Refresh(library, material);
			if (!in && !material.failed &&
			    m_resources.StatusOf(material.definition.Handle()) != Resource::Status::Failed)
				return false;
			if (in)
			{
				const auto bound =
				    material.bound.find(std::tie(model.m_texCoordRoles, model.m_colorRoles));
				if (bound == material.bound.end())
					return false;
				if (!bound->second.failed)
				{
					if (!drawable(
					        material.binding.transparent, bound->second.leanMade
					                                          ? bound->second.lean.meshletPipeline
					                                          : material.binding.meshletPipeline))
						return false;
					continue;
				}
			}
		}
		if (!drawable(
		        m_pDefaultProgram->pipelines.transparent, m_pDefaultProgram->pipelines.meshletPipeline))
			return false;
	}
	return true;
}


MaterialCache::Binding MaterialCache::Ensure(const Model &model, std::size_t primitiveIndex) const
{
	const auto found = m_models.find(&model);
	if (found == m_models.end() || found->second.parameterFrame != m_frame ||
	    primitiveIndex >= found->second.primitives.size())
		throw std::runtime_error("A model's own material was drawn before it was placed this frame");
	return found->second.primitives[primitiveIndex].binding;
}


std::uint32_t MaterialCache::Upload(
    const TextureData &data, const std::string &name, Image &image, Owned<VkImageView> &view)
{
	m_staging.Stage(data, name, image, view);
	try
	{
		return PlaceImage(view, data.bytes.size(), name);
	}
	catch (...)
	{
		m_staging.Drop(image.handle);
		view = {};
		image = {};
		throw;
	}
}


void MaterialCache::RecordUploads(VkCommandBuffer commandBuffer)
{
	m_staging.Record(commandBuffer);
}


std::uint32_t MaterialCache::PlaceImage(VkImageView view, std::uint64_t bytes, const std::string &name)
{
	std::uint32_t texture = m_nextTexture;
	if (!m_freeTextures.empty())
	{
		texture = m_freeTextures.back();
		m_freeTextures.pop_back();
	}
	else if (m_nextTexture < DeviceContext::kTextureTableSize)
		++m_nextTexture;
	else
		throw std::runtime_error(
		    std::format(
		        "the texture table's {} elements are all held, and '{}' needs one",
		        DeviceContext::kTextureTableSize, name));

	// No submission reads the element: a new one never was, and one given back waited out the frames
	// in flight (Free).
	const VkDescriptorImageInfo info{VK_NULL_HANDLE, view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
	VkWriteDescriptorSet write{};
	write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
	write.dstSet = m_textureSet;
	write.dstBinding = 0;
	write.dstArrayElement = texture;
	write.descriptorCount = 1;
	write.descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
	write.pImageInfo = &info;
	vkUpdateDescriptorSets(m_pDeviceContext->GetLogicalDevice(), 1, &write, 0, nullptr);
	m_elementBytes[texture] = bytes;
	m_textureBytes += bytes;
	m_mostTextureBytes = std::max(m_mostTextureBytes, m_textureBytes);
	return texture;
}


void MaterialCache::ReleaseImage(Image image, Owned<VkImageView> view, std::uint32_t texture)
{
	Retire({m_frame, std::move(image), std::move(view), texture});
}


void MaterialCache::AppendBlock(
    const TextureSlots &slots, const Geometry::MaterialSets &sets,
    const Geometry::ResolvedMaterial &material, double time, std::vector<glm::vec4> &parameters)
{
	if (m_measuresCosts)
	{
		m_costWords.resize(parameters.size() + (slots.size() / kSlotsPerVector), glm::uvec4{0u});
		for (std::size_t slot = 0; slot < slots.size(); ++slot)
			m_costWords[parameters.size() + (slot / kSlotsPerVector)]
			           [static_cast<glm::length_t>(slot % kSlotsPerVector)] =
			               glm::packHalf2x16({material.repeats[slot], 0.0f}) |
			               m_elementCosts.at(slots[slot] & kSlotElementMask);
	}

	// The indices' bits in floats' places, since the buffer is the parameters' vec4s: the shader
	// reads them back as uints, and nothing on the way does arithmetic on them.
	for (std::size_t slot = 0; slot < slots.size(); slot += kSlotsPerVector)
		parameters.emplace_back(
		    std::bit_cast<float>(slots[slot]), std::bit_cast<float>(slots[slot + 1]),
		    std::bit_cast<float>(slots[slot + 2]), std::bit_cast<float>(slots[slot + 3]));

	// The sets: each slot's, eight to a word, then the ones the vertex stage fetches and one more than
	// the colour set, 0 for none; and how a ray that hits it reads it.
	std::array<std::uint32_t, kSlotSetVectors * kSlotsPerVector> slotSets{};
	for (std::size_t slot = 0; slot < Geometry::kMaterialTextureSlots; ++slot)
		slotSets.at(slot / kSlotSetsPerWord) |=
		    std::uint32_t{sets.slotSets[slot]}
		    << (kSetBitsPerSlot * static_cast<std::uint32_t>(slot % kSlotSetsPerWord));
	for (std::size_t word = 0; word < slotSets.size(); word += kSlotsPerVector)
		parameters.emplace_back(
		    std::bit_cast<float>(slotSets[word]), std::bit_cast<float>(slotSets[word + 1]),
		    std::bit_cast<float>(slotSets[word + 2]), std::bit_cast<float>(slotSets[word + 3]));
	parameters.emplace_back(
	    std::bit_cast<float>(sets.texCoordMask),
	    std::bit_cast<float>(sets.color ? *sets.color + 1 : 0u),
	    std::bit_cast<float>(sets.thickness ? *sets.thickness + 1 : 0u),
	    std::bit_cast<float>(static_cast<std::uint32_t>(material.hit)));
	Geometry::EvaluateParameters(material, time, parameters, m_calm);
}


std::uint32_t MaterialCache::SlotWord(const TextureResource &texture)
{
	if (!texture.pStream || texture.pStream->lodFrom <= 0.0f)
		return texture.Element();
	TextureStream &stream = *texture.pStream;
	if (std::isnan(stream.fadeBegan))
		stream.fadeBegan = m_fadeBegins;
	const float share = FadeIn(stream.fadeBegan, m_fadeNow, m_fadeSeconds);
	stream.lodClamp = stream.lodFrom * (1.0f - share);
	if (share >= 1.0f)
		stream.lodFrom = 0.0f;
	return stream.texture |
	       (static_cast<std::uint32_t>(std::lround(stream.lodClamp * kSlotLodSteps)) << kSlotLodShift);
}


void MaterialCache::RetimeFades(double now, float from, float to)
{
	for (const std::weak_ptr<TextureStream> &pWeak : m_streams)
		if (const std::shared_ptr<TextureStream> pStream = pWeak.lock())
			pStream->fadeBegan = RetimeFade(pStream->fadeBegan, now, from, to);
}


MaterialCache::TextureSlots MaterialCache::FallbackSlots(const Geometry::ResolvedMaterial &material)
{
	TextureSlots slots{};
	for (std::size_t slot = 0; slot < Geometry::kMaterialTextureSlots; ++slot)
		slots[slot] = static_cast<std::uint32_t>(material.fallbacks[slot]);
	return slots;
}


void MaterialCache::Retire(Retired retired)
{
	// The wait counts from the last frame recorded, so a copy still to be recorded goes now.
	m_staging.Drop(retired.image.handle);
	m_retired.push_back(std::move(retired));
}


void MaterialCache::Free(Retired &retired)
{
	if (retired.texture != kNoTexture)
	{
		m_freeTextures.push_back(retired.texture);
		m_textureBytes -= std::exchange(m_elementBytes[retired.texture], 0);
	}
	retired = {};
}


void MaterialCache::WantLevels(
    const NamedMaterial &material, const Geometry::MaterialSets &sets, const Model &model,
    double pixelsPerUnit, double castPixelsPerUnit) const
{
	for (std::size_t slot = 0; slot < Geometry::kMaterialTextureSlots; ++slot)
	{
		// A masked material's shadow samples its base colour alone (shadow_depth_masked.frag).
		const double pixels = material.masked && slot == Glsl::kAlphaTestBaseColorTexture
		                          ? std::max(pixelsPerUnit, castPixelsPerUnit)
		                          : pixelsPerUnit;
		if (material.textures[slot].Handle().IsNull() || !(pixels > 0.0))
			continue;
		const TextureResource *pTexture = m_resources.TryGet(material.textures[slot].Handle());
		if (pTexture == nullptr)
			continue;
		TextureRun &run = *pTexture->pRun;

		// A program that does not read the set as it is, or a slot that reads none and is not laid by
		// the metre, samples what it will: every level.
		const std::uint8_t set = sets.slotSets[slot];
		std::uint32_t wanted = 0;
		const float repeats = material.resolved.repeats[slot];
		if (material.streams && (repeats > 0.0f || set < model.m_texCoordDensity.size()))
			wanted = WantedTextureLevel(
			    pixels / (repeats > 0.0f ? repeats * kLeastLaidFacing : model.m_texCoordDensity[set]),
			    run.width, run.height, run.levels);
		run.everWanted = std::min(run.everWanted, wanted);
		if (!pTexture->pStream)
			continue;
		TextureStream &stream = *pTexture->pStream;
		stream.wanted = stream.lastWant == m_frame ? std::min(stream.wanted, wanted) : wanted;
		stream.lastWant = m_frame;
	}
}


std::string MaterialCache::TexturePath(std::uint32_t element) const
{
	for (const auto &[path, run] : m_runs)
	{
		const std::shared_ptr<TextureStream> pStream = run.pStream.lock();
		if (element != kNoTexture && (pStream ? pStream->texture : run.texture) == element)
			return path;
	}
	return {};
}


void MaterialCache::AddTextures(const std::string &material, NamedBytes &textures) const
{
	const auto found = m_named.find(material);
	if (found == m_named.end())
		return;
	for (const std::string &path : found->second.resolved.textures)
		if (const auto run = m_runs.find(path); run != m_runs.end())
			textures[path] = BytesFrom(run->second, 0);
}


void MaterialCache::AddTextures(const Model &model, NamedBytes &textures) const
{
	const auto found = m_models.find(&model);
	if (found == m_models.end())
		return;
	for (std::size_t primitive = 0; primitive < found->second.primitives.size(); ++primitive)
		if (const ModelMaterial &own = found->second.primitives[primitive];
		    own.image.handle != VK_NULL_HANDLE && own.texture != kNoTexture)
			textures[std::format("{} image {}", model.Name(), primitive)] = m_elementBytes[own.texture];
}


std::string_view MaterialCache::MaterialOf(const Binding *pBinding) const
{
	for (const auto &[path, material] : m_named)
		for (const auto &[roles, bound] : material.bound)
			if (&bound.binding == pBinding)
				return path;
	return {};
}


std::vector<TextureUse> MaterialCache::TextureUses() const
{
	std::vector<TextureUse> uses;
	for (const auto &[path, run] : m_runs)
	{
		if (run.everWanted == ~std::uint32_t{0})
			continue;
		const std::uint64_t bytes = BytesFrom(run, 0);
		uses.push_back(
		    {path, run.width, run.height, bytes, run.everWanted,
		     bytes - BytesFrom(run, run.everWanted)});
	}
	std::ranges::sort(
	    uses, [](const TextureUse &a, const TextureUse &b)
	    { return std::tie(b.saved, a.path) < std::tie(a.saved, b.path); });
	return uses;
}


void MaterialCache::PlanTextures()
{
	std::vector<std::shared_ptr<TextureStream>> streams;
	streams.reserve(m_streams.size());
	for (const std::weak_ptr<TextureStream> &pWeak : m_streams)
		if (std::shared_ptr<TextureStream> pStream = pWeak.lock();
		    pStream && pStream->texture != kNoTexture)
			streams.push_back(std::move(pStream));

	// What the textures hold, with each streamed texture counted by the levels it plans from: a read in
	// flight's and a failed texture's held as they are.
	std::uint64_t used = LiveTextureBytes();
	std::vector<LevelUse> uses;
	uses.reserve(streams.size());
	std::size_t mostLevels = 0;
	for (const std::shared_ptr<TextureStream> &pStream : streams)
	{
		const std::uint32_t coarsest = pStream->pSource->levels.loadedFirst;
		const auto count = [&](std::uint32_t level)
		{ return level <= coarsest ? coarsest - level + 1 : 1u; };
		const LevelUse &use = uses.emplace_back(
		    LevelUse{
		        pStream->pSource->bytes, count(pStream->planned), count(pStream->wanted),
		        pStream->lastWant, pStream->reading || pStream->failed});
		used = used + use.bytes[use.loaded - 1] - m_elementBytes[pStream->texture];
		mostLevels = std::max(mostLevels, use.bytes.size());
	}

	// A level a texture a plan, planned again until nothing grows, so each read goes to the levels it
	// settles at: as many plans as a texture has levels, which a texture short of its want by them
	// all takes, at most.
	for (std::size_t pass = 0; pass < mostLevels; ++pass)
	{
		const LevelPlan plan = PlanLevels(uses, m_textureBudget, used, m_frame, LevelOrder::MostShort);
		for (std::size_t index = 0; index < uses.size(); ++index)
		{
			if (streams[index]->reading || streams[index]->failed)
				continue;
			LevelUse &use = uses[index];
			used = used + use.bytes[plan.loaded[index] - 1] - use.bytes[use.loaded - 1];
			use.loaded = plan.loaded[index];
		}
		if (!plan.busy)
			break;
	}
	for (std::size_t index = 0; index < streams.size(); ++index)
		if (!streams[index]->reading && !streams[index]->failed)
			streams[index]->planned =
			    streams[index]->pSource->levels.loadedFirst - (uses[index].loaded - 1);
}


std::uint64_t MaterialCache::LiveTextureBytes() const
{
	std::uint64_t bytes = m_textureBytes;
	for (const Retired &retired : m_retired)
		if (retired.texture != kNoTexture)
			bytes -= m_elementBytes[retired.texture];
	return bytes;
}


void MaterialCache::StreamTextures()
{
	while (!m_pRead->empty())
	{
		// The rest wait for the next frame, but for a settled run's, whose frames do not depend on it.
		if (!m_pipelines.Settled() && !m_staging.Fits(m_pRead->front().data.bytes.size()) &&
		    m_staging.Staged())
			break;
		ReadLevels read = std::move(m_pRead->front());
		m_pRead->pop_front();
		--m_reading;
		const std::shared_ptr<TextureStream> pStream = read.pStream.lock();
		if (!pStream)
			continue;
		pStream->reading = false;
		const std::string &path = pStream->pSource->path;

		// Finer levels are installed only where the budget still holds them beside what the textures
		// hold now: a texture that finished loading since they were asked for took its coarsest levels
		// first, as every new one does. Their read is let go, and the next plan asks again from the
		// levels the texture has.
		const std::uint64_t had = pStream->texture != kNoTexture ? m_elementBytes[pStream->texture] : 0;
		if (read.error.empty() && read.first < pStream->first &&
		    LiveTextureBytes() - had + StreamBytes(*pStream, read.first) > m_textureBudget)
		{
			pStream->planned = pStream->first;
			continue;
		}
		if (read.error.empty() && read.first != pStream->first)
			try
			{
				Image image{};
				Owned<VkImageView> view;
				const std::uint32_t texture = Upload(read.data, "texture-" + path, image, view);
				Retire(
				    {m_frame, std::move(pStream->image), std::move(pStream->view), pStream->texture});

				// The image it had sampled from no finer than its level lodClamp, which is the new
				// one's that many levels coarser: from there the finer levels fade in.
				const float levels =
				    static_cast<float>(pStream->first) - static_cast<float>(read.first);
				pStream->lodFrom = std::max(pStream->lodClamp + levels, 0.0f);
				pStream->lodClamp = pStream->lodFrom;
				pStream->fadeBegan = std::numeric_limits<double>::quiet_NaN();
				pStream->image = std::move(image);
				pStream->view = std::move(view);
				pStream->texture = texture;
				pStream->first = read.first;
				++m_streamedReads;
			}
			catch (const std::exception &error)
			{
				read.error = error.what();
			}
		if (!read.error.empty())
		{
			pStream->failed = true;
			pStream->planned = pStream->first;
			Core::Log(
			    Core::Severity::Warning, kRender,
			    "texture '{}' keeps its levels from {} on, as its finer ones cannot be read: {}", path,
			    pStream->first, read.error);
		}
	}

	std::erase_if(
	    m_streams, [](const std::weak_ptr<TextureStream> &pStream) { return pStream.expired(); });

	// The textures the budget gives other levels, those given coarser first, so the room they make is
	// made before the levels that take it.
	std::vector<std::shared_ptr<TextureStream>> moving;
	for (const std::weak_ptr<TextureStream> &pWeak : m_streams)
		if (std::shared_ptr<TextureStream> pStream = pWeak.lock();
		    !pStream->reading && !pStream->failed && pStream->planned != pStream->first)
			moving.push_back(std::move(pStream));
	std::ranges::stable_partition(
	    moving, [](const std::shared_ptr<TextureStream> &pStream)
	    { return pStream->planned > pStream->first; });

	// A texture given finer levels is read only once the budget holds them beside what the textures
	// hold now and what the finer reads in flight will add: the room a coarser read makes is spent once
	// it has landed, since one that fails keeps the levels it has, and the next plan plans around them.
	const auto growth = [&](const TextureStream &stream) -> std::uint64_t
	{
		const std::uint64_t held = stream.texture != kNoTexture ? m_elementBytes[stream.texture] : 0;
		return std::max(StreamBytes(stream, stream.planned), held) - held;
	};
	std::uint64_t held = LiveTextureBytes();
	for (const std::weak_ptr<TextureStream> &pWeak : m_streams)
		if (const std::shared_ptr<TextureStream> pStream = pWeak.lock(); pStream && pStream->reading)
			held += growth(*pStream);
	for (const std::shared_ptr<TextureStream> &pStream : moving)
	{
		if (m_reading >= kMaxTextureReads)
			break;
		const std::uint64_t grows = growth(*pStream);
		if (grows > 0 && held + grows > m_textureBudget)
			continue;
		held += grows;
		pStream->reading = true;
		++m_reading;
		auto pResult = std::make_shared<ReadLevels>();
		pResult->pStream = pStream;
		pResult->first = pStream->planned;

		// A file that has changed since its coarsest levels were read is refused, and the texture keeps
		// what it has until it reloads, which the change brings.
		m_resources.Worker().Enqueue(
		    [pSource = pStream->pSource, pResult]
		    {
			    const Profile::ScopedEvent event{"loads", pSource->path};
			    try
			    {
				    const auto [offset, size] = Ktx2LevelRange(pSource->levels, pResult->first);
				    const std::optional<std::vector<std::byte>> bytes =
				        pSource->pFiles->ReadRangeOf(pSource->info, pSource->path, offset, size);
				    if (!bytes)
					    throw std::runtime_error("its file has gone or changed since it was loaded");
				    pResult->data = DecodeKtx2Levels(
				        pSource->levels, pResult->first, *bytes, pSource->target, pSource->path);
			    }
			    catch (const std::exception &error)
			    {
				    pResult->error = error.what();
			    }
		    },
		    [pRead = m_pRead, pResult] { pRead->push_back(std::move(*pResult)); });
	}
}


bool MaterialCache::Streaming() const
{
	if (m_reading != 0)
		return true;
	return std::ranges::any_of(
	    m_streams,
	    [](const std::weak_ptr<TextureStream> &pWeak)
	    {
		    const std::shared_ptr<TextureStream> pStream = pWeak.lock();
		    return pStream && !pStream->failed && pStream->planned != pStream->first;
	    });
}
} // namespace Jettison::Render
