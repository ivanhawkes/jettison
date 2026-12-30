#include "vulkan/MaterialCache.h"

#include <doctest/doctest.h>

#include <dlfcn.h>

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <set>
#include <span>
#include <string>
#include <unistd.h>
#include <utility>
#include <vector>

#include <glm/glm.hpp>

#include <jettison/animation/Components.h>
#include <jettison/animation/Rig.h>
#include <jettison/animation/RigLoader.h>
#include <jettison/core/File.h>
#include <jettison/geometry/Opacity.h>
#include <jettison/jobs/IoWorker.h>
#include <jettison/jobs/WorkerPool.h>
#include <jettison/resource/ResourceManager.h>
#include <jettison/scene/Components.h>
#include <jettison/scene/Scene.h>
#include <jettison/scene/SceneSystems.h>
#include <jettison/vfs/FileSystem.h>

#include <jettison/test/LogCapture.h>
#include <jettison/test/Scratch.h>

#include "DeviceFixture.h"
#include "vulkan/Model.h"
#include "vulkan/ModelCache.h"
#include "vulkan/PipelineCache.h"
#include "vulkan/SceneDraws.h"

namespace
{
// The images copied into since a test last looked.
std::vector<VkImage> copiedImages;
} // namespace


// Stands in front of the loader's, as InjectedResultTests.cpp's do.
extern "C" VKAPI_ATTR void VKAPI_CALL vkCmdCopyBufferToImage(
    VkCommandBuffer commandBuffer, VkBuffer srcBuffer, VkImage dstImage, VkImageLayout dstImageLayout,
    uint32_t regionCount, const VkBufferImageCopy *pRegions)
{
	static const auto next =
	    reinterpret_cast<PFN_vkCmdCopyBufferToImage>(dlsym(RTLD_NEXT, "vkCmdCopyBufferToImage"));
	copiedImages.push_back(dstImage);
	next(commandBuffer, srcBuffer, dstImage, dstImageLayout, regionCount, pRegions);
}

using namespace Jettison;
using namespace Jettison::Render;

namespace
{
constexpr std::uint32_t kFramesInFlight = 2;

constexpr const char *kMaterial = "materials/probe.material.yaml";

// A "mesh" program the test can break: the debug lines' stages, which read the frame's constants
// alone, so the pipelines build in a layout of the frame's first binding and the texture table, and a
// variant, which a material uses by its parameter and builds a pipeline of its own for.
constexpr const char *kProgram = R"(version: 1
parameters:
  - name: probe
    default: [0, 0, 0, 0]
textures:
  - name: baseColor
    fallback: White
variants:
  - name: probe
    parameters: [probe]
)";


void WriteText(const std::filesystem::path &path, const std::string &text)
{
	std::filesystem::create_directories(path.parent_path());
	std::ofstream{path, std::ios::binary | std::ios::trunc} << text;
}


// A material of the program with a texture of the cooked test content, and the probe variant's
// parameter at a value, or at its default with none.
std::string Material(const std::string &texture, const std::string &probe = {})
{
	std::string text =
	    "version: 1\nprogram: mesh\ntextures:\n  - slot: baseColor\n    path: " + texture + "\n";
	if (!probe.empty())
		text += "parameters:\n  - name: probe\n    value: [" + probe + ", 0, 0, 0]\n";
	return text;
}

// A mount of the test's own at root, made afresh: the probe program, its stages the debug lines'.
void WriteProbe(const std::filesystem::path &root)
{
	std::filesystem::remove_all(root);
	const std::filesystem::path shaders = root / "shaders";
	WriteText(shaders / "mesh.program.yaml", kProgram);
	const std::filesystem::path engineShaders =
	    std::filesystem::path{JETTISON_ENGINE_ASSET_DIR} / "shaders";
	std::filesystem::copy_file(engineShaders / "debug_line.vert.spv", shaders / "mesh.vert.spv");
	std::filesystem::copy_file(engineShaders / "debug_line.frag.spv", shaders / "mesh.frag.spv");
}


// A program's parameters and textures laid out as the masked depth programs read mesh's
// (alpha_test.glsl), without its version or variants.
std::string MaskedLayout()
{
	std::string layout = "streams: true\nparameters:\n  - name: baseColor\n    default: [1, 1, 1, 1]\n";
	for (int parameter = 1; parameter < 18; ++parameter)
		layout += "  - name: unused" + std::to_string(parameter) + "\n    default: [0, 0, 0, 0]\n";
	layout += "  - name: alphaTest\n    default: [0, 0, 0, 0]\n";
	layout += "textures:\n  - name: baseColor\n    fallback: White\n  - name: normal\n    fallback: "
	          "FlatNormal\n";
	return layout;
}


// A masked mesh in a mount of its own at root, over what is there: the descriptor, the debug lines'
// vertex stage and the masked probe's fragment stage (masked_probe.frag), which tests the masked
// variant at bit 0, and the masked depth programs' stages and those of a refractive draw's movement,
// the debug lines'.
void WriteMaskedMesh(const std::filesystem::path &root, const std::string &descriptor)
{
	const std::filesystem::path shaders = root / "shaders";
	WriteText(shaders / "mesh.program.yaml", descriptor);
	const std::filesystem::path engineShaders =
	    std::filesystem::path{JETTISON_ENGINE_ASSET_DIR} / "shaders";
	const auto overwrite = std::filesystem::copy_options::overwrite_existing;
	std::filesystem::copy_file(
	    engineShaders / "debug_line.vert.spv", shaders / "mesh.vert.spv", overwrite);
	std::filesystem::copy_file(
	    std::filesystem::path{JETTISON_COOKED_CONTENT_DIR} / "shaders" / "masked_probe.frag.spv",
	    shaders / "mesh.frag.spv", overwrite);
	for (const char *program : {"depth_prepass_masked", "shadow_depth_masked", "overlaid_motion"})
		for (const char *stage : {"vert", "frag"})
			std::filesystem::copy_file(
			    engineShaders / (std::string{"debug_line."} + stage + ".spv"),
			    shaders / (std::string{program} + "." + stage + ".spv"), overwrite);
}


// One triangle with texture coordinates, a model for the materials to resolve against.
auto Triangle()
{
	const auto at = [](float x, float y)
	{
		Vertex vertex{};
		vertex.pos = {x, y, 0.0f};
		return vertex;
	};
	std::vector<Model::MeshLevel> levels(1);
	levels[0].vertices = {at(0.0f, 0.0f), at(1.0f, 0.0f), at(1.0f, 1.0f)};
	levels[0].texCoords = {{0.0f, 0.0f}, {1.0f, 0.0f}, {1.0f, 1.0f}};
	levels[0].indices = {0, 1, 2};
	return Model::FromMeshes(std::move(levels), glm::vec3{1.0f}, "square");
}


// The layouts the probe program's pipelines build in: the frame's first binding and the texture
// table; and the material cache made ready with them.
struct ProbeLayouts
{
	VkDevice handle{VK_NULL_HANDLE};
	VkDescriptorSetLayout frameLayout{VK_NULL_HANDLE};
	VkDescriptorSetLayout textureLayout{VK_NULL_HANDLE};
	VkPipelineLayout layout{VK_NULL_HANDLE};

	explicit ProbeLayouts(const TestDevice &device) : handle{device.context->GetLogicalDevice()}
	{
		const VkDescriptorSetLayoutBinding frameBinding{
		    0, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1, VK_SHADER_STAGE_VERTEX_BIT, nullptr};
		VkDescriptorSetLayoutCreateInfo frameInfo{};
		frameInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
		frameInfo.bindingCount = 1;
		frameInfo.pBindings = &frameBinding;
		REQUIRE(vkCreateDescriptorSetLayout(handle, &frameInfo, nullptr, &frameLayout) == VK_SUCCESS);
		const std::array<VkDescriptorSetLayoutBinding, 3> textureBindings{{
		    {0, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, DeviceContext::kTextureTableSize,
		     VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
		    {1, VK_DESCRIPTOR_TYPE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
		    {2, VK_DESCRIPTOR_TYPE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
		}};
		const std::array<VkDescriptorBindingFlags, 3> textureFlags{
		    VK_DESCRIPTOR_BINDING_PARTIALLY_BOUND_BIT | VK_DESCRIPTOR_BINDING_UPDATE_AFTER_BIND_BIT, 0,
		    0};
		VkDescriptorSetLayoutBindingFlagsCreateInfo flagsInfo{};
		flagsInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_BINDING_FLAGS_CREATE_INFO;
		flagsInfo.bindingCount = static_cast<std::uint32_t>(textureFlags.size());
		flagsInfo.pBindingFlags = textureFlags.data();
		VkDescriptorSetLayoutCreateInfo textureInfo{};
		textureInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
		textureInfo.pNext = &flagsInfo;
		textureInfo.flags = VK_DESCRIPTOR_SET_LAYOUT_CREATE_UPDATE_AFTER_BIND_POOL_BIT;
		textureInfo.bindingCount = static_cast<std::uint32_t>(textureBindings.size());
		textureInfo.pBindings = textureBindings.data();
		REQUIRE(
		    vkCreateDescriptorSetLayout(handle, &textureInfo, nullptr, &textureLayout) == VK_SUCCESS);
		const std::array<VkDescriptorSetLayout, 2> sets{frameLayout, textureLayout};
		VkPipelineLayoutCreateInfo layoutInfo{};
		layoutInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
		layoutInfo.setLayoutCount = static_cast<std::uint32_t>(sets.size());
		layoutInfo.pSetLayouts = sets.data();
		REQUIRE(vkCreatePipelineLayout(handle, &layoutInfo, nullptr, &layout) == VK_SUCCESS);
	}

	ProbeLayouts(const ProbeLayouts &) = delete;
	ProbeLayouts &operator=(const ProbeLayouts &) = delete;

	~ProbeLayouts()
	{
		vkDestroyPipelineLayout(handle, layout, nullptr);
		vkDestroyDescriptorSetLayout(handle, textureLayout, nullptr);
		vkDestroyDescriptorSetLayout(handle, frameLayout, nullptr);
	}

	void Init(MaterialCache &materials) const
	{
		RenderState state;
		state.vertices = VertexLayout::Line;
		state.topology = VK_PRIMITIVE_TOPOLOGY_LINE_LIST;
		state.cullMode = VK_CULL_MODE_NONE;
		state.depthTest = false;
		state.depthWrite = false;
		state.colorFormat = VK_FORMAT_R8G8B8A8_UNORM;
		materials.Init(textureLayout, layout, layout, state, state, state, state, state, false);
	}
};


// The bytes a texture's levels take from first on down.
std::uint64_t ChainBytes(const TextureData &whole, std::size_t first)
{
	std::uint64_t total = 0;
	for (std::size_t level = first; level < whole.levels.size(); ++level)
		total += whole.levels[level].size;
	return total;
}


// Materials, each of its own copy of the 2048 floor grid in a mount of the test's, loaded at their
// coarsest levels, and what a frame that draws them does.
struct StreamedHeads
{
	// The level loaded first, 128 a side.
	static constexpr std::uint32_t kCoarsest = 4;


	static std::string TexturePath(std::size_t head)
	{
		return "textures/head-" + std::to_string(head) + ".ktx2";
	}


	StreamedHeads(const TestDevice &device, std::size_t count)
	    : pipelines{device.context, files},
	      materials{device.context, files, manager, pipelines, kFramesInFlight}, layouts{device}
	{
		const std::filesystem::path &root = scratch.Directory();
		WriteProbe(root);
		WriteText(root / "shaders" / "mesh.program.yaml", std::string{kProgram} + "streams: true\n");
		for (std::size_t head = 0; head < count; ++head)
		{
			CopyGrid(TexturePath(head));
			paths.push_back("materials/head-" + std::to_string(head) + ".material.yaml");
			WriteText(root / paths[head], Material(TexturePath(head)));
		}
		files.AddMount({"base", std::filesystem::path{JETTISON_COOKED_CONTENT_DIR}, false});
		files.AddMount({"probe", root, false});
		layouts.Init(materials);

		const auto settled = [&]
		{
			return std::ranges::all_of(
			    paths, [&](const std::string &path) { return materials.Prefetch(path); });
		};
		for (int attempt = 0; attempt < 100 && !settled(); ++attempt)
			manager.Update();
		REQUIRE(settled());
		whole = DecodeKtx2(files.Read(TexturePath(0)).value(), materials.Target(), "head");
		fixedBytes = materials.TextureBytes() - count * ChainBytes(whole, kCoarsest);
		for (std::size_t head = 0; head < count; ++head)
			textures.push_back(manager.Load<TextureResource>(TexturePath(head)));
	}


	~StreamedHeads()
	{
		for (const auto &texture : textures)
			manager.Release(texture);
	}


	void CopyGrid(const std::string &to) const
	{
		const std::filesystem::path target = scratch.Directory() / to;
		std::filesystem::create_directories(target.parent_path());
		std::filesystem::copy_file(
		    std::filesystem::path{JETTISON_COOKED_CONTENT_DIR} /
		        "textures/debug/floor-grid/floor-grid-color.ktx2",
		    target);
	}


	const TextureStream &Stream(std::size_t head) const
	{
		const TextureResource *pTexture = manager.TryGet(textures[head]);
		REQUIRE(pTexture != nullptr);
		REQUIRE(pTexture->pStream);
		return *pTexture->pStream;
	}


	void BeginFrame()
	{
		materials.BeginFrame(++frame, parameters);
	}


	// A frame that draws the first heads, each at its pixels a unit: whether any texture streams.
	bool Draw(std::span<const double> pixels)
	{
		BeginFrame();
		for (std::size_t head = 0; head < pixels.size(); ++head)
			REQUIRE(materials.Resolve(paths[head], *model, 0.0, parameters, pixels[head]) != nullptr);
		materials.PlanTextures();
		return materials.Streaming();
	}


	// What was read lands.
	void Land()
	{
		worker.WaitIdle();
		manager.Update();
	}


	// The frames in flight end, and with them the images they replaced.
	void LetGo()
	{
		for (std::uint32_t wait = 0; wait <= kFramesInFlight; ++wait)
			BeginFrame();
	}

	Test::Scratch scratch{"streamed-heads"};
	Vfs::FileSystem files;
	Jobs::IoWorker worker;
	Resource::ResourceManager manager{
	    files, worker, {.hotReload = false, .pollInterval = {}, .settleLoads = true}};
	PipelineCache pipelines;
	MaterialCache materials;
	const ProbeLayouts layouts;
	std::unique_ptr<Model> model{Triangle()};
	std::vector<std::string> paths;
	std::vector<Resource::ResourceHandle<TextureResource>> textures;
	std::vector<glm::vec4> parameters;
	std::uint64_t frame{0};

	// The grid decoded whole, and what the textures take besides the heads' levels.
	TextureData whole;
	std::uint64_t fixedBytes{0};
};
} // namespace


TEST_CASE("MaterialCache: a variant whose pipeline fails to build leaves the material's textures held")
{
	const TestDevice device;
	if (!device.context)
	{
		MESSAGE("no Vulkan device, not run: " << device.why);
		return;
	}
	const std::filesystem::path root = std::filesystem::temp_directory_path() /
	                                   ("jettison-material-cache-" + std::to_string(::getpid()));
	WriteProbe(root);
	const std::filesystem::path shaders = root / "shaders";
	const std::filesystem::path engineShaders =
	    std::filesystem::path{JETTISON_ENGINE_ASSET_DIR} / "shaders";
	const std::string first = "textures/debug/floor-grid/floor-grid-color.ktx2";
	const std::string second =
	    "textures/planets/habitable-earthlike-a/habitable-earthlike-a-color.ktx2";
	WriteText(root / kMaterial, Material(first));

	Vfs::FileSystem files;
	files.AddMount({"base", std::filesystem::path{JETTISON_COOKED_CONTENT_DIR}, false});
	files.AddMount({"probe", root, false});
	Jobs::IoWorker worker;
	Resource::ResourceManager manager{
	    files, worker, {.hotReload = false, .pollInterval = {}, .settleLoads = true}};
	PipelineCache pipelines{device.context, files};
	MaterialCache materials{device.context, files, manager, pipelines, kFramesInFlight};

	const ProbeLayouts layouts{device};
	layouts.Init(materials);

	// Settled once the material and its texture have loaded and it resolves.
	const auto settle = [&]
	{
		for (int attempt = 0; attempt < 100; ++attempt)
		{
			manager.Update();
			if (materials.Prefetch(kMaterial))
				return true;
		}
		return false;
	};
	REQUIRE(settle());

	// The material changes its texture and takes the variant, whose pipeline cannot build with the
	// fragment stage gone: it falls back, still holding the texture it had and nothing new.
	std::filesystem::remove(shaders / "mesh.frag.spv");
	WriteText(root / kMaterial, Material(second, "1"));
	manager.CheckForChanges();
	REQUIRE(settle());
	CHECK(manager.Loading() == 0);

	// Once the stage is back, the next change builds it and takes the new texture.
	std::filesystem::copy_file(engineShaders / "debug_line.frag.spv", shaders / "mesh.frag.spv");
	WriteText(root / kMaterial, Material(second, "0.5"));
	manager.CheckForChanges();
	REQUIRE(settle());

	std::filesystem::remove_all(root);
}


TEST_CASE(
    "MaterialCache: a particle's picture is placed without a model, and one it cannot show is refused")
{
	const TestDevice device;
	if (!device.context)
	{
		MESSAGE("no Vulkan device, not run: " << device.why);
		return;
	}
	const std::filesystem::path root = std::filesystem::temp_directory_path() /
	                                   ("jettison-particle-picture-" + std::to_string(::getpid()));
	WriteProbe(root);
	const auto sheet = [&](const char *path, const std::string &across, const std::string &texture)
	{
		WriteText(
		    root / path, "version: 1\nprogram: particle\nparameters:\n  - {name: sheet, value: [" +
		                     across + ", 1, 2, 0]}\ntextures:\n  - {slot: color, path: " + texture +
		                     "}\n");
	};
	const std::string grid = "textures/debug/floor-grid/floor-grid-color.ktx2";
	sheet("materials/puff.material.yaml", "2", grid);
	sheet("materials/uneven.material.yaml", "3", grid);
	sheet("materials/gone.material.yaml", "2", "textures/none-color.ktx2");
	const auto volume = [&](const char *path, const std::string &tiles)
	{
		WriteText(
		    root / path,
		    "version: 1\nprogram: particle\nparameters:\n  - {name: sheet, value: [2, 1, 2, 0]}\n"
		    "  - {name: volume, value: [" +
		        tiles + ", 1, 1, 0.1]}\ntextures:\n  - {slot: mask, path: " + grid +
		        "}\nheat:\n  - {at: 1, kelvin: 1900, nits: 9}\n");
	};
	volume("materials/deep.material.yaml", "2");
	volume("materials/uneven-deep.material.yaml", "3");
	WriteText(root / kMaterial, Material(grid));

	Vfs::FileSystem files;
	files.AddMount({"engine", std::filesystem::path{JETTISON_ENGINE_ASSET_DIR}, false});
	files.AddMount({"base", std::filesystem::path{JETTISON_COOKED_CONTENT_DIR}, false});
	files.AddMount({"probe", root, false});
	Jobs::IoWorker worker;
	Resource::ResourceManager manager{
	    files, worker, {.hotReload = false, .pollInterval = {}, .settleLoads = true}};
	PipelineCache pipelines{device.context, files};
	MaterialCache materials{device.context, files, manager, pipelines, kFramesInFlight};
	const ProbeLayouts layouts{device};
	layouts.Init(materials);
	const auto settle = [&](const char *path)
	{
		for (int attempt = 0; attempt < 100; ++attempt)
		{
			manager.Update();
			if (materials.Prefetch(path))
				return true;
		}
		return false;
	};

	std::vector<glm::vec4> parameters(3);
	CHECK_FALSE(materials.ResolvePicture("materials/puff.material.yaml", 0.0, parameters));
	REQUIRE(settle("materials/puff.material.yaml"));
	const auto placed = materials.ResolvePicture("materials/puff.material.yaml", 0.0, parameters);
	REQUIRE(placed);
	CHECK(placed->offset == 3);
	CHECK_FALSE(placed->volume);
	CHECK(parameters.size() > 3);
	REQUIRE(settle("materials/deep.material.yaml"));
	const auto deep = materials.ResolvePicture("materials/deep.material.yaml", 0.0, parameters);
	REQUIRE(deep);
	CHECK(deep->volume);

	// A sheet of three across does not divide the texture, nor do frames of three tiles, one is not
	// there, and a mesh's is no picture: each is settled, so nothing waits on it, and places nothing.
	const std::size_t before = parameters.size();
	for (const char *path :
	     {"materials/uneven.material.yaml", "materials/uneven-deep.material.yaml",
	      "materials/gone.material.yaml", kMaterial})
	{
		CAPTURE(path);
		REQUIRE(settle(path));
		CHECK_FALSE(materials.ResolvePicture(path, 0.0, parameters));
	}
	CHECK(materials.Failed("materials/uneven.material.yaml"));
	CHECK(parameters.size() == before);

	std::filesystem::remove_all(root);
}


TEST_CASE("MaterialCache: a texture loads its coarsest levels, and its finer ones as a draw nears it")
{
	const TestDevice device;
	if (!device.context)
	{
		MESSAGE("no Vulkan device, not run: " << device.why);
		return;
	}
	const std::filesystem::path root = std::filesystem::temp_directory_path() /
	                                   ("jettison-texture-streaming-" + std::to_string(::getpid()));
	WriteProbe(root);
	WriteText(root / "shaders" / "mesh.program.yaml", std::string{kProgram} + "streams: true\n");
	const std::string texture = "textures/debug/floor-grid/floor-grid-color.ktx2";
	WriteText(root / kMaterial, Material(texture));

	Vfs::FileSystem files;
	files.AddMount({"base", std::filesystem::path{JETTISON_COOKED_CONTENT_DIR}, false});
	files.AddMount({"probe", root, false});
	Jobs::IoWorker worker;
	Resource::ResourceManager manager{
	    files, worker, {.hotReload = false, .pollInterval = {}, .settleLoads = true}};
	PipelineCache pipelines{device.context, files};
	MaterialCache materials{device.context, files, manager, pipelines, kFramesInFlight};
	const ProbeLayouts layouts{device};
	layouts.Init(materials);

	// Its coordinates span the texture once in a unit.
	const auto model = Triangle();

	const auto handle = manager.Load<TextureResource>(texture);
	std::vector<glm::vec4> parameters;
	std::uint64_t frame = 0;
	for (int attempt = 0; attempt < 100 && !materials.Prefetch(kMaterial); ++attempt)
		manager.Update();
	REQUIRE(materials.Prefetch(kMaterial));
	const auto stream = [&]() -> const TextureStream &
	{
		const TextureResource *pTexture = manager.TryGet(handle);
		REQUIRE(pTexture != nullptr);
		REQUIRE(pTexture->pStream);
		return *pTexture->pStream;
	};

	// The 2048 texture is loaded from level 4, 128 a side, down.
	const std::vector<std::byte> bytes = files.Read(texture).value();
	const TextureData whole = DecodeKtx2(
	    bytes, device.context->HasBlockCompression() ? TranscodeTarget::Bc7 : TranscodeTarget::Rgba8,
	    texture);
	std::uint64_t coarsest = 0;
	for (std::size_t level = 4; level < whole.levels.size(); ++level)
		coarsest += whole.levels[level].size;
	CHECK(stream().first == 4);
	const std::uint64_t loaded = materials.TextureBytes();

	// Drawn at 16 pixels a unit it samples level 7 at its finest, which it has: nothing is read.
	REQUIRE(materials.Resolve(kMaterial, *model, 0.0, parameters, 16.0) != nullptr);
	materials.PlanTextures();
	CHECK_FALSE(materials.Streaming());

	// At 4096 it samples level 0: the frames that follow read and place every level.
	REQUIRE(materials.Resolve(kMaterial, *model, 0.0, parameters, 4096.0) != nullptr);
	materials.PlanTextures();
	CHECK(materials.Streaming());
	for (int attempt = 0; attempt < 100 && materials.Streaming(); ++attempt)
	{
		materials.BeginFrame(++frame, parameters);
		worker.WaitIdle();
		manager.Update();
	}
	CHECK_FALSE(materials.Streaming());
	CHECK(stream().first == 0);

	// The finer levels fade in, from the frame that first draws them, over the fade's half second: the
	// slot's word holds the level they are sampled no finer than above the element, from level 4 of the
	// new image to 0, then the element alone. The fade is not streaming.
	CHECK(stream().lodFrom == 4.0f);
	const auto slotWord = [&](double now)
	{
		materials.BeginFrame(++frame, parameters);
		materials.SetFadeClock(now, now, 0.5f);
		const MaterialCache::Binding *pBinding =
		    materials.Resolve(kMaterial, *model, now, parameters, 4096.0);
		REQUIRE(pBinding != nullptr);
		CHECK_FALSE(materials.Streaming());
		return std::bit_cast<std::uint32_t>(parameters.at(pBinding->parameterOffset).x);
	};
	const std::uint32_t element = stream().texture;
	CHECK(slotWord(1.0) == (element | (4u * 256u) << 16u));
	CHECK(slotWord(1.25) == (element | (2u * 256u) << 16u));
	CHECK(slotWord(1.375) == (element | (1u * 256u) << 16u));
	CHECK(slotWord(1.5) == element);
	CHECK(stream().lodFrom == 0.0f);
	CHECK(slotWord(2.0) == element);

	// Once the frames in flight are done with the coarse image, the textures hold the whole chain.
	for (std::uint32_t wait = 0; wait <= kFramesInFlight; ++wait)
		materials.BeginFrame(++frame, parameters);
	CHECK(materials.TextureBytes() == loaded - coarsest + whole.bytes.size());

	manager.Release(handle);
	std::filesystem::remove_all(root);
}


TEST_CASE(
    "MaterialCache: four textures held within a budget smaller than their whole, the nearest finest")
{
	const TestDevice device;
	if (!device.context)
	{
		MESSAGE("no Vulkan device, not run: " << device.why);
		return;
	}
	constexpr std::size_t kHeads = 4;
	StreamedHeads heads{device, kHeads};

	// Drawn at these pixels a unit, the heads want levels 0, 1, 2 and 3; the budget holds those and
	// no more, far less than the four whole.
	const std::array<double, kHeads> nearest{4096.0, 512.0, 256.0, 128.0};
	std::uint64_t budget = heads.fixedBytes;
	for (const double pixels : nearest)
		budget += ChainBytes(heads.whole, WantedTextureLevel(pixels, 2048, 2048, 12));
	REQUIRE(budget < heads.fixedBytes + kHeads * heads.whole.bytes.size());
	heads.materials.SetTextureBudget(budget);
	const auto draw = [&](const std::array<double, kHeads> &pixels)
	{
		for (int attempt = 0; attempt < 100 && heads.Draw(pixels); ++attempt)
			heads.Land();
		CHECK_FALSE(heads.materials.Streaming());
		heads.LetGo();
		CHECK(heads.materials.TextureBytes() <= budget);
	};

	// All four near: none has room for its finest, and each is given the same.
	draw({4096.0, 4096.0, 4096.0, 4096.0});
	for (std::size_t head = 0; head < kHeads; ++head)
		CHECK(heads.Stream(head).first == 1);

	// Spread out: the farther give up their finer levels, and the nearest takes its finest.
	draw(nearest);
	for (std::size_t head = 0; head < kHeads; ++head)
	{
		CAPTURE(head);
		CHECK(heads.Stream(head).first == WantedTextureLevel(nearest[head], 2048, 2048, 12));
	}
	CHECK(heads.Stream(0).first == 0);
	CHECK(heads.materials.TextureBytes() == budget);
}


TEST_CASE("MaterialCache: a texture grows into the room another's coarser read makes once it lands")
{
	const TestDevice device;
	if (!device.context)
	{
		MESSAGE("no Vulkan device, not run: " << device.why);
		return;
	}
	constexpr std::size_t kHeads = 2;
	StreamedHeads heads{device, kHeads};

	// Room for one head whole and the other at its coarsest.
	const std::uint64_t budget = heads.fixedBytes + ChainBytes(heads.whole, 0) +
	                             ChainBytes(heads.whole, StreamedHeads::kCoarsest);
	heads.materials.SetTextureBudget(budget);

	// Drawn until nothing streams; the finest level each head held on any frame.
	const auto draw = [&](const std::array<double, kHeads> &pixels)
	{
		std::array<std::uint32_t, kHeads> finest{~0u, ~0u};
		for (int attempt = 0; attempt < 100; ++attempt)
		{
			const bool streaming = heads.Draw(pixels);
			for (std::size_t head = 0; head < kHeads; ++head)
				finest[head] = std::min(finest[head], heads.Stream(head).first);
			if (!streaming)
				break;
			heads.Land();
		}
		CHECK_FALSE(heads.materials.Streaming());
		return finest;
	};
	draw({4096.0, 16.0});
	CHECK(heads.Stream(0).first == 0);
	CHECK(heads.Stream(1).first == StreamedHeads::kCoarsest);

	// The heads trade places, the first's file gone, so its coarser read fails and it keeps its levels:
	// the second, planned into the room that read would have made, waits for it to land, and never
	// grows past the budget beside the first's levels.
	std::filesystem::remove(heads.scratch.Directory() / StreamedHeads::TexturePath(0));
	const std::array<std::uint32_t, kHeads> finest = draw({16.0, 4096.0});
	CHECK(heads.Stream(0).failed);
	CHECK(heads.Stream(0).first == 0);
	CHECK(finest[1] == StreamedHeads::kCoarsest);
	CHECK(heads.Stream(1).first == StreamedHeads::kCoarsest);
	heads.LetGo();
	CHECK(heads.materials.TextureBytes() == budget);
}


TEST_CASE("MaterialCache: finer levels read as another texture loads are let go once it leaves no room")
{
	const TestDevice device;
	if (!device.context)
	{
		MESSAGE("no Vulkan device, not run: " << device.why);
		return;
	}
	constexpr std::size_t kHeads = 2;
	constexpr std::uint32_t kCoarsest = StreamedHeads::kCoarsest;
	const std::array<double, 1> near{4096.0};
	StreamedHeads heads{device, kHeads};
	const std::string newcomer = "textures/newcomer.ktx2";
	heads.CopyGrid(newcomer);

	// Room for one head whole and the other at its coarsest, and no more.
	const std::uint64_t budget =
	    heads.fixedBytes + ChainBytes(heads.whole, 0) + ChainBytes(heads.whole, kCoarsest);
	heads.materials.SetTextureBudget(budget);

	// The first head's whole chain is read, fitting when asked for; the newcomer's coarsest levels
	// land before it does, as a new texture's always may, and leave it no room.
	heads.Draw(near);
	heads.BeginFrame();
	REQUIRE(heads.Stream(0).reading);
	REQUIRE(heads.Stream(0).planned == 0);
	const auto late = heads.manager.Load<TextureResource>(newcomer);
	heads.Land();
	REQUIRE(heads.manager.TryGet(late) != nullptr);
	CHECK(heads.materials.TextureBytes() == heads.fixedBytes + 3 * ChainBytes(heads.whole, kCoarsest));
	heads.BeginFrame();
	CHECK(heads.Stream(0).first == kCoarsest);
	heads.LetGo();
	CHECK(heads.materials.TextureBytes() <= budget);

	// Drawn on, the head is planned again into the room the newcomer leaves, and what the textures
	// hold once the frames in flight let the replaced images go is within the budget.
	for (int attempt = 0; attempt < 100 && heads.Draw(near); ++attempt)
		heads.Land();
	CHECK_FALSE(heads.materials.Streaming());
	heads.LetGo();
	CHECK(heads.Stream(0).first > 0);
	CHECK(heads.Stream(0).first < kCoarsest);
	CHECK(heads.materials.TextureBytes() <= budget);
	heads.manager.Release(late);
}


TEST_CASE("MaterialCache: a texture gone or replaced before its copy is recorded is not copied into")
{
	const TestDevice device;
	if (!device.context)
	{
		MESSAGE("no Vulkan device, not run: " << device.why);
		return;
	}
	StreamedHeads heads{device, 1};

	// What the frame's commands copy into, run, so that the validation layer sees an image that is
	// gone.
	const auto record = [&]
	{
		copiedImages.clear();
		Owned<VkCommandBuffer> commands = device.context->BeginSingleTimeCommands();
		heads.materials.RecordUploads(commands);
		device.context->EndSingleTimeCommands(std::move(commands));
		return std::exchange(copiedImages, {});
	};
	const auto current = [&] { return std::vector<VkImage>{heads.Stream(0).image.handle}; };
	const auto reload = [&]
	{
		const VkImage before = heads.Stream(0).image.handle;
		heads.manager.ReloadAll();
		heads.Land();
		REQUIRE(heads.Stream(0).image.handle != before);
	};
	record();
	CHECK(record().empty());

	SUBCASE("reloaded, and reloaded again")
	{
		reload();
		reload();
		heads.LetGo();
		CHECK(record() == current());
	}
	SUBCASE("reloaded, and given finer levels")
	{
		reload();
		const std::array<double, 1> near{4096.0};
		for (int attempt = 0; attempt < 100 && heads.Draw(near); ++attempt)
			heads.Land();
		REQUIRE(heads.Stream(0).first == 0);
		heads.LetGo();
		CHECK(record() == current());
	}
	SUBCASE("let go")
	{
		heads.CopyGrid("textures/newcomer.ktx2");
		const auto late = heads.manager.Load<TextureResource>("textures/newcomer.ktx2");
		heads.Land();
		REQUIRE(heads.manager.TryGet(late) != nullptr);
		heads.manager.Release(late);
		heads.LetGo();
		CHECK(record().empty());
	}
	SUBCASE("refused an element of a full table")
	{
		CHECK_THROWS(
		    [&]
		    {
			    for (;;)
				    heads.materials.PlaceImage(heads.Stream(0).view, 0, "filler");
		    }());
		heads.CopyGrid("textures/newcomer.ktx2");
		const auto late = heads.manager.Load<TextureResource>("textures/newcomer.ktx2");
		heads.Land();
		CHECK(heads.manager.StatusOf(late) == Resource::Status::Failed);
		heads.manager.Release(late);
		CHECK(record().empty());
	}
}


TEST_CASE("MaterialCache: a texture cooked again takes no finer level of its new file until it reloads")
{
	const TestDevice device;
	if (!device.context)
	{
		MESSAGE("no Vulkan device, not run: " << device.why);
		return;
	}
	const std::array<double, 1> near{4096.0};
	StreamedHeads heads{device, 1};
	const auto draw = [&]
	{
		for (int attempt = 0; attempt < 100 && heads.Draw(near); ++attempt)
			heads.Land();
		CHECK_FALSE(heads.materials.Streaming());
	};

	// Another file in its place, laid out alike: its levels would decode by the first one's header.
	heads.CopyGrid("textures/cooked-again.ktx2");
	std::filesystem::rename(
	    heads.scratch.Directory() / "textures/cooked-again.ktx2",
	    heads.scratch.Directory() / StreamedHeads::TexturePath(0));
	draw();
	CHECK(heads.Stream(0).failed);
	CHECK(heads.Stream(0).first == StreamedHeads::kCoarsest);

	heads.manager.ReloadAll();
	for (int attempt = 0; attempt < 100 && heads.Stream(0).failed; ++attempt)
		heads.Land();
	draw();
	CHECK(heads.Stream(0).first == 0);
}


TEST_CASE("MaterialCache: a masked material is mesh's, and wants its levels for a cascade's draw")
{
	const TestDevice device;
	if (!device.context)
	{
		MESSAGE("no Vulkan device, not run: " << device.why);
		return;
	}
	const std::filesystem::path root = std::filesystem::temp_directory_path() /
	                                   ("jettison-texture-cast-" + std::to_string(::getpid()));
	WriteProbe(root);

	// A masked mesh, its alphaTest variant masked and another refractive; and a program of another name
	// masked, its stages the debug lines'.
	const std::string layout = MaskedLayout();
	const std::filesystem::path shaders = root / "shaders";
	WriteMaskedMesh(
	    root, "version: 1\n" + layout +
	              "variants:\n  - name: alphaTest\n    parameters: [alphaTest]\n    blend: Masked\n"
	              "  - name: refracts\n    parameters: [unused1]\n    blend: Refractive\n");
	WriteText(shaders / "cards.program.yaml", "version: 1\nblend: Masked\n" + layout);
	const std::filesystem::path engineShaders =
	    std::filesystem::path{JETTISON_ENGINE_ASSET_DIR} / "shaders";
	for (const char *stage : {"vert", "frag"})
		std::filesystem::copy_file(
		    engineShaders / (std::string{"debug_line."} + stage + ".spv"),
		    shaders / (std::string{"cards."} + stage + ".spv"));

	// Copies of the 2048 floor grid: the opaque material's, and the masked one's base colour and
	// normal map.
	const std::filesystem::path grid = std::filesystem::path{JETTISON_COOKED_CONTENT_DIR} /
	                                   "textures/debug/floor-grid/floor-grid-color.ktx2";
	for (const char *name : {"opaque", "masked", "masked-normal"})
	{
		const std::string texture = std::string{"textures/"} + name + ".ktx2";
		std::filesystem::create_directories((root / texture).parent_path());
		std::filesystem::copy_file(grid, root / texture);
	}
	const std::string opaque = "materials/opaque.material.yaml";
	const std::string masked = "materials/masked.material.yaml";
	const std::string refractive = "materials/refractive.material.yaml";
	const std::string cards = "materials/cards.material.yaml";
	WriteText(root / opaque, Material("textures/opaque.ktx2"));
	const std::string cutOut = "parameters:\n  - name: alphaTest\n    value: [0.5, 0, 0, 0]\n";
	const std::string texture = "textures:\n  - slot: baseColor\n    path: textures/masked.ktx2\n"
	                            "  - slot: normal\n    path: textures/masked-normal.ktx2\n";
	WriteText(root / masked, "version: 1\nprogram: mesh\n" + cutOut + texture);
	WriteText(
	    root / refractive,
	    "version: 1\nprogram: mesh\n" + cutOut + "  - name: unused1\n    value: [1, 0, 0, 0]\n");
	WriteText(root / cards, "version: 1\nprogram: cards\n" + cutOut);

	Vfs::FileSystem files;
	files.AddMount({"base", std::filesystem::path{JETTISON_COOKED_CONTENT_DIR}, false});
	files.AddMount({"probe", root, false});
	Jobs::IoWorker worker;
	Resource::ResourceManager manager{
	    files, worker, {.hotReload = false, .pollInterval = {}, .settleLoads = true}};
	PipelineCache pipelines{device.context, files};
	MaterialCache materials{device.context, files, manager, pipelines, kFramesInFlight};
	const ProbeLayouts layouts{device};
	layouts.Init(materials);

	const auto model = Triangle();
	const auto settled = [&]
	{
		return materials.Prefetch(opaque) && materials.Prefetch(masked) &&
		       materials.Prefetch(refractive) && materials.Prefetch(cards);
	};
	for (int attempt = 0; attempt < 100 && !settled(); ++attempt)
		manager.Update();
	REQUIRE(settled());

	// Masked, mesh's material is cut out in the depth prepass and the cascades by their own programs,
	// which compute its fragment stage's coverage; masked and refractive, it is drawn in the refractive
	// pass alone, and neither has it. A masked program of another name is refused: no other fragment
	// stage is held to their coverage.
	std::vector<glm::vec4> parameters;
	const MaterialCache::Binding *pMasked = materials.Resolve(masked, *model, 0.0, parameters, 1.0);
	REQUIRE(pMasked != nullptr);
	CHECK_FALSE(pMasked->transparent);
	CHECK(VkPipeline{pMasked->prepassPipeline} != VK_NULL_HANDLE);
	CHECK(VkPipeline{pMasked->shadowPipeline} != VK_NULL_HANDLE);
	const MaterialCache::Binding *pRefractive =
	    materials.Resolve(refractive, *model, 0.0, parameters, 1.0);
	REQUIRE(pRefractive != nullptr);
	CHECK(pRefractive->transparent);
	CHECK(VkPipeline{pRefractive->prepassPipeline} == VK_NULL_HANDLE);
	CHECK(VkPipeline{pRefractive->shadowPipeline} == VK_NULL_HANDLE);
	CHECK(materials.Resolve(cards, *model, 0.0, parameters, 1.0) == nullptr);
	materials.BeginFrame(1, parameters);

	// A budget that holds the masked one's base colour whole beside the others' coarsest levels.
	const std::vector<std::byte> bytes = files.Read("textures/masked.ktx2").value();
	const TextureData whole = DecodeKtx2(
	    bytes, device.context->HasBlockCompression() ? TranscodeTarget::Bc7 : TranscodeTarget::Rgba8,
	    "masked");
	constexpr std::uint32_t kCoarsest = 4;
	REQUIRE(materials.TextureBytes() > 3 * ChainBytes(whole, kCoarsest));
	materials.SetTextureBudget(
	    materials.TextureBytes() - ChainBytes(whole, kCoarsest) + ChainBytes(whole, 0));

	// Out of the view, near: the opaque one's draw samples nothing, and wants nothing; the masked
	// one's shadow samples its base colour as near, and wants its finer levels: all of them, and none
	// of the normal map's, which the shadow does not sample.
	REQUIRE(materials.Resolve(opaque, *model, 0.0, parameters, 0.0, 4096.0) != nullptr);
	materials.PlanTextures();
	CHECK_FALSE(materials.Streaming());
	REQUIRE(materials.Resolve(masked, *model, 0.0, parameters, 0.0, 4096.0) != nullptr);
	materials.PlanTextures();
	CHECK(materials.Streaming());

	for (std::uint64_t frame = 2; frame <= 100; ++frame)
	{
		materials.BeginFrame(frame, parameters);
		REQUIRE(materials.Resolve(masked, *model, 0.0, parameters, 0.0, 4096.0) != nullptr);
		materials.PlanTextures();
		if (!materials.Streaming())
			break;
		worker.WaitIdle();
		manager.Update();
	}
	CHECK_FALSE(materials.Streaming());
	const auto first = [&](const std::string &path)
	{
		const auto handle = manager.Load<TextureResource>(path);
		const TextureResource *pTexture = manager.TryGet(handle);
		REQUIRE(pTexture != nullptr);
		REQUIRE(pTexture->pStream);
		const std::uint32_t level = pTexture->pStream->first;
		manager.Release(handle);
		return level;
	};
	CHECK(first("textures/masked.ktx2") == 0);
	CHECK(first("textures/masked-normal.ktx2") == kCoarsest);
	std::filesystem::remove_all(root);
}


TEST_CASE(
    "MaterialCache: a masked program is paired with the masked depth programs as one mount's build")
{
	const TestDevice device;
	if (!device.context)
	{
		MESSAGE("no Vulkan device, not run: " << device.why);
		return;
	}
	const std::filesystem::path root = std::filesystem::temp_directory_path() /
	                                   ("jettison-masked-pairing-" + std::to_string(::getpid()));
	std::filesystem::remove_all(root);
	const std::filesystem::path engine = root / "engine";
	const std::filesystem::path mod = root / "mod";
	const std::string variant = "  - name: alphaTest\n    parameters: [alphaTest]\n    blend: Masked\n";
	WriteMaskedMesh(engine, "version: 1\n" + MaskedLayout() + "variants:\n" + variant);
	std::filesystem::create_directories(mod / "shaders");
	const std::string masked = "materials/masked.material.yaml";
	WriteText(
	    engine / masked,
	    "version: 1\nprogram: mesh\nparameters:\n  - name: alphaTest\n    value: [0.5, 0, 0, 0]\n");

	Vfs::FileSystem files;
	files.AddMount({"base", std::filesystem::path{JETTISON_COOKED_CONTENT_DIR}, false});
	files.AddMount({"engine", engine, false});
	files.AddMount({"mod", mod, false});
	Jobs::IoWorker worker;
	Resource::ResourceManager manager{
	    files, worker, {.hotReload = false, .pollInterval = {}, .settleLoads = true}};
	PipelineCache pipelines{device.context, files};
	MaterialCache materials{device.context, files, manager, pipelines, kFramesInFlight};
	const ProbeLayouts layouts{device};
	layouts.Init(materials);
	const auto model = Triangle();
	for (int attempt = 0; attempt < 100 && !materials.Prefetch(masked); ++attempt)
		manager.Update();
	REQUIRE(materials.Prefetch(masked));

	// Whether the masked material is drawn in the depth prepass and the cascades by the masked depth
	// programs; when not, it is opaque, drawn whole in every pass.
	std::vector<glm::vec4> parameters;
	const auto paired = [&]
	{
		const MaterialCache::Binding *pBinding =
		    materials.Resolve(masked, *model, 0.0, parameters, 1.0);
		REQUIRE(pBinding != nullptr);
		CHECK_FALSE(pBinding->transparent);
		const bool prepass = VkPipeline{pBinding->prepassPipeline} != VK_NULL_HANDLE;
		CHECK(prepass == (VkPipeline{pBinding->shadowPipeline} != VK_NULL_HANDLE));
		return prepass;
	};

	// A file put in place or taken away makes the program again once it has settled.
	const auto reload = [&]
	{
		std::size_t reloaded = 0;
		for (int poll = 0; poll < 3 && reloaded == 0; ++poll)
			reloaded = materials.ReloadChangedPrograms();
		return reloaded;
	};
	CHECK(paired());

	// A mount over it with mesh's fragment stage alone, the same SPIR-V, or its descriptor alone, the
	// same text, is not paired with the depth programs beneath, and is again once it is gone.
	for (const char *name : {"mesh.frag.spv", "mesh.program.yaml"})
	{
		CAPTURE(name);
		std::filesystem::copy_file(engine / "shaders" / name, mod / "shaders" / name);
		REQUIRE(reload() == 1);
		CHECK_FALSE(paired());
		std::filesystem::remove(mod / "shaders" / name);
		REQUIRE(reload() == 1);
		CHECK(paired());
	}

	// In the one mount, the debug lines' fragment stage, which tests no bit, is not paired; nor is
	// the masked probe's where the descriptor masks another bit than the one it tests.
	const std::filesystem::path fragment = engine / "shaders" / "mesh.frag.spv";
	const std::filesystem::path probe = root / "probe.frag.spv";
	std::filesystem::copy_file(fragment, probe);
	std::filesystem::copy_file(
	    std::filesystem::path{JETTISON_ENGINE_ASSET_DIR} / "shaders" / "debug_line.frag.spv", fragment,
	    std::filesystem::copy_options::overwrite_existing);
	REQUIRE(reload() == 1);
	CHECK_FALSE(paired());
	std::filesystem::copy_file(probe, fragment, std::filesystem::copy_options::overwrite_existing);
	REQUIRE(reload() == 1);
	CHECK(paired());
	WriteText(
	    engine / "shaders" / "mesh.program.yaml",
	    "version: 1\n" + MaskedLayout() + "variants:\n  - name: other\n    parameters: [unused1]\n" +
	        variant);
	REQUIRE(reload() == 1);
	CHECK_FALSE(paired());
	std::filesystem::remove_all(root);
}


TEST_CASE("MaterialCache: a program's descriptor is read again, and its materials resolve again")
{
	const TestDevice device;
	if (!device.context)
	{
		MESSAGE("no Vulkan device, not run: " << device.why);
		return;
	}
	const std::filesystem::path root = std::filesystem::temp_directory_path() /
	                                   ("jettison-program-reload-" + std::to_string(::getpid()));
	WriteProbe(root);
	const std::filesystem::path program = root / "shaders" / "mesh.program.yaml";
	WriteText(root / kMaterial, Material("textures/debug/floor-grid/floor-grid-color.ktx2", "1"));

	Vfs::FileSystem files;
	files.AddMount({"base", std::filesystem::path{JETTISON_COOKED_CONTENT_DIR}, false});
	files.AddMount({"probe", root, false});
	Jobs::IoWorker worker;
	Resource::ResourceManager manager{
	    files, worker, {.hotReload = false, .pollInterval = {}, .settleLoads = true}};
	PipelineCache pipelines{device.context, files};
	MaterialCache materials{device.context, files, manager, pipelines, kFramesInFlight};
	const ProbeLayouts layouts{device};
	layouts.Init(materials);

	// A model with no sets, which the material's texture reads none of.
	const Model model;
	std::vector<glm::vec4> parameters;
	std::uint64_t frame = 0;
	const auto drawn = [&]
	{
		for (int attempt = 0; attempt < 100; ++attempt)
		{
			materials.BeginFrame(++frame, parameters);
			manager.Update();
			if (materials.Prefetch(kMaterial))
				break;
		}
		return materials.Resolve(kMaterial, model, 0.0, parameters, 0.0) != nullptr;
	};

	// A change is read once it has settled, which is the second look.
	const auto reload = [&](const std::string &text)
	{
		WriteText(program, text);
		const std::size_t first = materials.ReloadChangedPrograms();
		CHECK(first == 0);
		return first + materials.ReloadChangedPrograms();
	};
	REQUIRE(drawn());

	// A descriptor that is refused changes nothing.
	CHECK(reload("parameters: [") == 0);
	CHECK(drawn());

	// One without the variant the material takes: it cannot be drawn, and falls back.
	CHECK(reload("version: 1\ntextures:\n  - name: baseColor\n    fallback: White\n") == 1);
	CHECK_FALSE(drawn());

	// And one with it again draws it.
	CHECK(reload(kProgram) == 1);
	CHECK(drawn());

	std::filesystem::remove_all(root);
}


TEST_CASE("MaterialCache: a material whose program could not be made resolves once it is repaired")
{
	const TestDevice device;
	if (!device.context)
	{
		MESSAGE("no Vulkan device, not run: " << device.why);
		return;
	}
	const Jettison::Test::Scratch scratch{"program-repair"};
	const std::filesystem::path &root = scratch.Directory();
	WriteProbe(root);
	const std::filesystem::path shaders = root / "shaders";

	// Two programs of the probe's stages, each with a material: the first without its fragment stage,
	// the second with its descriptor refused.
	const auto program = [&](const std::string &name, const std::string &descriptor)
	{
		WriteText(shaders / (name + ".program.yaml"), descriptor);
		for (const char *stage : {"vert", "frag"})
			std::filesystem::copy_file(
			    shaders / (std::string{"mesh."} + stage + ".spv"),
			    shaders / (name + "." + stage + ".spv"));
		WriteText(
		    root / ("materials/" + name + ".material.yaml"), "version: 1\nprogram: " + name + "\n");
		return "materials/" + name + ".material.yaml";
	};
	const std::string first = program("first", kProgram);
	const std::string second = program("second", "parameters: [");
	const std::filesystem::path fragment = shaders / "first.frag.spv";
	std::filesystem::rename(fragment, root / "kept.frag.spv");

	Vfs::FileSystem files;
	files.AddMount({"base", std::filesystem::path{JETTISON_COOKED_CONTENT_DIR}, false});
	files.AddMount({"probe", root, false});
	Jobs::IoWorker worker;
	Resource::ResourceManager manager{
	    files, worker, {.hotReload = false, .pollInterval = {}, .settleLoads = true}};
	PipelineCache pipelines{device.context, files};
	MaterialCache materials{device.context, files, manager, pipelines, kFramesInFlight};
	const ProbeLayouts layouts{device};
	layouts.Init(materials);

	const Model model;
	std::vector<glm::vec4> parameters;
	std::uint64_t frame = 0;
	const auto drawn = [&](const std::string &material)
	{
		for (int attempt = 0; attempt < 100; ++attempt)
		{
			materials.BeginFrame(++frame, parameters);
			manager.Update();
			if (materials.Prefetch(material))
				break;
		}
		return materials.Resolve(material, model, 0.0, parameters, 0.0) != nullptr;
	};

	// The renderer's reload, polled until a change has settled.
	const auto reload = [&]
	{
		std::size_t reloaded = 0;
		for (int poll = 0; poll < 3 && reloaded == 0; ++poll)
		{
			const std::vector<std::string> rebuilt = pipelines.ReloadChanged();
			reloaded = rebuilt.size() + materials.ReloadChangedPrograms(rebuilt);
		}
		return reloaded;
	};
	CHECK_FALSE(drawn(first));
	CHECK_FALSE(drawn(second));

	// The stage put back, which no pipeline was built from, and the descriptor corrected, which no
	// program was made from: each material is drawn, with neither material changed.
	Core::SetLogLevel("resource", Core::Severity::Debug);
	const Test::LogCapture said{"resource", Core::Severity::Debug};
	const auto count = [&](const std::string &line)
	{ return std::ranges::count(said.Messages(), line); };
	std::filesystem::rename(root / "kept.frag.spv", fragment);
	CHECK(reload() > 0);
	CHECK(count("'shaders/first.frag.spv' reloaded") == 1);
	CHECK(drawn(first));
	WriteText(shaders / "second.program.yaml", kProgram);
	CHECK(reload() > 0);
	CHECK(count("'shaders/second.program.yaml' reloaded") == 1);
	CHECK(drawn(second));
	Core::ResetLogLevel("resource");
}


TEST_CASE("MaterialCache: a material edited as it runs has the programs and the bake it is due now")
{
	const TestDevice device;
	if (!device.context)
	{
		MESSAGE("no Vulkan device, not run: " << device.why);
		return;
	}

	// The engine's own mesh descriptor, its stages the probes', the ray variant's the same.
	const Test::Scratch scratch{"material-live-edit"};
	const std::filesystem::path &root = scratch.Directory();
	WriteProbe(root);
	WriteMaskedMesh(
	    root, Core::ReadTextFile(
	              std::filesystem::path{JETTISON_ENGINE_ASSET_DIR} / "shaders" / "mesh.program.yaml"));
	for (const char *stage : {".vert.spv", ".frag.spv"})
		std::filesystem::copy_file(
		    root / "shaders" / (std::string{"mesh"} + stage),
		    root / "shaders" / (std::string{"mesh_rays"} + stage));
	const std::filesystem::path grid = std::filesystem::path{JETTISON_COOKED_CONTENT_DIR} /
	                                   "textures/debug/floor-grid/floor-grid-color.ktx2";
	const std::filesystem::path texture = root / "textures" / "cut.ktx2";
	std::filesystem::create_directories(texture.parent_path());
	std::filesystem::copy_file(grid, texture);
	const auto text = [](const std::string &roughness, const std::string &cutoff)
	{
		return "version: 1\nprogram: mesh\nparameters:\n  - {name: metallicRoughness, value: [0, " +
		       roughness + ", 0, 0]}\n  - {name: alphaTest, value: [" + cutoff +
		       ", 0, 0, 0]}\ntextures:\n  - {slot: baseColor, path: textures/cut.ktx2}\n";
	};
	WriteText(root / kMaterial, text("0.5", "0.5"));
	Vfs::FileSystem files;
	files.AddMount({"base", std::filesystem::path{JETTISON_COOKED_CONTENT_DIR}, false});
	files.AddMount({"probe", root, false});
	Jobs::IoWorker worker;
	Resource::ResourceManager manager{
	    files, worker, {.hotReload = false, .pollInterval = {}, .settleLoads = true}};
	PipelineCache pipelines{device.context, files};
	MaterialCache materials{device.context, files, manager, pipelines, kFramesInFlight};
	const ProbeLayouts layouts{device};
	layouts.Init(materials);
	const auto model = Triangle();
	std::vector<glm::vec4> parameters;
	std::uint64_t frame = 0;
	const auto drawn = [&]
	{
		for (int attempt = 0; attempt < 100; ++attempt)
		{
			materials.BeginFrame(++frame, parameters);
			worker.WaitIdle();
			manager.Update();
			if (attempt > 2 && materials.Prefetch(kMaterial))
				break;
		}
		const MaterialCache::Binding *pBinding =
		    materials.Resolve(kMaterial, *model, 0.0, parameters, 0.0);
		REQUIRE(pBinding != nullptr);
		return *pBinding;
	};
	const auto edited = [&](const std::string &roughness, const std::string &cutoff)
	{
		WriteText(root / kMaterial, text(roughness, cutoff));
		const auto handle = manager.Load<Geometry::MaterialDefinition>(kMaterial);
		manager.ReloadAll();
		const MaterialCache::Binding binding = drawn();
		manager.Release(handle);
		return binding;
	};
	const MaterialCache::Binding rough = drawn();
	constexpr std::size_t kProbeMount = 1;
	const auto cutOut = [&](glm::vec2 test)
	{ return CutOutIn(Geometry::HashOf({"textures/cut.ktx2", "", 1.0f, test}), kProbeMount); };
	CHECK(rough.cutOut == cutOut({0.5f, 0.0f}));

	// Smooth enough to mirror, its ray program is the one that does, whichever way it is crossed; and
	// every texture loaded again is no longer the one a bake is of.
	const MaterialCache::Binding smooth = edited("0.1", "0.5");
	CHECK(VkPipeline{smooth.pipeline} == VkPipeline{rough.pipeline});
	CHECK(VkPipeline{smooth.rayPipeline} != VkPipeline{rough.rayPipeline});
	CHECK(smooth.cutOut == 0);
	CHECK(VkPipeline{edited("0.5", "0.5").rayPipeline} == VkPipeline{rough.rayPipeline});
}


TEST_CASE("ModelCache: models binding a library material are drawn once its texture is in, or failed")
{
	const TestDevice device;
	if (!device.context)
	{
		MESSAGE("no Vulkan device, not run: " << device.why);
		return;
	}
	const std::filesystem::path root = std::filesystem::temp_directory_path() /
	                                   ("jettison-model-materials-" + std::to_string(::getpid()));
	WriteProbe(root);
	const ProbeLayouts layouts{device};

	// Two model files binding one library material, the cooked material ball and a copy of it, the
	// material the probe program's in the test's mount, which shadows the content's.
	constexpr const char *kLibrary = "materials/debug/lobe-plain.material.yaml";
	const std::filesystem::path content{JETTISON_COOKED_CONTENT_DIR};
	std::filesystem::create_directories(root / "models/probe");
	std::filesystem::copy_file(
	    content / "models/props/material-ball.glb", root / "models/probe/ball-copy.glb");
	std::array<Scene::MeshComponent, 2> meshes;
	meshes[0].model = "models/props/material-ball.glb";
	meshes[1].model = "models/probe/ball-copy.glb";
	const std::array<const Scene::MeshComponent *, 2> drawn{&meshes[0], &meshes[1]};

	for (const bool textureIn : {true, false})
	{
		CAPTURE(textureIn);
		WriteText(
		    root / kLibrary, Material(
		                         textureIn ? "textures/debug/floor-grid/floor-grid-color.ktx2"
		                                   : "textures/probe/none.ktx2"));
		Vfs::FileSystem files;
		files.AddMount({"base", content, false});
		files.AddMount({"probe", root, false});
		Jobs::IoWorker worker;
		Resource::ResourceManager manager{
		    files, worker, {.hotReload = false, .pollInterval = {}, .settleLoads = true}};
		Animation::RegisterRigLoader(manager);
		PipelineCache pipelines{device.context, files};
		MaterialCache materials{device.context, files, manager, pipelines, kFramesInFlight};
		materials.RegisterLoaders();
		layouts.Init(materials);
		ModelCache cache{device.context, files, manager, materials, kFramesInFlight};
		cache.Init(false);
		Jobs::WorkerPool workers{2};

		// Each update settles what the last asked for: the models, then the material, then its
		// texture. Both are held while anything they wait on loads, the texture last, then drawn
		// together.
		std::array<const ModelSet *, 2> sets{};
		bool heldLoading = false;
		bool shown = false;
		for (std::uint64_t frame = 1; frame <= 100 && !shown; ++frame)
		{
			device.context->Finish();
			cache.BeginFrame(frame, static_cast<std::uint32_t>(frame % kFramesInFlight));
			manager.Update();
			cache.ResolveAll(drawn, sets, workers);
			CHECK((sets[0] == nullptr) == (sets[1] == nullptr));
			shown = sets[0] != nullptr;
			if (shown)
			{
				CHECK(heldLoading);
				CHECK(manager.Loading() == 0);
			}
			else
				heldLoading = manager.Loading() > 0;
		}
		CHECK(shown);

		// A scene showing them again waits for what has changed since: the material now binds
		// another texture, which the prefetch waits on though the models were drawn before.
		if (textureIn)
		{
			WriteText(
			    root / kLibrary,
			    Material("textures/planets/habitable-earthlike-a/habitable-earthlike-a-color.ktx2"));
			manager.CheckForChanges();
			bool waited = false;
			bool ready = false;
			for (int update = 0; update < 100 && !ready; ++update)
			{
				manager.Update();
				ready = cache.Prefetch(meshes[0]);
				waited = waited || !ready;
			}
			CHECK(waited);
			CHECK(ready);
		}
	}
	std::filesystem::remove_all(root);
}


TEST_CASE("MaterialCache: a model whose embedded base colour is refused loads, and draws it white")
{
	const TestDevice device;
	if (!device.context)
	{
		MESSAGE("no Vulkan device, not run: " << device.why);
		return;
	}

	// The test content's arm, its embedded PNG's header saying 8192 a side, past the decoder's limit.
	const Test::Scratch scratch{"embedded-base-colour"};
	WriteProbe(scratch.Directory());
	std::vector<std::byte> arm =
	    Core::ReadFile(std::filesystem::path{JETTISON_TEST_CONTENT_DIR} / "models/arm.glb");
	constexpr std::array<std::uint8_t, 8> kPngSignature{0x89, 'P', 'N', 'G', '\r', '\n', 0x1a, '\n'};
	const auto png = std::ranges::search(
	    arm, kPngSignature, {}, {}, [](std::uint8_t value) { return std::byte{value}; });
	REQUIRE_FALSE(png.empty());
	const auto width = static_cast<std::size_t>(png.begin() - arm.begin()) + 16;
	for (std::size_t byte = 0; byte < 4; ++byte)
		arm[width + byte] = std::byte{byte == 2 ? std::uint8_t{0x20} : std::uint8_t{0}};
	scratch.Put("models/oversized.glb", arm);

	Vfs::FileSystem files;
	files.AddMount({"base", std::filesystem::path{JETTISON_COOKED_CONTENT_DIR}, false});
	files.AddMount({"probe", scratch.Directory(), false});
	Jobs::IoWorker worker;
	Resource::ResourceManager manager{
	    files, worker, {.hotReload = false, .pollInterval = {}, .settleLoads = true}};
	Animation::RegisterRigLoader(manager);
	PipelineCache pipelines{device.context, files};
	MaterialCache materials{device.context, files, manager, pipelines, kFramesInFlight};
	const ProbeLayouts layouts{device};
	layouts.Init(materials);
	ModelCache cache{device.context, files, manager, materials, kFramesInFlight};
	cache.Init(false);

	const Test::LogCapture log{"render", Core::Severity::Warning};
	Scene::MeshComponent mesh;
	mesh.model = "models/oversized.glb";
	const ModelSet *pSet = nullptr;
	for (std::uint64_t frame = 1; frame < 100 && pSet == nullptr; ++frame)
	{
		device.context->Finish();
		cache.BeginFrame(frame, static_cast<std::uint32_t>(frame % kFramesInFlight));
		manager.Update();
		pSet = cache.Resolve(mesh);
	}
	REQUIRE(pSet != nullptr);
	REQUIRE_FALSE(pSet->meshes.empty());
	CHECK(log.Contains("model 'models/oversized.glb' primitive 0 draws white"));

	// Its first frame places its material with the white fallback, and does not throw.
	std::vector<glm::vec4> parameters;
	materials.BeginFrame(1, parameters);
	CHECK_NOTHROW(materials.EnsureModel(*pSet->meshes.front(), 0.0, parameters, 0.0));
}


TEST_CASE(
    "MaterialCache: a model shows a screen through the one material it has, and not through several")
{
	const TestDevice device;
	if (!device.context)
	{
		MESSAGE("no Vulkan device, not run: " << device.why);
		return;
	}
	const Test::Scratch scratch{"screen-material"};
	const std::filesystem::path root = scratch.Path("mount");
	WriteProbe(root);
	WriteText(
	    root / "shaders" / "mesh.program.yaml",
	    "version: 1\nparameters:\n  - {name: tint, default: [1, 1, 1, 1]}\n"
	    "  - {name: emissive, default: [1, 1, 1, 8000]}\n"
	    "textures:\n  - {name: baseColor, fallback: White}\n  - {name: emissive, fallback: White}\n");
	const std::string body = "version: 1\nprogram: mesh\n";
	WriteText(root / "materials/plain.material.yaml", body);
	WriteText(
	    root / "materials/display.material.yaml",
	    body + "textures:\n  - {slot: emissive, screen: face}\n");

	Vfs::FileSystem files;
	files.AddMount({"probe", root, false});
	Jobs::IoWorker worker;
	Resource::ResourceManager manager{
	    files, worker, {.hotReload = false, .pollInterval = {}, .settleLoads = true}};
	PipelineCache pipelines{device.context, files};
	MaterialCache materials{device.context, files, manager, pipelines, kFramesInFlight};
	const ProbeLayouts layouts{device};
	layouts.Init(materials);

	Model one;
	one.m_primitives.resize(1);
	one.m_primitives[0].material = "materials/display.material.yaml";
	one.m_lods.resize(1);
	one.m_lods[0].primitiveCount = 1;
	Model two;
	two.m_primitives.resize(2);
	two.m_primitives[0].material = "materials/plain.material.yaml";
	two.m_primitives[1].material = one.m_primitives[0].material;
	two.m_lods.resize(1);
	two.m_lods[0].primitiveCount = 2;

	constexpr std::uint32_t kElement = 40;
	const std::array<ShownScreen, 1> shown{{{"face", kElement, 0.5f}}};
	std::vector<glm::vec4> parameters;
	std::uint64_t frame = 0;
	const auto begin = [&]
	{
		worker.WaitIdle();
		manager.Update();
		materials.BeginFrame(++frame, parameters);
	};
	for (int pass = 0; pass < 3; ++pass)
	{
		begin();
		materials.ResolveScreen(nullptr, one, shown, 0.0, parameters, 1.0);
		materials.EnsureModel(two, 0.0, parameters, 1.0);
	}

	// Each draw has a block of its own, at its own brightness, and the shared one is left as it is.
	begin();
	const std::string &name = one.m_primitives[0].material;
	const MaterialCache::Binding *pShared = materials.Resolve(name, one, 0.0, parameters, 1.0);
	REQUIRE(pShared != nullptr);
	const MaterialCache::Binding *pOwn =
	    materials.ResolveScreen(nullptr, one, shown, 0.0, parameters, 1.0);
	REQUIRE(pOwn != nullptr);
	CHECK(pOwn->parameterOffset != pShared->parameterOffset);
	CHECK(pOwn->screen == kElement);
	CHECK(pShared->screen == kNoTexture);
	CHECK(parameters.back().a == 4000.0f);
	const std::size_t blockVectors = pOwn->parameterOffset - pShared->parameterOffset;
	CHECK(parameters[parameters.size() - 1 - blockVectors].a == 8000.0f);
	CHECK(materials.ResolveScreen(&name, two, shown, 0.0, parameters, 1.0) != pOwn);

	// A place the draw does not show, and a material that names none, have no block of their own.
	const std::array<ShownScreen, 1> other{{{"back", kElement, 1.0f}}};
	CHECK(materials.ResolveScreen(nullptr, one, other, 0.0, parameters, 1.0) == nullptr);
	CHECK(
	    materials.ResolveScreen(&two.m_primitives[0].material, one, shown, 0.0, parameters, 1.0) ==
	    nullptr);

	// The batch of a model's several materials binds none for a draw of its own: said once.
	const Test::LogCapture log{"render"};
	for (int time = 0; time < 2; ++time)
		CHECK(materials.ResolveScreen(nullptr, two, shown, 0.0, parameters, 1.0) == nullptr);
	CHECK(
	    std::ranges::count_if(
	        log.Messages(), [](const std::string &message)
	        { return message.find("has one material") != std::string::npos; }) == 1);
}


TEST_CASE("ModelCache: a model stood in for is drawn whole or not at all, and let go once unused")
{
	const TestDevice device;
	if (!device.context)
	{
		MESSAGE("no Vulkan device, not run: " << device.why);
		return;
	}
	const Test::Scratch scratch{"stood-in-for"};
	const std::filesystem::path &root = scratch.Directory();
	WriteProbe(root);
	const ProbeLayouts layouts{device};
	constexpr const char *kLibrary = "materials/debug/lobe-plain.material.yaml";
	const std::filesystem::path content{JETTISON_COOKED_CONTENT_DIR};
	std::filesystem::create_directories(root / "models/probe");
	std::array<Scene::MeshComponent, 2> meshes;
	for (std::size_t mesh = 0; mesh < meshes.size(); ++mesh)
	{
		meshes[mesh].model = "models/probe/ball-" + std::to_string(mesh) + ".glb";
		std::filesystem::copy_file(
		    content / "models/props/material-ball.glb", root / meshes[mesh].model);
	}
	const std::array<const Scene::MeshComponent *, 2> drawn{&meshes[0], &meshes[1]};
	for (const bool textureIn : {true, false})
	{
		CAPTURE(textureIn);
		WriteText(
		    root / kLibrary, Material(
		                         textureIn ? "textures/debug/floor-grid/floor-grid-color.ktx2"
		                                   : "textures/probe/none.ktx2"));
		Vfs::FileSystem files;
		files.AddMount({"base", content, false});
		files.AddMount({"probe", root, false});
		Jobs::IoWorker worker;
		Resource::ResourceManager manager{
		    files, worker, {.hotReload = false, .pollInterval = {}, .settleLoads = true}};
		Animation::RegisterRigLoader(manager);
		PipelineCache pipelines{device.context, files};
		MaterialCache materials{device.context, files, manager, pipelines, kFramesInFlight};
		layouts.Init(materials);
		const std::uint64_t noTextures = materials.TextureBytes();
		ModelCache cache{device.context, files, manager, materials, kFramesInFlight};
		cache.Init(false);
		Jobs::WorkerPool workers{2};
		std::uint64_t frame = 0;
		std::vector<glm::vec4> parameters;
		std::array<const ModelSet *, 2> sets{};
		const std::array<std::uint8_t, 2> stoodInFor{0, 1};

		// Frames enough for what is asked for to come, or for what was let go to be freed.
		const auto run = [&](std::size_t first, std::size_t count)
		{
			for (int index = 0; index < 10; ++index)
			{
				++frame;
				materials.BeginFrame(frame, parameters);
				device.context->Finish();
				cache.BeginFrame(frame, static_cast<std::uint32_t>(frame % kFramesInFlight));
				manager.Update();
				sets = {};
				cache.ResolveAll(
				    std::span{drawn}.subspan(first, count), std::span{sets}.subspan(first, count),
				    workers, std::span{stoodInFor}.subspan(first, count));
			}
		};
		run(0, 2);
		CHECK(sets[0] != nullptr);
		CHECK((sets[1] != nullptr) == textureIn);
		const std::uint64_t both = cache.FixedBytes();
		CHECK(both != 0);

		// The one goes at once, and leaves the material the other binds too; the other stays, unused or
		// not, as models do.
		run(0, 1);
		CHECK(sets[0] != nullptr);
		CHECK(cache.FixedBytes() == both / 2);
		CHECK((materials.TextureBytes() > noTextures) == textureIn);
		run(0, 0);
		CHECK(cache.FixedBytes() == both / 2);
		if (!textureIn)
			continue;

		// The last to bind a material takes it and its texture along.
		cache.ReleaseUnresolved();
		run(1, 1);
		CHECK(sets[1] != nullptr);
		run(0, 0);
		CHECK(cache.FixedBytes() == 0);
		CHECK(materials.TextureBytes() == noTextures);

		// So does one asked for ahead and let go before it was ever drawn.
		bool settled = false;
		for (int index = 0; index < 10; ++index)
		{
			++frame;
			materials.BeginFrame(frame, parameters);
			device.context->Finish();
			cache.BeginFrame(frame, static_cast<std::uint32_t>(frame % kFramesInFlight));
			manager.Update();
			settled = cache.Prefetch(meshes[1], true);
		}
		CHECK(settled);
		CHECK(cache.FixedBytes() != 0);
		run(0, 0);
		CHECK(cache.FixedBytes() == 0);
	}
}


TEST_CASE("ModelCache: the models a cut leaves unused are let go a few a frame, until none is left")
{
	const TestDevice device;
	if (!device.context)
	{
		MESSAGE("no Vulkan device, not run: " << device.why);
		return;
	}
	const Test::Scratch scratch{"let-go"};
	const std::filesystem::path &root = scratch.Directory();
	WriteProbe(root);
	const std::filesystem::path content{JETTISON_COOKED_CONTENT_DIR};
	std::filesystem::create_directories(root / "models/probe");
	std::array<Scene::MeshComponent, ModelCache::kFilesReleasedAFrame + 1> meshes;
	for (std::size_t mesh = 0; mesh < meshes.size(); ++mesh)
	{
		meshes[mesh].model = "models/probe/ball-" + std::to_string(mesh) + ".glb";
		std::filesystem::copy_file(
		    content / "models/props/material-ball.glb", root / meshes[mesh].model);
	}
	const ProbeLayouts layouts{device};
	Vfs::FileSystem files;
	files.AddMount({"base", content, false});
	files.AddMount({"probe", root, false});
	Jobs::IoWorker worker;
	Resource::ResourceManager manager{
	    files, worker, {.hotReload = false, .pollInterval = {}, .settleLoads = true}};
	Animation::RegisterRigLoader(manager);
	PipelineCache pipelines{device.context, files};
	MaterialCache materials{device.context, files, manager, pipelines, kFramesInFlight};
	layouts.Init(materials);
	ModelCache cache{device.context, files, manager, materials, kFramesInFlight};
	cache.Init(false);
	std::uint64_t frame = 0;
	std::vector<glm::vec4> parameters;
	const auto begin = [&]
	{
		++frame;
		materials.BeginFrame(frame, parameters);
		device.context->Finish();
		cache.BeginFrame(frame, static_cast<std::uint32_t>(frame % kFramesInFlight));
		manager.Update();
	};
	for (int index = 0; index < 5; ++index)
	{
		begin();
		for (const Scene::MeshComponent &mesh : meshes)
			(void)cache.Prefetch(mesh, true);
	}
	const std::uint64_t all = cache.FixedBytes();
	REQUIRE(all != 0);

	// A frame without them, and the next lets go of what one may.
	begin();
	CHECK(cache.FixedBytes() == all);
	begin();
	CHECK(cache.FixedBytes() == all / meshes.size());
	begin();
	CHECK(cache.FixedBytes() == 0);
}


TEST_CASE("CollectDraws: a stand-in and what it stands for change places, once all of it is in")
{
	const TestDevice device;
	if (!device.context)
	{
		MESSAGE("no Vulkan device, not run: " << device.why);
		return;
	}
	Vfs::FileSystem files;
	files.AddMount({"base", std::filesystem::path{JETTISON_COOKED_CONTENT_DIR}, false});
	Jobs::IoWorker worker;
	Resource::ResourceManager manager{
	    files, worker, {.hotReload = false, .pollInterval = {}, .settleLoads = true}};
	Animation::RegisterRigLoader(manager);
	PipelineCache pipelines{device.context, files};
	MaterialCache materials{device.context, files, manager, pipelines, kFramesInFlight};
	materials.RegisterLoaders();
	ModelCache cache{device.context, files, manager, materials, kFramesInFlight};
	cache.Init(false);
	Jobs::WorkerPool workers{2};

	entt::registry scene;
	scene.storage<Scene::HiddenComponent>();
	const auto add = [&](entt::entity parent)
	{
		const entt::entity entity = scene.create();
		scene.emplace<Scene::WorldTransformComponent>(entity);
		scene.emplace<Scene::MeshComponent>(entity).shape = Scene::Shape::Box;
		if (parent != entt::null)
			scene.emplace<Scene::ParentComponent>(entity, parent);
		return entity;
	};
	const entt::entity apart = add(entt::null);
	const entt::entity standIn = add(entt::null);
	scene.emplace<Scene::StandInComponent>(standIn);
	const entt::entity tile = add(standIn);
	const entt::entity under = add(tile);
	DrawCollection collection;
	std::uint64_t frame = 0;

	// The dither's values each entity draws, none for one not drawn.
	const auto collect = [&](float step)
	{
		device.context->Finish();
		cache.BeginFrame(++frame, 0);
		manager.Update();
		CollectDraws(scene, glm::dvec3{0.0}, {}, step, cache, workers, collection);
		std::map<entt::entity, glm::vec2> dithers;
		for (const SceneDrawCommand &draw : collection.draws)
		{
			dithers.emplace(draw.entity, draw.dither);
			CHECK(draw.changesPlaces == (draw.entity != apart));
		}
		return dithers;
	};
	using Dithers = std::map<entt::entity, glm::vec2>;
	const glm::vec2 whole{0.0f, 1.0f};
	CHECK(collect(0.25f) == Dithers{{apart, whole}, {standIn, whole}});
	scene.get<Scene::StandInComponent>(standIn).near = true;
	const glm::vec2 quarter{0.0f, 0.25f};
	CHECK(
	    collect(0.25f) ==
	    Dithers{{apart, whole}, {standIn, {0.25f, 1.0f}}, {tile, quarter}, {under, quarter}});
	(void)collect(0.25f);

	// Back from where it is, and on again, with nothing lost between.
	scene.get<Scene::StandInComponent>(standIn).near = false;
	CHECK(collect(0.25f).at(tile) == quarter);
	scene.get<Scene::StandInComponent>(standIn).near = true;
	CHECK(collect(1.0f) == Dithers{{apart, whole}, {tile, whole}, {under, whole}});

	// One that cannot be loaded leaves the stand-in, whatever else is in.
	const entt::entity missing = add(standIn);
	scene.get<Scene::MeshComponent>(missing).shape.reset();
	scene.get<Scene::MeshComponent>(missing).model = "models/none.glb";
	for (int index = 0; index < 3; ++index)
		(void)collect(1.0f);
	CHECK(collect(1.0f) == Dithers{{apart, whole}, {standIn, whole}});

	// With nothing under it there is nothing to give way to.
	for (const entt::entity gone : {under, tile, missing})
		scene.destroy(gone);
	CHECK(collect(1.0f) == Dithers{{apart, whole}, {standIn, whole}});
}


TEST_CASE(
    "CollectDraws: a garment's draw is bounded with all its cloth may reach, and no other's is widened")
{
	const TestDevice device;
	if (!device.context)
	{
		MESSAGE("no Vulkan device, not run: " << device.why);
		return;
	}
	Vfs::FileSystem files;
	files.AddMount({"base", std::filesystem::path{JETTISON_COOKED_CONTENT_DIR}, false});
	Jobs::IoWorker worker;
	Resource::ResourceManager manager{
	    files, worker, {.hotReload = false, .pollInterval = {}, .settleLoads = true}};
	Animation::RegisterRigLoader(manager);
	PipelineCache pipelines{device.context, files};
	MaterialCache materials{device.context, files, manager, pipelines, kFramesInFlight};
	materials.RegisterLoaders();
	ModelCache cache{device.context, files, manager, materials, kFramesInFlight};
	cache.Init(false);
	Jobs::WorkerPool workers{2};

	const std::string coat{"models/person-in-coat.glb"};
	const auto handle = manager.Load<Animation::Rig>(coat);
	worker.WaitIdle();
	manager.Update();
	const Animation::Rig *pRig = manager.TryGet(handle);
	REQUIRE(pRig != nullptr);
	entt::registry scene;
	scene.storage<Scene::HiddenComponent>();
	const entt::entity wearer = scene.create();
	scene.emplace<Scene::WorldTransformComponent>(wearer);
	scene.emplace<Scene::MeshComponent>(wearer).model = coat;
	auto &skeleton = scene.emplace<Animation::SkeletonComponent>(wearer);
	pRig->EvaluatePose("", 0.0f, skeleton.meshes);
	DrawCollection collection;
	for (std::uint64_t frame = 1; frame < 4; ++frame)
	{
		device.context->Finish();
		cache.BeginFrame(frame, 0);
		worker.WaitIdle();
		manager.Update();
		CollectDraws(scene, glm::dvec3{0.0}, {}, 1.0f, cache, workers, collection);
	}
	REQUIRE(collection.draws.size() == 2);
	std::size_t garments = 0;
	for (const SceneDrawCommand &draw : collection.draws)
	{
		if (draw.model->m_clothJoints == 0)
		{
			CHECK(draw.bounds.radius == doctest::Approx(draw.model->m_bounds.radius));
			continue;
		}
		++garments;
		const float reach = pRig->garments.at(0).shape.mark.reach;
		for (const Geometry::GarmentVertex &vertex : pRig->garments.at(0).shape.vertices)
			CHECK(
			    glm::distance(glm::dvec3{vertex.position}, draw.bounds.centre) +
			        double{vertex.free * reach} <=
			    draw.bounds.radius + 1e-6);
	}
	CHECK(garments == 1);
}


TEST_CASE(
    "CollectDraws: still things are drawn as entities under their holder would be, in their order")
{
	const TestDevice device;
	if (!device.context)
	{
		MESSAGE("no Vulkan device, not run: " << device.why);
		return;
	}
	const Test::Scratch scratch{"still-things"};
	WriteProbe(scratch.Directory());
	std::filesystem::create_directories(scratch.Directory() / "models/characters");
	for (const char *material : {"cloth", "skin", "visor"})
		WriteText(
		    scratch.Directory() / "models/characters" /
		        (std::string{"figure--figure-"} + material + ".material.yaml"),
		    Material("textures/debug/floor-grid/floor-grid-color.ktx2"));
	Vfs::FileSystem files;
	files.AddMount({"base", std::filesystem::path{JETTISON_COOKED_CONTENT_DIR}, false});
	files.AddMount({"probe", scratch.Directory(), false});
	Jobs::IoWorker worker;
	Resource::ResourceManager manager{
	    files, worker, {.hotReload = false, .pollInterval = {}, .settleLoads = true}};
	Animation::RegisterRigLoader(manager);
	PipelineCache pipelines{device.context, files};
	MaterialCache materials{device.context, files, manager, pipelines, kFramesInFlight};
	const ProbeLayouts layouts{device};
	layouts.Init(materials);
	ModelCache cache{device.context, files, manager, materials, kFramesInFlight};
	cache.Init(false);
	Jobs::WorkerPool workers{2};
	const Scene::SceneUpdateSystem update{&manager};
	Scene::Scene scene{&manager};
	entt::registry &registry = scene.Registry();

	// Two models, one of several mesh nodes, some with a skin, and enough things that more than one
	// worker's share of the draws begins within one model's.
	constexpr std::array<const char *, 2> kModels{"models/characters/figure.glb", "models/walker.glb"};
	constexpr std::size_t kThings = 200;
	const auto placeOf = [](std::size_t model, std::size_t thing)
	{
		const auto at = static_cast<double>(thing);
		Scene::TransformComponent transform;
		transform.translation = {3.0 * at, 0.25 * at, -50.0 * static_cast<double>(model)};
		transform.rotation = {0.1f, 0.5f * static_cast<float>(at), 0.0f};
		transform.scale = glm::vec3{1.0f, 0.75f, 1.25f};
		return transform;
	};
	const auto place = [&]
	{
		const entt::entity entity = registry.create();
		registry.emplace<Scene::TransformComponent>(entity);
		return entity;
	};
	const entt::entity holder = place();
	const entt::entity parent = place();
	Scene::StillThingsComponent things;
	for (std::size_t model = 0; model < kModels.size(); ++model)
	{
		std::vector<Scene::StillPlace> places;
		for (std::size_t thing = 0; thing < kThings; ++thing)
			places.push_back(Scene::StillPlaceOf(placeOf(model, thing)));
		Scene::StillModel still;
		still.model = kModels[model];
		still.rig = manager.Load<Animation::Rig>(kModels[model]);
		still.places = std::make_shared<const std::vector<Scene::StillPlace>>(std::move(places));
		things.models.push_back(std::move(still));
	}
	registry.emplace<Scene::StillThingsComponent>(holder, std::move(things));

	// The entities from the last, as the last made is walked first.
	for (std::size_t model = kModels.size(); model-- > 0;)
		for (std::size_t thing = kThings; thing-- > 0;)
		{
			const entt::entity entity = registry.create();
			registry.emplace<Scene::TransformComponent>(entity, placeOf(model, thing));
			registry.emplace<Scene::ParentComponent>(entity, parent);
			registry.emplace<Scene::MeshComponent>(entity).model = kModels[model];
			registry.emplace<Scene::RigComponent>(entity, manager.Load<Animation::Rig>(kModels[model]));
		}

	DrawCollection collection;
	std::uint64_t frame = 0;
	const std::vector<SceneDrawCommand> &draws = collection.draws;
	constexpr glm::dvec3 kCamera{1.0, 2.0, 30.0};
	const auto collect = [&](const StillChoice &choice = {})
	{
		device.context->Finish();
		cache.BeginFrame(++frame, 0);
		CollectDraws(registry, kCamera, {}, 0.25f, cache, workers, collection, choice);
	};
	const auto settle = [&]
	{
		manager.Update();
		update.Update(registry, 0.0f);
		collect();
	};
	const auto near = [](const glm::mat4 &left, const glm::mat4 &right)
	{
		float most = 0.0f;
		for (int column = 0; column < 4; ++column)
			for (int row = 0; row < 4; ++row)
				most = std::max(most, std::abs(left[column][row] - right[column][row]));
		return most < 1.0e-4f;
	};

	// Where the GPU's pass has a still draw.
	const auto placed = [&](const SceneDrawCommand &draw)
	{
		const std::size_t thing = ThingOf(draw.part) % kStillThingPart / Scene::kMostStillNodes;
		const Scene::StillModel &model =
		    registry.get<Scene::StillThingsComponent>(holder).models[thing / kThings];
		return StillTransform(
		    RowsFrom(kCamera, registry.get<Scene::WorldTransformComponent>(holder).matrix),
		    (*model.places)[thing % kThings],
		    model.pose.meshes[draw.part % Scene::kMostStillNodes].transform);
	};

	// The first half of the draws, the still things', against the second, the entities'.
	const auto compare = [&]
	{
		REQUIRE(draws.size() > 2 * kModels.size() * kThings);
		REQUIRE(draws.size() % 2 == 0);
		const std::size_t half = draws.size() / 2;
		std::size_t differ = 0;
		std::set<std::uint64_t> keys;
		for (std::size_t index = 0; index < half; ++index)
		{
			const SceneDrawCommand &still = draws[index];
			const SceneDrawCommand &alone = draws[half + index];
			CHECK(still.entity == holder);
			const bool same =
			    still.model == alone.model && near(still.renderTransform, alone.renderTransform) &&
			    still.renderTransform == placed(still) &&
			    glm::length(still.bounds.centre - alone.bounds.centre) < 1.0e-4 &&
			    std::abs(still.bounds.radius - alone.bounds.radius) < 1.0e-4 &&
			    std::abs(still.scale - alone.scale) < 1.0e-6 &&
			    std::abs(still.breadth - alone.breadth) < 1.0e-4 &&
			    still.part % Scene::kMostStillNodes == alone.part &&
			    still.Skinned() == alone.Skinned() && still.emissiveScale == alone.emissiveScale &&
			    still.stencil == alone.stencil && still.outline == alone.outline &&
			    still.dither == alone.dither && still.changesPlaces == alone.changesPlaces;
			differ += same ? 0 : 1;
			keys.insert(DrawKey(still));
			keys.insert(DrawKey(alone));
		}
		CHECK(differ == 0);
		CHECK(keys.size() == draws.size());
		return keys;
	};
	for (int index = 0; index < 5; ++index)
		settle();
	const std::set<std::uint64_t> keys = compare();
	const glm::mat4 before = draws.front().renderTransform;

	// Those of one model the GPU chooses have no draws, and an outlined holder's are the CPU's.
	const StillChoice choice = [&](const DrawCollection::Drawn &item)
	{ return item.still.model->model == kModels.front(); };
	const std::size_t all = draws.size();
	collect(choice);
	CHECK(draws.size() < all);
	CHECK(collection.things.size() == kModels.size());
	const auto chosen = [&](const SceneDrawCommand &draw)
	{
		return draw.entity == holder &&
		       ThingOf(draw.part) % kStillThingPart / Scene::kMostStillNodes < kThings;
	};
	CHECK(std::ranges::none_of(draws, chosen));
	registry.emplace<Scene::OutlineComponent>(holder);
	collect(choice);
	CHECK(draws.size() == all);
	registry.remove<Scene::OutlineComponent>(holder);

	// Under a holder that moves they go with it, each still known for the one it was.
	for (const entt::entity moved : {holder, parent})
	{
		auto &transform = registry.get<Scene::TransformComponent>(moved);
		transform.translation = {10.0, 0.0, -5.0};
		transform.rotation = {0.0f, 0.3f, 0.2f};
	}
	settle();
	const bool sameKeys = compare() == keys;
	CHECK(sameKeys);
	CHECK(!near(draws.front().renderTransform, before));

	// One taken out is not drawn, and the others are known for the ones they were.
	auto &first = registry.get<Scene::StillThingsComponent>(holder).models.front();
	const auto stood = first.places;
	auto fewer = std::make_shared<std::vector<Scene::StillPlace>>(*stood);
	fewer->front() = Scene::kTakenOut;
	first.places = std::move(fewer);
	collect();
	CHECK(draws.size() == keys.size() - first.pose.meshes.size());
	CHECK(
	    std::ranges::all_of(
	        draws, [&](const SceneDrawCommand &draw) { return keys.contains(DrawKey(draw)); }));
	registry.get<Scene::StillThingsComponent>(holder).models.front().places = stood;

	// Hidden, neither is drawn.
	registry.emplace<Scene::HiddenComponent>(holder);
	collect();
	CHECK(draws.size() == keys.size() / 2);
	CHECK(draws.front().entity != holder);

	// Under a stand-in they take its place by the dither, once their models are in.
	const entt::entity standIn = place();
	registry.emplace<Scene::MeshComponent>(standIn).shape = Scene::Shape::Box;
	registry.emplace<Scene::StandInComponent>(standIn).near = true;
	for (const entt::entity under : {holder, parent})
		registry.emplace<Scene::ParentComponent>(under, standIn);
	settle();
	std::size_t dithered = 0;
	for (const SceneDrawCommand &draw : draws)
		dithered += draw.changesPlaces && draw.dither == glm::vec2{0.0f, 0.25f} ? 1 : 0;
	CHECK(dithered == keys.size());
	registry.get<Scene::StandInComponent>(standIn).near = false;
	settle();
	CHECK(draws.size() == 1);

	// A holder destroyed takes them away.
	registry.get<Scene::StandInComponent>(standIn).near = true;
	scene.Destroy(holder);
	for (int index = 0; index < 5; ++index)
		settle();
	CHECK(draws.size() == keys.size() / 2);
	CHECK(
	    std::ranges::none_of(
	        draws, [&](const SceneDrawCommand &draw) { return (draw.part & kStillThingPart) != 0; }));
}
