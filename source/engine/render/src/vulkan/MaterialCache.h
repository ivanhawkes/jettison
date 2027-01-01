#pragma once

#include <vulkan/vulkan.h>

#include <glm/glm.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <limits>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "vulkan/DeviceContext.h"
#include "vulkan/Owned.h"
#include "vulkan/PipelineCache.h"
#include "vulkan/TextureUpload.h"
#include <jettison/geometry/Material.h>
#include <jettison/render/Costs.h>
#include <jettison/render/FrameData.h>
#include <jettison/render/Texture.h>
#include <jettison/render/WaterWaves.h>
#include <jettison/resource/ResourceManager.h>

namespace Jettison::Resource
{
class ResourceManager;
}
namespace Jettison::Vfs
{
class FileSystem;
}

namespace Jettison::Render
{
class Model;

// An element of the texture table no texture holds.
constexpr std::uint32_t kNoTexture = ~std::uint32_t{0};

// Where a streamed texture's levels are read from (docs/rendering.md, "Streaming textures"): the
// mount its coarsest levels were read from, whatever a mount above it holds now. Read by the reads on
// the I/O worker, so it does not change once made.
struct TextureSource
{
	const Vfs::FileSystem *pFiles{nullptr};

	// The file the levels' offsets are of: one put in its place is not read by them.
	Vfs::FileInfo info;
	std::string path;
	Ktx2Levels levels;
	TranscodeTarget target{TranscodeTarget::Rgba8};

	// What the texture takes on the device with its coarsest n levels, at n - 1, from its loaded levels
	// alone to every level: as the texture budget counts it (LevelUse::bytes).
	std::vector<std::uint64_t> bytes;
};

// A texture whose finer levels stay in its file until a draw is near enough to show them: which are
// on the device, as its image and element, which the draws want, and which the texture budget gives
// it. Main thread only; a read in flight holds it weakly, so a texture released before its read lands
// takes nothing from it.
struct TextureStream
{
	std::shared_ptr<const TextureSource> pSource;

	// The finest level on the device; the finest the draws of the last frame that drew it wanted, and
	// that frame; and the finest the budget gives it (MaterialCache::PlanTextures), which a read in
	// flight is reading.
	std::uint32_t first{0};
	std::uint32_t wanted{~std::uint32_t{0}};
	std::uint64_t lastWant{0};
	std::uint32_t planned{0};
	bool reading{false};

	// A read failed (logged): it keeps the levels it has until it reloads.
	bool failed{false};

	// The finer levels that arrive fade in (docs/rendering.md, "The texture fade"): its draws
	// sample no finer than lodClamp, a level of its image, eased to 0 from lodFrom over the fade from
	// fadeBegan, the first frame that draws its new image (NaN until then).
	float lodFrom{0.0f};
	float lodClamp{0.0f};
	double fadeBegan{std::numeric_limits<double>::quiet_NaN()};
	Image image{};
	Owned<VkImageView> view;
	std::uint32_t texture{kNoTexture};
};

// A texture of a path as the run has had it, kept once it is released: what the views of cost say of
// it.
struct TextureRun
{
	std::uint32_t width{0};
	std::uint32_t height{0};
	std::uint32_t levels{0};
	TextureFormat format{TextureFormat::Rgba8Srgb};

	// The finest level any draw has wanted; every bit set before the first.
	std::uint32_t everWanted{~std::uint32_t{0}};

	// Its element of the texture table: its stream's where it has one, else as it was uploaded.
	std::uint32_t texture{kNoTexture};
	std::weak_ptr<TextureStream> pStream;
};

// A texture as a resource: decoded on the I/O worker (TextureData), uploaded on the main thread by
// the loader's finish, which frees the CPU copy and gives it its element of the texture table. A
// reload or the last release hands the image and the element to the material cache's deferred
// release, because a frame in flight may still sample it. A cooked KTX 2 file large enough is loaded
// with its coarsest levels alone and streamed (pStream), which holds its image and element in place
// of these, as its finer levels replace them.
struct TextureResource
{
	TextureData data;
	Image image{};
	Owned<VkImageView> view;
	std::uint32_t texture{kNoTexture};
	std::shared_ptr<TextureStream> pStream;
	TextureRun *pRun{nullptr};

	// The mount its file was in.
	std::size_t mount{0};

	// Its element of the texture table as it is now.
	std::uint32_t Element() const
	{
		return pStream ? pStream->texture : texture;
	}
};

// What a draw binds for its material.
struct MaterialBinding
{
	PipelineRef pipeline;

	// Where its block starts in the frame's material buffer: its slots' indices into the texture
	// table, the mesh's sets it reads, then its parameters
	// (assets/shaders/include/material_block.glsl).
	std::uint32_t parameterOffset{0};

	// Its program's blend is ProgramBlend::Transparent: drawn in the transparent pass, sorted back to
	// front, and casting no shadow. A model's own material is when its library material is.
	bool transparent{false};

	// Its program's meshlet variant (VertexLayout::Meshlets), which a draw by meshlets binds; empty
	// where the meshlet path is off, the program is transparent or has no mesh stage, and such a
	// material's draws are indexed.
	PipelineRef meshletPipeline;

	// The two again of its program's variant that takes shadows by rays (kRayVariantSuffix),
	// for a frame whose sun's shadows are traced; the two above where it has none.
	PipelineRef rayPipeline;
	PipelineRef rayMeshletPipeline;

	// The two of its variant that leaves a rough surface's reflection to the passes after
	// (kGlossyVariantSuffix), for a frame with glossy reflections; empty for a material that has none,
	// which the frame draws by the two above.
	PipelineRef glossyPipeline;
	PipelineRef glossyMeshletPipeline;

	bool Glossy() const
	{
		return VkPipeline{glossyPipeline} != VK_NULL_HANDLE;
	}

	// The fringe of an alpha-tested one with soft coverage (alpha_test.glsl), which the transparent
	// pass blends over what is behind it besides the rest, and the same of the ray variant; empty for
	// others.
	PipelineRef fringePipeline;
	PipelineRef rayFringePipeline;

	// The movement alone of what is drawn over a surface and lays no depth, a refractive material and a
	// fringe (Renderer::RecordOverlaidMotion); empty for others.
	PipelineRef overlaidMotionPipeline;

	// What leaves depth of field the depth of what the transparent pass draws of it, the program's
	// kLensVariantSuffix variant (Renderer::RecordLensLayers); empty for others, and where the program
	// has none.
	PipelineRef lensPipeline;

	// What shows a view of what its program makes of its surface, by meshlets too (kViewVariantSuffix):
	// empty for others, where the program has none, and until a view has asked (ShowSurfaces).
	PipelineRef viewPipeline;
	PipelineRef viewMeshletPipeline;

	// What traces a refractive one's rays at half the size, and what draws it with what they met
	// (Renderer::RecordLaidRays); empty for others, and where the program has not both.
	PipelineRef tracedPipeline;
	PipelineRef laidPipeline;

	// The four above that draw it, of water, as its surface is seen from beneath; empty for others.
	PipelineRef beneathPipeline;
	PipelineRef rayBeneathPipeline;
	PipelineRef tracedBeneathPipeline;
	PipelineRef laidBeneathPipeline;

	// Those four in place of the ones from above, for a camera in water. It is not in the depth that
	// blurs by.
	void SeenFromBeneath()
	{
		pipeline = beneathPipeline;
		rayPipeline = rayBeneathPipeline;
		tracedPipeline = tracedBeneathPipeline;
		laidPipeline = laidBeneathPipeline;
		lensPipeline = {};
	}

	// Whether the opaque pass and the cascades, or the transparent pass, draw something of it.
	bool DrawnIn(bool transparentPass) const
	{
		return transparentPass ? transparent || VkPipeline{fringePipeline} != VK_NULL_HANDLE
		                       : !transparent;
	}

	// It reads the copy of the opaque surfaces a frame with one takes before the transparent draws
	// (Geometry::ReadsOpaqueCopy): transparent, drawn refractive or, where a variant blends it,
	// blended.
	bool refractive{false};

	// Its program fades (ProgramDefinition::fades).
	bool fades{false};

	// Its program lays a body's air over its surface (ProgramDefinition::ownAir).
	bool ownAir{false};

	// Its program's surface looks different from frame to frame (ProgramDefinition::restless).
	bool restless{false};

	// Which of its program's parameters are its waves, where it draws water: refractive, with one named
	// "waves" (docs/rendering.md, "Water").
	std::optional<std::uint32_t> waves;

	// And which are its swell, where it has any, and the most that rises over the water in metres.
	std::optional<std::uint32_t> swell;
	float rises{0.0f};

	// And what it is seen from inside by.
	WaterLook water;

	// Its back faces are drawn (Geometry::DoubleSided), so a draw of it by meshlets culls none by their
	// cones.
	bool doubleSided{false};

	// It is transparent, and a light's ray takes its colour (Geometry::TintsLight).
	bool tints{false};

	// It is a leaf's, which light comes through (Geometry::ProgramHit::Leaf).
	bool leaf{false};

	// It is mesh's skin or hair, which take the sun's shadow from the close map in a frame that traces
	// (lighting.glsl's CloseMapShare).
	bool closeShadowed{false};

	// What the depth prepass and the cascades draw it with where it is not the renderer's own, which
	// they are empty for: an alpha-tested material's programs, which test its alpha
	// (depth_prepass_masked, shadow_depth_masked), and a double-sided one's prepass, both faces. An
	// alpha-tested material has no meshlet variant, so its draws are indexed.
	PipelineRef prepassPipeline;
	PipelineRef meshletPrepassPipeline;
	PipelineRef shadowPipeline;

	// What cuts an alpha-tested one out (CutOutIn), which a bake is known by (Model::m_opacity); 0
	// where none may stand for it: nothing it does so by can be baked, or its texture was loaded again
	// since the start.
	std::uint64_t cutOut{0};

	// The element of the screen in the world it shows (MaterialCache::ResolveScreen); kNoTexture for
	// none.
	std::uint32_t screen{kNoTexture};
};

// A place a draw's entity shows a screen at (Scene::ScreenPlace), as the device has it: the element of
// the screen's image, and how bright it is.
struct ShownScreen
{
	std::string_view place;
	std::uint32_t texture{kNoTexture};
	float brightness{1.0f};
};

// The materials on the device (docs/rendering.md): what a draw binds for its material, which is a
// pipeline for the material's program and an offset into the frame's material buffer, where the
// material's block holds its kMaterialTextureSlots indices into the texture table and its
// parameters.
//
// The texture table is one descriptor set (set 1), bound with the frame's: an array of
// DeviceContext::kTextureTableSize sampled images, partially bound and updated after bind, and the
// sampler, once as it repeats and once held to a texture's edges. A texture takes an element as
// it is placed, and gives it back once no frame in flight can read it, so an element is written
// only while no submission reads it. The fallbacks hold the first elements, by TextureFallback.
//
// Two kinds of material. A named one is a material file, loaded through the resource manager with
// its textures, and rebuilt when either reloads; it is keyed on its path, so a scene reload does
// not make it stale, and the renderer releases the ones the new scene no longer draws. A model's
// own is what a glTF primitive or a procedural shape without a material draws with: a cooked
// primitive's library material, a named one, or the default "mesh" program at its defaults, with the
// primitive's embedded base-colour image, keyed on the Model's address. The model cache calls Forget as
// a model goes, before the next allocation can be given the address (render/vulkan/ModelCache.h).
//
// Nothing a frame in flight may read is destroyed on the spot. The image of a texture a reload
// replaced, and its element of the table, wait in a queue for kFramesInFlight frames.
class MaterialCache
{
  public:
	using Binding = MaterialBinding;

	// Where a block's parameters begin in it, after its slots and its sets.
	static constexpr std::size_t kBlockParameters = 15;

	MaterialCache(
	    std::shared_ptr<DeviceContext> pDeviceContext, const Vfs::FileSystem &assets,
	    Resource::ResourceManager &resources, PipelineCache &pipelines, std::uint32_t framesInFlight);

	MaterialCache(const MaterialCache &) = delete;

	MaterialCache &operator=(const MaterialCache &) = delete;

	// The layouts and the render states are the renderer's: the opaque pass's for an opaque program,
	// the transparent draws' for a transparent one and the refractive draws' for a refractive one
	// (ProgramBlend), and the opaque pass's meshlet
	// variant of an opaque one where the meshlet path is on (meshlets); and the depth prepass's and
	// the cascades', for an alpha-tested or double-sided material's own. Makes the texture
	// table in the layout given. The programs' ray variants are built against rayLayout, the scene's
	// with the rays' set after its own; null where the sun's shadows are never traced. The opaque ones'
	// glossy variants are built with the glossy state, for what is rough so many times past its limit
	// (Geometry::MayMirror), 0 for none.
	// Registers the texture and material loaders, so a renderer is made once per resource manager.
	// Reads the default program, which a missing asset tree fails here.
	void Init(
	    VkDescriptorSetLayout textureLayout, VkPipelineLayout sceneLayout, VkPipelineLayout rayLayout,
	    const RenderState &sceneState, const RenderState &transparentState,
	    const RenderState &refractiveState, const RenderState &prepassState,
	    const RenderState &shadowState, bool meshlets, const RenderState &glossyState = {},
	    float glossyReach = 0.0f);

	// Registers the texture and material loaders, as Init does, without its device objects or its
	// programs: for a test of what loads through them, where a material's program does not build and
	// it falls back.
	void RegisterLoaders();

	VkDescriptorSet GetTextureSet() const
	{
		return m_textureSet;
	}

	// Releases every handle and frees everything, queued or not, once no frame in flight reads any of
	// it: its owner (Renderer) waits for the device first. The resource manager outlives this, and
	// its loaders must not run after it.
	~MaterialCache();

	// The frame's start, after its slot's fence: what was retired kFramesInFlight frames before is
	// no longer read by any submission, and is freed. Places the streamed textures' levels read since
	// the last, each texture's image and element replaced by one with them, and asks the
	// I/O worker for the levels draws want that are not yet read. Starts the frame's material blocks
	// with the default program's, at offset 0.
	void BeginFrame(std::uint64_t frameNumber, std::vector<glm::vec4> &parameters);

	// The longest wave's length of each water resolved this frame, in metres and none twice, in the
	// order its waves parameter's w names them (WaterTiles).
	std::span<const float> WaterLengths() const
	{
		return m_waterLengths;
	}

	// Whether any material made so far draws water.
	bool HasWater() const
	{
		return m_hasWater;
	}

	// IRenderer::SetRipples.
	void SetRipples(const Ripples &ripples)
	{
		m_ripples = ripples;
	}

	const Ripples &GetRipples() const
	{
		return m_ripples;
	}

	// IRenderer::SetSwell.
	void SetSwell(const SwellScale &swell)
	{
		m_swell = swell;
	}

	const SwellScale &GetSwell() const
	{
		return m_swell;
	}

	// The copies of the textures placed since the last frame, at the head of the frame's command
	// buffer, ahead of all that samples them.
	void RecordUploads(VkCommandBuffer commandBuffer);

	// A named material for this frame, bound to a model's sets: its roles found among the model's
	// (ResolveSets), its block appended once a frame for each set of roles it is drawn on, its
	// parameters evaluated at the presentation time. Null while it or one of its textures is loading
	// for the first time, and after it failed or reads a role the model lacks (logged once, naming
	// the material and the model), when the draw falls back to the model's own. Its streamed textures
	// want the levels a draw that covers at most pixelsPerUnit pixels a unit of the model's length
	// samples (docs/rendering.md, "Streaming textures"), planned by PlanTextures and read by a later
	// BeginFrame; none at 0, for a draw out of the view. A masked material's base colour wants
	// castPixelsPerUnit too where finer, as the finest cascade its draw casts into draws it
	// (TexelPixels::cast), since its shadow samples that map and no other.
	const Binding *Resolve(
	    const std::string &virtualPath, const Model &model, double time,
	    std::vector<glm::vec4> &parameters, double pixelsPerUnit, double castPixelsPerUnit = 0.0);

	// Where in the frame's material buffer the block of a particle emitter's material is
	// (ProgramDefinition::particles), placed once a frame, its textures wanted whole: nothing while it
	// or one of them is loading for the first time, and after it failed, which is logged once.
	std::optional<ParticleMaterial> ResolvePicture(
	    const std::string &virtualPath, double time, std::vector<glm::vec4> &parameters);

	// Where in the frame's material buffer the block of a decal's material is, which the program mesh
	// draws, placed at each call, its textures wanted whole: nothing while it or one of them is loading
	// for the first time, and after it failed or was refused, which is logged once.
	std::optional<std::uint32_t> ResolveDecal(
	    const std::string &virtualPath, double time, std::vector<glm::vec4> &parameters);

	// A draw's own binding, with a block of its own, where the material it draws names one of the
	// places it shows a screen at: that of the named material, or with none of the one library material
	// its model has. Null where it names none, and for a model of several materials, logged once if one
	// of them names a screen: the draw's batch binds one material. The rest is as Resolve has it.
	const Binding *ResolveScreen(
	    const std::string *pNamed, const Model &model, std::span<const ShownScreen> shown, double time,
	    std::vector<glm::vec4> &parameters, double pixelsPerUnit, double castPixelsPerUnit = 0.0);

	// An image of the renderer's own in an element of the texture table, of that many bytes, which
	// count towards the textures'. Throws std::runtime_error for a table that is full.
	std::uint32_t PlaceImage(VkImageView view, std::uint64_t bytes, const std::string &name);

	// Such an image and its element, let go once no frame in flight reads them.
	void ReleaseImage(Image image, Owned<VkImageView> view, std::uint32_t texture);

	// Whether a named material asked for before failed, or a texture of it did.
	bool Failed(const std::string &virtualPath) const;

	// Releases a named material, and with it the textures no other names, unless the last frame drew
	// it.
	void Release(const std::string &virtualPath);

	// Asks for a named material, its textures and its pipelines now, as Resolve does, without drawing
	// it, and says whether it is settled: all of them in, or failed (logged, or the resource manager's
	// to report), when a draw of it falls back.
	bool Prefetch(const std::string &virtualPath);

	// PipelineCache::Options::settled.
	bool Settled() const
	{
		return m_pipelines.Settled();
	}

	// A model's own materials, one a primitive of its levels, made on first use, and their blocks
	// appended once a frame: for a draw with no named material, before its primitives are recorded. A
	// primitive that binds a library material (ModelPrimitive::material) draws it, resolved as a named
	// one at the presentation time, transparent or not, and while it is loading, or failed, the default
	// program at its defaults. Its library materials' textures want the levels Resolve's do, for the
	// most pixels a unit any draw of the model covers.
	void EnsureModel(
	    const Model &model, double time, std::vector<glm::vec4> &parameters, double pixelsPerUnit,
	    double castPixelsPerUnit = 0.0);

	// Whether a streamed texture's finer levels are being read, or wanted and not yet asked for
	// (docs/rendering.md, "Streaming textures"): the shell counts them as loading, as it does meshlet
	// pages.
	bool Streaming() const;

	// The clock a streamed texture's finer levels fade in by (docs/rendering.md, "The texture
	// fade"): the frame's presentation time, when a fade begun this frame begins (kShownWhole for
	// a frame shown whole), and the fade's seconds (IRenderer::SetFadeInSeconds). Set before the
	// frame's draws resolve their materials.
	void SetFadeClock(double now, double begins, float seconds)
	{
		m_fadeNow = now;
		m_fadeBegins = begins;
		m_fadeSeconds = seconds;
	}

	// Whether what glows by a wave is eased, as flashing is held down (Geometry::EvaluateParameters).
	void SetCalm(bool calm)
	{
		m_calm = calm;
	}

	// Places each texture fade back in time so it is as far in over a fade of to seconds as it is
	// over one of from (RetimeFade).
	void RetimeFades(double now, float from, float to);

	// What the texture table's textures hold on the device: every level of each, the fallbacks and the
	// models' own included.
	std::uint64_t TextureBytes() const
	{
		return m_textureBytes;
	}

	// The most the textures hold on the device (RendererOptions::textureBudget), 0 for
	// kDefaultTextureBudget (docs/rendering.md, "The texture budget").
	void SetTextureBudget(std::uint64_t bytes)
	{
		m_textureBudget = bytes != 0 ? bytes : kDefaultTextureBudget;
	}

	std::uint64_t TextureBudget() const
	{
		return m_textureBudget;
	}

	// Plans each streamed texture's levels for the budget from the frame's wants, once its draws have
	// resolved their materials (docs/rendering.md, "The texture budget"): the next BeginFrame reads
	// what the plan gives that a texture lacks, finer or coarser. Planned in the order of the
	// textures' paths, so the same wants give the same levels.
	void PlanTextures();

	// A model's own base-colour images, decoded as it loaded (ModelPrimitive::baseColor), each uploaded
	// into an element of the texture table, and freed from the model: on the main thread, with the
	// model's buffers. One the device or the table refuses is logged, naming the model's path and the
	// primitive, and its primitive draws white.
	void PlaceBaseColors(Model &model, std::string_view path);

	// The format a texture is transcoded to for the device: BC7 where it samples it.
	TranscodeTarget Target() const
	{
		return m_transcodeTarget;
	}

	// Whether each of a model's own materials is opaque with a meshlet variant that is made, as
	// EnsureModel would have them now. Not while one is on its way, nor before a frame has placed it
	// once.
	bool DrawnByMeshlets(const Model &model);

	// A model's own material for one primitive, which EnsureModel made and placed this frame.
	Binding Ensure(const Model &model, std::size_t primitiveIndex) const;

	// Retires a model's own materials, which wait out the frames in flight: the model is going, and
	// its address may be the next one's.
	void Forget(const Model &model);

	// From now on every material has the pipelines that show a view of its surface: nothing is made for
	// them in a run that shows none.
	void ShowSurfaces();

	// Whether the blocks placed from the next BeginFrame on have beside them what the views of cost
	// read of their textures, and those words: at a block's offset in the frame's parameters, a word a
	// slot (cost.glsl).
	void MeasureCosts(bool measures)
	{
		m_measuresCosts = measures;
	}

	const std::vector<glm::uvec4> &CostWords() const
	{
		return m_costWords;
	}

	// The path of the texture in an element of the table; empty for a fallback, or an image of a
	// model's or of the renderer's own.
	std::string TexturePath(std::uint32_t element) const;

	// IRenderer::TextureUses.
	std::vector<TextureUse> TextureUses() const;

	// The textures of a library material, or the images a model's own file holds, each by a name that
	// is its own, with what the whole of it takes on the device.
	using NamedBytes = std::map<std::string, std::uint64_t>;
	void AddTextures(const std::string &material, NamedBytes &textures) const;
	void AddTextures(const Model &model, NamedBytes &textures) const;

	// The library material a binding Resolve gave is of; empty for none of them.
	std::string_view MaterialOf(const Binding *pBinding) const;

	// Reads again each program whose descriptor changed on the disk, and returns how many were. A
	// program is replaced where it is, which the default program's pointer and every holder's
	// reference stay valid through, and the named materials resolve again on their next use, as do
	// the models' own, which take the default program's as it is each frame. A descriptor that is
	// refused leaves the program as it was, logged once, naming the file, and is tried again when it
	// changes again. Nothing a frame in flight reads is destroyed: the pipelines are the pipeline
	// cache's, and the textures a material lets go of wait in the retired queue. The programs the
	// pipeline cache built again (PipelineCache::ReloadChanged), and a descriptor no program could be
	// made from that changed, resolve the materials again too, so one that failed on a stage or a
	// descriptor since repaired is drawn. Between frames only, before BeginFrame.
	std::size_t ReloadChangedPrograms(std::span<const std::string> rebuilt = {});

	// The texture table's element of a light's profile or pattern (Scene::LightComponent), asked for on
	// first use, and all of its levels wanted: kNoTexture while it loads, and 0, for none, once it has
	// failed, which the resource manager says.
	std::uint32_t LightPicture(const std::string &virtualPath);

	// Releases every named material and light's picture this frame did not resolve: after a scene
	// reload, the ones the new scene does not draw. What they bound waits out the frames in flight.
	void ReleaseUnresolved();

  private:
	using TextureSlots = std::array<std::uint32_t, Geometry::kMaterialTextureSlots>;

	struct ModelMaterial
	{
		Image image{};
		Owned<VkImageView> view;
		std::uint32_t texture{kNoTexture};

		// What it binds this frame: the default program's, or its library material's.
		Binding binding;
	};

	struct ModelMaterials
	{
		std::vector<ModelMaterial> primitives;

		// The last frame that placed their blocks.
		std::uint64_t parameterFrame{~std::uint64_t{0}};
	};

	// A named material on the meshes whose sets have one set of roles.
	struct BoundMaterial
	{
		Geometry::MaterialSets sets;

		// Set when a role it reads is not among them; a reload of the material clears it.
		bool failed{false};

		// The last frame that placed its block.
		std::uint64_t parameterFrame{~std::uint64_t{0}};
		Binding binding;

		// Its material's pipelines for meshlets again, made for what the material reads of these
		// meshes' vertices alone (Geometry::VertexReads): the same picture for less, drawn with once
		// they are made.
		Binding lean;
		std::vector<PipelineRef> asked;
		bool leanMade{false};
	};

	using SetRoles = std::tuple<std::vector<std::string>, std::vector<std::string>>;

	struct NamedMaterial
	{
		Resource::Held<Geometry::MaterialDefinition> definition;

		// What the resolution was built from; a revision that moves rebuilds it.
		std::uint32_t definitionRevision{0};
		std::uint32_t programsRevision{0};
		std::array<Resource::Held<TextureResource>, Geometry::kMaterialTextureSlots> textures{};
		Geometry::ResolvedMaterial resolved;

		// Its pipelines and what its program and variants make of it (Pipelines), which its binding
		// takes once its textures are ready and all of the pipelines are made.
		Binding pipelines;
		std::vector<PipelineRef> asked;
		bool made{false};

		// The program's name.
		std::string program;

		// Its program's ProgramDefinition::streams.
		bool streams{false};

		// Its blend is ProgramBlend::Masked, so its shadow samples its base colour.
		bool masked{false};

		// Its program's ProgramDefinition::particles; and that an emitter which names another's was
		// logged.
		bool particles{false};
		bool refusedByEmitter{false};

		// That a decal which names a material of a program that lays none was logged.
		bool refusedByDecal{false};

		// What its definition cuts it out by (Geometry::CutOutOf), or 0.
		std::uint64_t cutOut{0};

		// Each slot's element of the texture table, as its texture is now: a reload's new one, or the
		// fallback for a slot that is empty or whose texture failed.
		TextureSlots slots{};

		// Set when the definition at definitionRevision cannot be drawn; a reload clears it.
		bool failed{false};

		// The last frame that resolved it.
		std::uint64_t resolvedFrame{0};

		// The frame Refresh last had it ready in, all of which it stays so.
		std::uint64_t readyFrame{0};

		// What every binding of it binds but its block.
		Binding binding;

		// By the texture coordinate and colour roles of the meshes it is drawn on.
		std::map<SetRoles, BoundMaterial, std::less<>> bound;
	};

	// What waits for the frames in flight to be done with it: drawn last by frame, so freed by the
	// BeginFrame whose slot's fence says frame is done.
	struct Retired
	{
		std::uint64_t frame{0};
		Image image{};
		Owned<VkImageView> view;
		std::uint32_t texture{kNoTexture};
	};

	struct Program
	{
		Geometry::ProgramDefinition definition;
		Geometry::ResolvedMaterial defaults;

		// It has a variant that takes shadows by rays (HasVariant).
		bool rayVariant{false};

		// And one that leaves its reflections to the passes after, where those are
		// (kGlossyVariantSuffix).
		bool glossyVariant{false};

		// And, of one that may be transparent, one that leaves depth of field its depth
		// (kLensVariantSuffix).
		bool lensVariant{false};

		// And one that shows a view of its surface (kViewVariantSuffix).
		bool viewVariant{false};

		// And, of a refractive one, the two that trace at half the size and draw with what that met
		// (kTracedVariantSuffix, kLaidVariantSuffix).
		bool tracedVariants{false};

		// What a primitive with no material binds, but its block: the default program's alone.
		Binding pipelines;
	};

	// The named material at the path, asked for on first use, marked resolved this frame.
	NamedMaterial &Named(const std::string &virtualPath);

	// The program's descriptor, read once (ReloadChangedPrograms reads it
	// again); throws for a program that is not in the asset tree.
	Program &GetProgram(const std::string &name);

	// The program as its descriptor and SPIR-V are now; throws as GetProgram does, and for a
	// descriptor that is refused.
	Program MakeProgram(const std::string &name);

	// Which of the frame's longest waves (WaterLengths) one of so many metres is: another where there
	// are as many as there can be, the nearest to it.
	std::size_t WaterLength(float metres);

	// Why a program that can be masked cannot be paired with the masked depth programs, whose coverage
	// its fragment stage must compute: its descriptor, its stages and theirs are not one mount's, or
	// its fragment stage does not test its masked variant's bit (kAlphaTestVariantConstant); nothing
	// when it can be. Records the files, so a change to one makes the program again. Throws as
	// ProgramFiles::Read does for its fragment stage.
	std::optional<std::string> UnpairedCoverage(
	    const std::string &name, const Geometry::ProgramDefinition &definition);

	// Whether the program has a variant under a suffix, of the same mount as its own fragment stage, so
	// a mod that replaces the one is not drawn with the other; logged where it has none, with what it
	// goes without.
	bool HasVariant(const std::string &name, const char *suffix, const char *without);

	// What the programs that write such movement draw with (MaterialBinding::overlaidMotionPipeline).
	RenderState OverlaidMotionState(VkCullModeFlags cullMode) const;

	// And those that leave depth of field their depth (MaterialBinding::lensPipeline).
	RenderState LensState(VkCullModeFlags cullMode) const;

	// The pipelines of a program built with the variants a material uses, and by whether it may mirror
	// (Geometry::MayMirror), asked for the first time and listed in asked: what a binding binds but its
	// block, once all of them are made. Those for meshlets read what is said of their vertices
	// (RenderState::reads).
	Binding Pipelines(
	    const std::string &name, const Program &program, const Geometry::ResolvedMaterial &material,
	    std::vector<PipelineRef> &asked, std::uint32_t meshletReads = ~0u);

	// Whether every one of a material's pipelines is made, waited for where the cache is settled;
	// throws for one that could not be.
	bool AllMade(std::span<const PipelineRef> asked) const;

	// Has a material's textures wanted whole this frame.
	void WantWhole(const NamedMaterial &material);

	// Whether a particle's sheet divides a texture's sides into frames of whole texels.
	static bool HoldsFrames(const Geometry::ResolvedMaterial &material, const TextureResource &texture);

	// Resolves a named material again if its definition moved, and takes its textures' elements as
	// they are now. False while it cannot be drawn yet, or at all.
	bool Refresh(const std::string &virtualPath, NamedMaterial &material);

	// Stages the texture and gives it an element of the table, which this writes. Throws, having
	// freed what it made, when either fails: the table is full when every element is held.
	std::uint32_t Upload(
	    const TextureData &data, const std::string &name, Image &image, Owned<VkImageView> &view);

	// A material's block: its slots' elements, the sets it reads, then its parameters at a
	// presentation time.
	void AppendBlock(
	    const TextureSlots &slots, const Geometry::MaterialSets &sets,
	    const Geometry::ResolvedMaterial &material, double time, std::vector<glm::vec4> &parameters);

	static TextureSlots FallbackSlots(const Geometry::ResolvedMaterial &material);

	// A slot's word in a material's block for the texture: its element of the table, and above it, for
	// a streamed texture whose finer levels are fading in, the level its draws sample no finer than
	// (material_block.glsl's MaterialTextureMinLod), the fade begun on its first frame drawn.
	std::uint32_t SlotWord(const TextureResource &texture);

	// A texture just uploaded, and the run's own word of its path.
	void KeepRun(TextureResource &texture, std::string_view path);

	// The levels a draw of the material on the model's sets wants of its streamed textures, at most
	// pixelsPerUnit pixels a unit of the model, or castPixelsPerUnit for a masked material's base
	// colour where more.
	void WantLevels(
	    const NamedMaterial &material, const Geometry::MaterialSets &sets, const Model &model,
	    double pixelsPerUnit, double castPixelsPerUnit) const;

	// Places the levels read, then asks for those wanted (BeginFrame).
	void StreamTextures();

	// What the textures hold on the device, less the images retired, which wait out the frames in
	// flight uncounted.
	std::uint64_t LiveTextureBytes() const;

	void Retire(Retired retired);

	// The retired texture's element given back to the table; its image and view go with it.
	void Free(Retired &retired);

	std::shared_ptr<DeviceContext> m_pDeviceContext;
	Resource::ResourceManager &m_resources;
	PipelineCache &m_pipelines;

	// The mounts a warning names.
	const Vfs::FileSystem &m_assets;

	// The programs' descriptors as they were read (ReloadChangedPrograms), and the files a masked
	// program is paired with the masked depth programs by (UnpairedCoverage).
	ProgramFiles m_descriptors;
	const std::uint32_t m_framesInFlight;
	TranscodeTarget m_transcodeTarget{TranscodeTarget::Rgba8};

	Owned<VkDescriptorPool> m_texturePool;
	VkDescriptorSet m_textureSet{VK_NULL_HANDLE};

	// The elements given back, reused before the table grows; and the first never yet given.
	std::vector<std::uint32_t> m_freeTextures;
	std::uint32_t m_nextTexture{0};
	VkPipelineLayout m_sceneLayout{VK_NULL_HANDLE};
	VkPipelineLayout m_rayLayout{VK_NULL_HANDLE};
	bool m_meshlets{false};
	RenderState m_sceneState;
	RenderState m_glossyState;
	float m_glossyReach{0.0f};
	RenderState m_transparentState;
	RenderState m_refractiveState;
	RenderState m_prepassState;

	RenderState m_shadowState;
	Owned<VkSampler> m_sampler;
	Owned<VkSampler> m_edgeSampler;

	// The empty-slot textures, by TextureFallback, which is also their element of the table.
	std::array<Image, 3> m_fallbackImages{};
	std::array<Owned<VkImageView>, 3> m_fallbackViews{};

	// A program's descriptor read again moves it, so a named material built against the one before
	// resolves again.
	std::uint32_t m_programsRevision{0};
	std::map<std::string, Program> m_programs;
	Program *m_pDefaultProgram{nullptr};
	std::unordered_map<std::string, NamedMaterial> m_named;

	// The lights' pictures, by path, each with the last frame that asked for it.
	struct HeldPicture
	{
		Resource::Held<TextureResource> texture;
		std::uint64_t askedFrame{0};
	};
	std::unordered_map<std::string, HeldPicture> m_lightPictures;
	std::unordered_map<const Model *, ModelMaterials> m_models;

	// The frame's draws that show a screen, each where it stays until the next BeginFrame; and the
	// models logged for having more materials than the one a screen's draw can bind.
	std::deque<Binding> m_screenBindings;
	std::vector<float> m_waterLengths;
	bool m_hasWater{false};

	Ripples m_ripples;
	SwellScale m_swell;
	std::set<std::string> m_screensRefused;
	std::vector<Retired> m_retired;
	std::uint64_t m_frame{0};
	bool m_loadersRegistered{false};

	// What each element of the table holds on the device, and all of them together; and the most they
	// came to, which the destructor logs.
	std::vector<std::uint64_t> m_elementBytes;
	bool m_measuresCosts{false};
	bool m_showsSurfaces{false};
	std::vector<glm::uvec4> m_costWords;

	// Every texture a path has had loaded in this run.
	std::map<std::string, TextureRun> m_runs;

	// Of each element in this frame, the part of the words that is its texture's own.
	std::vector<std::uint32_t> m_elementCosts;
	std::uint64_t m_textureBytes{0};
	std::uint64_t m_mostTextureBytes{0};
	std::uint64_t m_textureBudget{kDefaultTextureBudget};
	TextureStaging m_staging;

	// Levels read on the worker: the texture's, from first, decoded, or why they could not be.
	struct ReadLevels
	{
		std::weak_ptr<TextureStream> pStream;
		std::uint32_t first{0};
		TextureData data;
		std::string error;
	};

	// The streamed textures by their paths, so that they are planned in the same order however they
	// were loaded, and held weakly, so a texture released drops out; the reads in flight; and what the
	// worker's completions read, shared, so a read that completes after the cache is gone has somewhere
	// to go.
	std::vector<std::weak_ptr<TextureStream>> m_streams;
	std::uint32_t m_reading{0};
	std::shared_ptr<std::deque<ReadLevels>> m_pRead{std::make_shared<std::deque<ReadLevels>>()};
	std::uint64_t m_streamedReads{0};

	// The fade's clock (SetFadeClock).
	double m_fadeNow{0.0};
	double m_fadeBegins{0.0};
	float m_fadeSeconds{0.0f};
	bool m_calm{false};
};
} // namespace Jettison::Render
