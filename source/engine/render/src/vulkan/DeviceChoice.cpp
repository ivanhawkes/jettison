#include "vulkan/DeviceChoice.h"

#include <array>
#include <format>
#include <fstream>
#include <string>
#include <system_error>
#include <tuple>

#include <jettison/core/Text.h>

namespace Jettison::Render
{
namespace
{
int TypeRank(VkPhysicalDeviceType type)
{
	switch (type)
	{
		case VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU: return 0;
		case VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU: return 1;
		case VK_PHYSICAL_DEVICE_TYPE_VIRTUAL_GPU: return 2;
		case VK_PHYSICAL_DEVICE_TYPE_CPU: return 3;
		default: return 4;
	}
}


// A version as the reason names it: its major and minor numbers.
std::string MajorMinor(std::uint32_t version)
{
	return std::format("{}.{}", VK_API_VERSION_MAJOR(version), VK_API_VERSION_MINOR(version));
}


// A feature the engine requires, by its Vulkan name and where Vulkan keeps it: one of the three.
struct RequiredFeature
{
	std::string_view name;
	VkBool32 VkPhysicalDeviceFeatures::*core{nullptr};
	VkBool32 VkPhysicalDeviceVulkan12Features::*v12{nullptr};
	VkBool32 VkPhysicalDeviceVulkan13Features::*v13{nullptr};
};


// Every feature the engine requires, which Unsuitable checks and CreateLogicalDevice enables.
constexpr std::array kRequiredFeatures{
    // The material sampler filters anisotropically (MaterialCache).
    RequiredFeature{.name = "samplerAnisotropy", .core = &VkPhysicalDeviceFeatures::samplerAnisotropy},

    // The sun's shadow pass clamps the depth of casters nearer the sun than its maps reach.
    RequiredFeature{.name = "depthClamp", .core = &VkPhysicalDeviceFeatures::depthClamp},

    // The transparent pass blends what a surface lets through by colour (BlendMode::Transmissive).
    RequiredFeature{.name = "dualSrcBlend", .core = &VkPhysicalDeviceFeatures::dualSrcBlend},

    // A frame's plants are a draw a patch, each of the instances the GPU left in its own share of
    // theirs
    // (PlantRenderer).
    RequiredFeature{.name = "multiDrawIndirect", .core = &VkPhysicalDeviceFeatures::multiDrawIndirect},
    RequiredFeature{
        .name = "drawIndirectFirstInstance",
        .core = &VkPhysicalDeviceFeatures::drawIndirectFirstInstance},

    // A material's slot indexes the texture table by a value from the material buffer.
    RequiredFeature{
        .name = "shaderSampledImageArrayDynamicIndexing",
        .core = &VkPhysicalDeviceFeatures::shaderSampledImageArrayDynamicIndexing},

    // A texture whose finer levels fade in is sampled no finer than its clamp (material.glsl, the
    // MinLod operand).
    RequiredFeature{
        .name = "shaderResourceMinLod", .core = &VkPhysicalDeviceFeatures::shaderResourceMinLod},

    // The depth target's stencil is tested by the post passes while its depth is in another layout,
    // or untouched (docs/rendering-effects.md, "Masks").
    RequiredFeature{
        .name = "separateDepthStencilLayouts",
        .v12 = &VkPhysicalDeviceVulkan12Features::separateDepthStencilLayouts},

    // The mesh programs fetch a model's texture coordinate and colour sets by address (Model.h).
    RequiredFeature{
        .name = "bufferDeviceAddress", .v12 = &VkPhysicalDeviceVulkan12Features::bufferDeviceAddress},

    // The texture table (MaterialCache): one array of every material texture, partially bound, an
    // element written as its texture finishes while a frame in flight reads others.
    RequiredFeature{
        .name = "runtimeDescriptorArray",
        .v12 = &VkPhysicalDeviceVulkan12Features::runtimeDescriptorArray},
    RequiredFeature{
        .name = "descriptorBindingPartiallyBound",
        .v12 = &VkPhysicalDeviceVulkan12Features::descriptorBindingPartiallyBound},
    RequiredFeature{
        .name = "descriptorBindingSampledImageUpdateAfterBind",
        .v12 = &VkPhysicalDeviceVulkan12Features::descriptorBindingSampledImageUpdateAfterBind},
    RequiredFeature{
        .name = "descriptorBindingUpdateUnusedWhilePending",
        .v12 = &VkPhysicalDeviceVulkan12Features::descriptorBindingUpdateUnusedWhilePending},
    RequiredFeature{
        .name = "shaderSampledImageArrayNonUniformIndexing",
        .v12 = &VkPhysicalDeviceVulkan12Features::shaderSampledImageArrayNonUniformIndexing},

    // The passes are recorded with dynamic rendering and their barriers in synchronization2.
    RequiredFeature{
        .name = "dynamicRendering", .v13 = &VkPhysicalDeviceVulkan13Features::dynamicRendering},
    RequiredFeature{
        .name = "synchronization2", .v13 = &VkPhysicalDeviceVulkan13Features::synchronization2},

    // Required of every 1.3 device: a workgroup sized by a named constant, as the meshlet stages'
    // are, which glslang writes as LocalSizeId.
    RequiredFeature{.name = "maintenance4", .v13 = &VkPhysicalDeviceVulkan13Features::maintenance4},

    // Required of every 1.3 device too: a fragment a fading draw leaves out (fade_in.glsl), which
    // glslang writes as a demotion to a helper, so its quad's derivatives stay whole.
    RequiredFeature{
        .name = "shaderDemoteToHelperInvocation",
        .v13 = &VkPhysicalDeviceVulkan13Features::shaderDemoteToHelperInvocation},
};


// The feature's flag in the chain.
template <typename Features> auto &At(Features &features, const RequiredFeature &feature)
{
	if (feature.core != nullptr)
		return features.core.features.*feature.core;
	if (feature.v12 != nullptr)
		return features.v12.*feature.v12;
	return features.v13.*feature.v13;
}


std::string Describe(const DeviceCandidate &candidate)
{
	const std::string_view display = !candidate.drivesDisplay   ? "display unknown"
	                                 : *candidate.drivesDisplay ? "a monitor connected"
	                                                            : "no monitor connected";
	return std::format("{} ({}, {})", candidate.name, DeviceTypeName(candidate.type), display);
}
} // namespace


std::string_view DeviceTypeName(VkPhysicalDeviceType type)
{
	switch (type)
	{
		case VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU: return "discrete";
		case VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU: return "integrated";
		case VK_PHYSICAL_DEVICE_TYPE_VIRTUAL_GPU: return "virtual";
		case VK_PHYSICAL_DEVICE_TYPE_CPU: return "CPU";
		default: return "other";
	}
}


std::string ApiVersionUnsuitable(std::uint32_t reported, std::uint32_t required)
{
	if (reported >= required)
		return {};
	return std::format(
	    "it is Vulkan {}, and the engine needs {}", MajorMinor(reported), MajorMinor(required));
}


DeviceFeatures::DeviceFeatures()
{
	v13.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES;
	v12.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES;
	v12.pNext = &v13;
	core.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2;
	core.pNext = &v12;
}


void RequireFeatures(DeviceFeatures &features)
{
	for (const RequiredFeature &feature : kRequiredFeatures)
		At(features, feature) = VK_TRUE;
}


std::string FeaturesUnsuitable(const DeviceFeatures &features)
{
	std::string lacking;
	for (const RequiredFeature &feature : kRequiredFeatures)
		if (At(features, feature) != VK_TRUE)
			lacking += (lacking.empty() ? "it lacks " : ", ") + std::string{feature.name};
	return lacking;
}


std::string TextureTableUnsuitable(
    std::uint32_t maxUpdateAfterBindSampledImages, std::uint32_t textures)
{
	if (maxUpdateAfterBindSampledImages < textures)
		return std::format(
		    "it binds {} sampled images updated after bind, and the texture table needs {}",
		    maxUpdateAfterBindSampledImages, textures);
	return {};
}


DeviceChoice ChooseDevice(std::span<const DeviceCandidate> candidates, std::string_view requested)
{
	std::optional<std::size_t> best;
	const auto key = [&candidates](std::size_t index)
	{
		const DeviceCandidate &candidate = candidates[index];
		return std::tuple{candidate.drivesDisplay == true ? 0 : 1, TypeRank(candidate.type), index};
	};
	for (std::size_t index = 0; index < candidates.size(); ++index)
	{
		const DeviceCandidate &candidate = candidates[index];
		if (!candidate.unsuitable.empty())
			continue;
		if (!requested.empty())
		{
			if (Core::ContainsIgnoringCase(candidate.name, requested))
				return {index, std::format("{}, as asked for ('{}')", Describe(candidate), requested)};
			continue;
		}
		if (!best || key(index) < key(*best))
			best = index;
	}

	if (!requested.empty())
	{
		std::string listed;
		for (const DeviceCandidate &candidate : candidates)
			listed += std::format(
			    "; {}{}", candidate.name,
			    candidate.unsuitable.empty() ? std::string{} : ": " + candidate.unsuitable);
		return {std::nullopt, std::format("no usable GPU's name has '{}'{}", requested, listed)};
	}
	if (!best)
	{
		std::string listed;
		for (const DeviceCandidate &candidate : candidates)
			listed += std::format("; {}: {}", candidate.name, candidate.unsuitable);
		return {
		    std::nullopt, candidates.empty() ? std::string{"there is no GPU with Vulkan"}
		                                     : std::format("no GPU can be drawn with{}", listed)};
	}
	const DeviceCandidate &chosen = candidates[*best];
	const std::string why =
	    chosen.drivesDisplay == true ? "the monitor is on it"
	    : chosen.type == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU
	        ? "no usable GPU says it has the monitor, and it is the first discrete one"
	        : "it is the best of the usable devices";
	return {best, std::format("{}: {}", Describe(chosen), why)};
}


std::optional<bool> DrivesDisplay(
    std::int64_t major, std::int64_t minor, const std::filesystem::path &sysfs)
{
	std::error_code error;
	const std::filesystem::path node =
	    std::filesystem::canonical(sysfs / "dev" / "char" / std::format("{}:{}", major, minor), error);
	if (error || node.parent_path().filename() != "drm")
		return std::nullopt;

	// A card with no connectors at all, a compute card's, has no monitor either.
	const std::string card = node.filename().string();
	for (const auto &entry : std::filesystem::directory_iterator{node, error})
	{
		const std::string name = entry.path().filename().string();
		if (!name.starts_with(card + "-"))
			continue;
		std::ifstream file{entry.path() / "status"};
		std::string status;
		if (!(file >> status))
			continue;
		if (status == "connected")
			return true;
	}
	if (error)
		return std::nullopt;
	return false;
}
} // namespace Jettison::Render
