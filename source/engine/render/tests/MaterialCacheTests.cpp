#include "vulkan/MaterialCache.h"

#include <doctest/doctest.h>

#include <array>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <string>
#include <unistd.h>

#include <jettison/jobs/IoWorker.h>
#include <jettison/resource/ResourceManager.h>
#include <jettison/vfs/FileSystem.h>

#include "DeviceFixture.h"
#include "vulkan/PipelineCache.h"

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
	std::filesystem::remove_all(root);
	const std::filesystem::path shaders = root / "shaders";
	WriteText(shaders / "mesh.program.yaml", kProgram);
	const std::filesystem::path engineShaders =
	    std::filesystem::path{JETTISON_ENGINE_ASSET_DIR} / "shaders";
	std::filesystem::copy_file(engineShaders / "debug_line.vert.spv", shaders / "mesh.vert.spv");
	std::filesystem::copy_file(engineShaders / "debug_line.frag.spv", shaders / "mesh.frag.spv");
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

	const VkDevice handle = device.context->GetLogicalDevice();
	const VkDescriptorSetLayoutBinding frameBinding{
	    0, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1, VK_SHADER_STAGE_VERTEX_BIT, nullptr};
	VkDescriptorSetLayoutCreateInfo frameInfo{};
	frameInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
	frameInfo.bindingCount = 1;
	frameInfo.pBindings = &frameBinding;
	VkDescriptorSetLayout frameLayout = VK_NULL_HANDLE;
	REQUIRE(vkCreateDescriptorSetLayout(handle, &frameInfo, nullptr, &frameLayout) == VK_SUCCESS);
	const std::array<VkDescriptorSetLayoutBinding, 2> textureBindings{{
	    {0, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, DeviceContext::kTextureTableSize,
	     VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
	    {1, VK_DESCRIPTOR_TYPE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
	}};
	const std::array<VkDescriptorBindingFlags, 2> textureFlags{
	    VK_DESCRIPTOR_BINDING_PARTIALLY_BOUND_BIT | VK_DESCRIPTOR_BINDING_UPDATE_AFTER_BIND_BIT, 0};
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
	VkDescriptorSetLayout textureLayout = VK_NULL_HANDLE;
	REQUIRE(vkCreateDescriptorSetLayout(handle, &textureInfo, nullptr, &textureLayout) == VK_SUCCESS);
	const std::array<VkDescriptorSetLayout, 2> sets{frameLayout, textureLayout};
	VkPipelineLayoutCreateInfo layoutInfo{};
	layoutInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
	layoutInfo.setLayoutCount = static_cast<std::uint32_t>(sets.size());
	layoutInfo.pSetLayouts = sets.data();
	VkPipelineLayout layout = VK_NULL_HANDLE;
	REQUIRE(vkCreatePipelineLayout(handle, &layoutInfo, nullptr, &layout) == VK_SUCCESS);

	RenderState state;
	state.vertices = VertexLayout::Line;
	state.topology = VK_PRIMITIVE_TOPOLOGY_LINE_LIST;
	state.cullMode = VK_CULL_MODE_NONE;
	state.depthTest = false;
	state.depthWrite = false;
	state.colorFormat = VK_FORMAT_R8G8B8A8_UNORM;
	materials.Init(textureLayout, layout, state, state, state, false);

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

	CHECK_NOTHROW(materials.Destroy());
	pipelines.Destroy();
	vkDestroyPipelineLayout(handle, layout, nullptr);
	vkDestroyDescriptorSetLayout(handle, textureLayout, nullptr);
	vkDestroyDescriptorSetLayout(handle, frameLayout, nullptr);
	std::filesystem::remove_all(root);
}
