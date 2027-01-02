#include "vulkan/DeviceCapabilities.h"

#include <vulkan/vulkan.h>

#include <algorithm>
#include <array>
#include <cstring>
#include <format>
#include <initializer_list>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <jettison/geometry/Opacity.h>

#include "vulkan/Enumerate.h"

namespace Jettison::Render
{
namespace
{
// A requirement and the name it is called by in the reason.
using Requirement = std::pair<std::string_view, bool>;


// The names of the requirements not met, joined, or empty when all are.
std::string Lacking(std::initializer_list<Requirement> requirements)
{
	std::string names;
	for (const auto &[name, met] : requirements)
		if (!met)
			names += (names.empty() ? "" : ", ") + std::string{name};
	return names;
}


PathState Decide(
    bool allowed, std::string_view switches, const std::string &lacking,
    PathOff lackingAs = PathOff::Device)
{
	if (!allowed)
		return {false, std::format("turned off ({})", switches), PathOff::Switched};
	if (!lacking.empty())
		return {false, std::format("the device lacks {}", lacking), lackingAs};
	return {true, {}, PathOff::None};
}


// Why a path is off with the one it is drawn on: the device's lack is the lack of both.
PathOff OffWith(const PathState &over, PathOff path)
{
	return over.off == PathOff::Device ? PathOff::Device : path;
}


std::string_view YesNo(bool value)
{
	return value ? "yes" : "no";
}


// Vulkan's encoding of a version, read for the log.
std::string VersionText(std::uint32_t version)
{
	return std::format(
	    "{}.{}.{}", VK_API_VERSION_MAJOR(version), VK_API_VERSION_MINOR(version),
	    VK_API_VERSION_PATCH(version));
}


std::string PathText(std::string_view name, const PathState &state)
{
	return std::format("{}: {}", name, state.enabled ? "on" : "off, " + state.why);
}


// A stencil format as --ui-stencil names it, as Vulkan names it, and whether the device has it.
struct StencilChoice
{
	VkFormat format;
	std::string_view flag;
	std::string_view name;
	bool offered;
};


// The samples a pixel of the game UI has, which every device can: 8 look the same but for the brightest
// edges, and cost over twice as much.
constexpr VkSampleCountFlagBits kUiSamples = VK_SAMPLE_COUNT_4_BIT;

// Every stencil format the UI's stencil may have.
constexpr std::size_t kStencilFormats = 3;


// In order of preference.
std::array<StencilChoice, kStencilFormats> StencilChoices(const DeviceCapabilities &capabilities)
{
	return {{
	    {VK_FORMAT_S8_UINT, "s8", "S8_UINT", capabilities.stencilS8},
	    {VK_FORMAT_D24_UNORM_S8_UINT, "d24", "D24_UNORM_S8_UINT", capabilities.stencilD24S8},
	    {VK_FORMAT_D32_SFLOAT_S8_UINT, "d32", "D32_SFLOAT_S8_UINT", capabilities.stencilD32S8},
	}};
}


void ChooseUiStencil(
    const DeviceCapabilities &capabilities, const std::string &forced, DevicePaths &paths)
{
	const std::array<StencilChoice, kStencilFormats> choices = StencilChoices(capabilities);
	if (!forced.empty())
	{
		const auto found = std::ranges::find(choices, forced, &StencilChoice::flag);
		if (found == choices.end())
			throw std::runtime_error(
			    std::format("--ui-stencil {}: not a stencil format (s8, d24 or d32)", forced));
		if (!found->offered)
			throw std::runtime_error(
			    std::format(
			        "--ui-stencil {}: the device lacks {} as an attachment", forced, found->name));
		paths.uiStencil = found->format;
		paths.uiStencilWhy = std::format("forced (--ui-stencil {})", forced);
		return;
	}
	const auto found = std::ranges::find(choices, true, &StencilChoice::offered);
	if (found == choices.end())
		throw std::runtime_error("the device has no stencil format as an attachment");
	paths.uiStencil = found->format;
	if (found != choices.begin())
		paths.uiStencilWhy = std::format("the device lacks {}", choices.front().name);
}
} // namespace


std::vector<VkExtensionProperties> DeviceExtensions(VkPhysicalDevice device)
{
	return Enumerate<VkExtensionProperties>(
	    "vkEnumerateDeviceExtensionProperties",
	    [device](std::uint32_t *pCount, VkExtensionProperties *pExtensions)
	    { return vkEnumerateDeviceExtensionProperties(device, nullptr, pCount, pExtensions); });
}


bool Lists(std::span<const VkExtensionProperties> extensions, std::string_view name)
{
	return std::ranges::any_of(
	    extensions,
	    [name](const VkExtensionProperties &extension) { return name == extension.extensionName; });
}


DeviceCapabilities ReadCapabilities(VkPhysicalDevice device)
{
	const std::vector<VkExtensionProperties> extensions = DeviceExtensions(device);

	// A structure is chained only for an extension the device lists: asking for one it does not is
	// invalid, and the validation layer says so.
	VkPhysicalDeviceVulkan14Features features14{};
	features14.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_4_FEATURES;
	VkPhysicalDeviceVulkan12Features features12{};
	features12.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES;
	VkPhysicalDeviceMeshShaderFeaturesEXT meshFeatures{};
	meshFeatures.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MESH_SHADER_FEATURES_EXT;
	VkPhysicalDeviceRayQueryFeaturesKHR rayQueryFeatures{};
	rayQueryFeatures.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_QUERY_FEATURES_KHR;
	VkPhysicalDeviceAccelerationStructureFeaturesKHR structureFeatures{};
	structureFeatures.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_FEATURES_KHR;
	VkPhysicalDeviceShaderImageAtomicInt64FeaturesEXT imageAtomicFeatures{};
	imageAtomicFeatures.sType =
	    VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_IMAGE_ATOMIC_INT64_FEATURES_EXT;
	VkPhysicalDeviceClusterAccelerationStructureFeaturesNV clusterFeatures{};
	clusterFeatures.sType =
	    VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_CLUSTER_ACCELERATION_STRUCTURE_FEATURES_NV;
	VkPhysicalDeviceOpacityMicromapFeaturesEXT micromapFeatures{};
	micromapFeatures.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_OPACITY_MICROMAP_FEATURES_EXT;
	VkPhysicalDeviceFaultFeaturesEXT faultFeatures{};
	faultFeatures.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FAULT_FEATURES_EXT;

	VkPhysicalDeviceMeshShaderPropertiesEXT meshProperties{};
	meshProperties.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MESH_SHADER_PROPERTIES_EXT;
	VkPhysicalDeviceAccelerationStructurePropertiesKHR structureProperties{};
	structureProperties.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_PROPERTIES_KHR;
	VkPhysicalDeviceClusterAccelerationStructurePropertiesNV clusterProperties{};
	clusterProperties.sType =
	    VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_CLUSTER_ACCELERATION_STRUCTURE_PROPERTIES_NV;
	VkPhysicalDeviceOpacityMicromapPropertiesEXT micromapProperties{};
	micromapProperties.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_OPACITY_MICROMAP_PROPERTIES_EXT;

	VkPhysicalDeviceFeatures2 features{};
	features.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2;
	VkPhysicalDeviceProperties2 properties{};
	properties.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2;
	void **featuresTail = &features.pNext;
	void **propertiesTail = &properties.pNext;
	const auto chain = [](void **&tail, auto &structure)
	{
		*tail = &structure;
		tail = &structure.pNext;
	};
	chain(featuresTail, features14);
	chain(featuresTail, features12);
	if (Lists(extensions, VK_EXT_MESH_SHADER_EXTENSION_NAME))
	{
		chain(featuresTail, meshFeatures);
		chain(propertiesTail, meshProperties);
	}
	if (Lists(extensions, VK_KHR_RAY_QUERY_EXTENSION_NAME))
		chain(featuresTail, rayQueryFeatures);
	if (Lists(extensions, VK_KHR_ACCELERATION_STRUCTURE_EXTENSION_NAME))
	{
		chain(featuresTail, structureFeatures);
		chain(propertiesTail, structureProperties);
	}
	if (Lists(extensions, VK_EXT_SHADER_IMAGE_ATOMIC_INT64_EXTENSION_NAME))
		chain(featuresTail, imageAtomicFeatures);
	if (Lists(extensions, VK_NV_CLUSTER_ACCELERATION_STRUCTURE_EXTENSION_NAME))
	{
		chain(featuresTail, clusterFeatures);
		chain(propertiesTail, clusterProperties);
	}
	if (Lists(extensions, VK_EXT_OPACITY_MICROMAP_EXTENSION_NAME))
	{
		chain(featuresTail, micromapFeatures);
		chain(propertiesTail, micromapProperties);
	}
	if (Lists(extensions, VK_EXT_DEVICE_FAULT_EXTENSION_NAME))
		chain(featuresTail, faultFeatures);
	vkGetPhysicalDeviceFeatures2(device, &features);
	vkGetPhysicalDeviceProperties2(device, &properties);

	DeviceCapabilities capabilities;
	capabilities.apiVersion = properties.properties.apiVersion;
	capabilities.cpu = properties.properties.deviceType == VK_PHYSICAL_DEVICE_TYPE_CPU;
	capabilities.maxStorageBufferRange = properties.properties.limits.maxStorageBufferRange;
	capabilities.pushDescriptor = features14.pushDescriptor == VK_TRUE;
	capabilities.maintenance5 = features14.maintenance5 == VK_TRUE;
	capabilities.maintenance6 = features14.maintenance6 == VK_TRUE;
	capabilities.dynamicRenderingLocalRead = features14.dynamicRenderingLocalRead == VK_TRUE;
	capabilities.hostImageCopy = features14.hostImageCopy == VK_TRUE;
	capabilities.multiDrawIndirect = features.features.multiDrawIndirect == VK_TRUE;
	capabilities.fragmentStoresAndAtomics = features.features.fragmentStoresAndAtomics == VK_TRUE;
	capabilities.geometryShader = features.features.geometryShader == VK_TRUE;
	capabilities.drawIndirectCount = features12.drawIndirectCount == VK_TRUE;
	capabilities.bufferDeviceAddress = features12.bufferDeviceAddress == VK_TRUE;
	capabilities.descriptorIndexing = features12.descriptorIndexing == VK_TRUE;
	capabilities.samplerFilterMinmax = features12.samplerFilterMinmax == VK_TRUE;
	capabilities.shaderBufferInt64Atomics = features12.shaderBufferInt64Atomics == VK_TRUE;
	capabilities.shaderImageInt64Atomics = imageAtomicFeatures.shaderImageInt64Atomics == VK_TRUE;
	capabilities.meshShader = meshFeatures.meshShader == VK_TRUE;
	capabilities.taskShader = meshFeatures.taskShader == VK_TRUE;
	capabilities.maxMeshOutputVertices = meshProperties.maxMeshOutputVertices;
	capabilities.maxMeshOutputPrimitives = meshProperties.maxMeshOutputPrimitives;
	capabilities.maxMeshWorkGroupInvocations = meshProperties.maxMeshWorkGroupInvocations;
	capabilities.maxPreferredMeshWorkGroupInvocations =
	    meshProperties.maxPreferredMeshWorkGroupInvocations;
	capabilities.maxTaskWorkGroupInvocations = meshProperties.maxTaskWorkGroupInvocations;
	capabilities.maxPreferredTaskWorkGroupInvocations =
	    meshProperties.maxPreferredTaskWorkGroupInvocations;
	capabilities.rayQuery = rayQueryFeatures.rayQuery == VK_TRUE;
	capabilities.accelerationStructure = structureFeatures.accelerationStructure == VK_TRUE;
	capabilities.maxGeometryCount = structureProperties.maxGeometryCount;
	capabilities.maxInstanceCount = structureProperties.maxInstanceCount;
	capabilities.maxPrimitiveCount = structureProperties.maxPrimitiveCount;
	capabilities.minScratchAlignment =
	    structureProperties.minAccelerationStructureScratchOffsetAlignment;
	capabilities.clusterAccelerationStructure = clusterFeatures.clusterAccelerationStructure == VK_TRUE;
	capabilities.maxVerticesPerCluster = clusterProperties.maxVerticesPerCluster;
	capabilities.maxTrianglesPerCluster = clusterProperties.maxTrianglesPerCluster;
	capabilities.micromap = micromapFeatures.micromap == VK_TRUE;
	capabilities.maxOpacitySubdivision = micromapProperties.maxOpacity4StateSubdivisionLevel;
	capabilities.deviceFault = faultFeatures.deviceFault == VK_TRUE;

	const auto attachment = [device](VkFormat format)
	{
		VkFormatProperties properties{};
		vkGetPhysicalDeviceFormatProperties(device, format, &properties);
		return (properties.optimalTilingFeatures & VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT) != 0;
	};
	capabilities.stencilS8 = attachment(VK_FORMAT_S8_UINT);
	capabilities.stencilD24S8 = attachment(VK_FORMAT_D24_UNORM_S8_UINT);
	capabilities.stencilD32S8 = attachment(VK_FORMAT_D32_SFLOAT_S8_UINT);
	return capabilities;
}


DevicePaths ChoosePaths(const DeviceCapabilities &capabilities, const PathSettings &settings)
{
	DevicePaths paths;
	paths.meshlets = Decide(
	    settings.meshlets, "--no-meshlets or render.meshlets",
	    Lacking(
	        {{"meshShader", capabilities.meshShader},
	         {"taskShader", capabilities.taskShader},
	         {"multiDrawIndirect", capabilities.multiDrawIndirect},
	         {"drawIndirectCount", capabilities.drawIndirectCount}}));
	paths.rayTracing = Decide(
	    settings.rayTracing, "--no-ray-tracing or render.rayTracing",
	    Lacking(
	        {{"accelerationStructure", capabilities.accelerationStructure},
	         {"rayQuery", capabilities.rayQuery},
	         {"bufferDeviceAddress", capabilities.bufferDeviceAddress}}));

	// What traces, on the ray tracing path, but on a CPU only where it is asked for.
	const auto traced = [&](const std::optional<bool> &asked, const char *off, const char *on,
	                        const char *path, const PathState &over, PathOff offWith)
	{
		if (capabilities.cpu && !asked && over.off != PathOff::Device)
			return PathState{
			    false, std::format("the device is a CPU, on which {} turns it on", on), PathOff::Cpu};
		return Decide(
		    asked.value_or(true), off, Lacking({{path, over.enabled}}), OffWith(over, offWith));
	};
	constexpr const char *kRayTracingPath = "the ray tracing path";
	paths.rayShadows = traced(
	    settings.rayShadows, "--no-ray-shadows or render.rayShadows", "--ray-shadows", kRayTracingPath,
	    paths.rayTracing, PathOff::RayTracing);
	paths.rayOcclusion = traced(
	    settings.rayOcclusion, "--no-ray-occlusion or render.rayOcclusion", "--ray-occlusion",
	    kRayTracingPath, paths.rayTracing, PathOff::RayTracing);
	paths.rayReflections = traced(
	    settings.rayReflections, "--no-ray-reflections or render.rayReflections", "--ray-reflections",
	    "the ray-traced shadows' path", paths.rayShadows, PathOff::RayShadows);

	// On a CPU too where the shadows it softens are asked for there.
	paths.softShadows = Decide(
	    settings.softShadows, "--soft-shadows or render.softShadows turns it on",
	    Lacking({{"the ray-traced shadows' path", paths.rayShadows.enabled}}),
	    paths.rayShadows.off == PathOff::Cpu ? PathOff::Cpu
	                                         : OffWith(paths.rayShadows, PathOff::RayShadows));

	paths.glossyReflections = Decide(
	    settings.glossyReflections != GlossyReflections::Off,
	    "--glossy-reflections or render.glossyReflections turns it on",
	    Lacking({{"the ray-traced reflections' path", paths.rayReflections.enabled}}),
	    paths.rayReflections.off == PathOff::Cpu
	        ? PathOff::Cpu
	        : OffWith(paths.rayReflections, PathOff::RayReflections));
	paths.glossyLevel = settings.glossyReflections;

	// Attached to the ray tracing path's structures.
	const bool micromaps = capabilities.micromap &&
	                       capabilities.maxOpacitySubdivision >= Geometry::kMostOpacitySubdivision;
	paths.opacityMicromaps = Decide(
	    settings.opacityMicromaps, "--no-opacity-micromaps or render.opacityMicromaps",
	    Lacking(
	        {{"micromap", capabilities.micromap},
	         {"maxOpacity4StateSubdivisionLevel", micromaps},
	         {"the ray tracing path", paths.rayTracing.enabled}}),
	    micromaps ? OffWith(paths.rayTracing, PathOff::RayTracing) : PathOff::Device);

	// Cluster structures are built over the ray tracing path's, so it is off with that one.
	paths.megaGeometry = Decide(
	    settings.megaGeometry, "--no-mega-geometry or render.megaGeometry",
	    Lacking(
	        {{"clusterAccelerationStructure", capabilities.clusterAccelerationStructure},
	         {"the ray tracing path", paths.rayTracing.enabled}}),
	    capabilities.clusterAccelerationStructure ? OffWith(paths.rayTracing, PathOff::RayTracing)
	                                              : PathOff::Device);
	paths.costViews = Decide(
	    true, "",
	    Lacking(
	        {{"fragmentStoresAndAtomics", capabilities.fragmentStoresAndAtomics},
	         {"geometryShader", capabilities.geometryShader}}),
	    PathOff::Device);

	// On a CPU only where it is asked for: each sample is work there, and lavapipe crashes at several
	// with an sRGB image in some versions (docs/faults-of-others.md).
	if (capabilities.cpu && !settings.smoothUi)
		paths.smoothUi = {false, "the device is a CPU, on which --smooth-ui turns it on", PathOff::Cpu};
	else
		paths.smoothUi =
		    Decide(settings.smoothUi.value_or(true), "--no-smooth-ui or render.smoothUi", {});
	paths.uiSamples = paths.smoothUi.enabled ? kUiSamples : VK_SAMPLE_COUNT_1_BIT;
	ChooseUiStencil(capabilities, settings.uiStencil, paths);
	return paths;
}


std::vector<std::string> DescribeCapabilities(
    const DeviceCapabilities &capabilities, const DevicePaths &paths)
{
	const DeviceCapabilities &c = capabilities;
	std::vector<std::string> lines;
	lines.push_back(std::format("Vulkan {}", VersionText(c.apiVersion)));
	lines.push_back(
	    std::format(
	        "Vulkan 1.4 features: pushDescriptor {}, maintenance5 {}, maintenance6 {}, "
	        "dynamicRenderingLocalRead {}, hostImageCopy {}",
	        YesNo(c.pushDescriptor), YesNo(c.maintenance5), YesNo(c.maintenance6),
	        YesNo(c.dynamicRenderingLocalRead), YesNo(c.hostImageCopy)));
	lines.push_back(
	    std::format(
	        "Features: multiDrawIndirect {}, drawIndirectCount {}, bufferDeviceAddress {}, "
	        "descriptorIndexing {}, samplerFilterMinmax {}, shaderBufferInt64Atomics {}, "
	        "shaderImageInt64Atomics {}",
	        YesNo(c.multiDrawIndirect), YesNo(c.drawIndirectCount), YesNo(c.bufferDeviceAddress),
	        YesNo(c.descriptorIndexing), YesNo(c.samplerFilterMinmax),
	        YesNo(c.shaderBufferInt64Atomics), YesNo(c.shaderImageInt64Atomics)));
	lines.push_back(
	    std::format(
	        "Mesh shaders: mesh {}, task {}; at most {} vertices and {} primitives, workgroups of {} "
	        "invocations (preferred {}) for mesh and {} (preferred {}) for task",
	        YesNo(c.meshShader), YesNo(c.taskShader), c.maxMeshOutputVertices,
	        c.maxMeshOutputPrimitives, c.maxMeshWorkGroupInvocations,
	        c.maxPreferredMeshWorkGroupInvocations, c.maxTaskWorkGroupInvocations,
	        c.maxPreferredTaskWorkGroupInvocations));
	lines.push_back(
	    std::format(
	        "Ray tracing: rayQuery {}, accelerationStructure {}; at most {} geometries, {} instances, "
	        "{} "
	        "primitives",
	        YesNo(c.rayQuery), YesNo(c.accelerationStructure), c.maxGeometryCount, c.maxInstanceCount,
	        c.maxPrimitiveCount));
	lines.push_back(
	    std::format(
	        "Cluster acceleration structures: {}; at most {} vertices and {} triangles a cluster",
	        YesNo(c.clusterAccelerationStructure), c.maxVerticesPerCluster, c.maxTrianglesPerCluster));
	lines.push_back(
	    std::format(
	        "Opacity micromaps: {}; at most {} subdivisions", YesNo(c.micromap),
	        c.maxOpacitySubdivision));
	lines.push_back("Path " + PathText("meshlets", paths.meshlets));
	lines.push_back("Path " + PathText("ray tracing", paths.rayTracing));
	lines.push_back("Path " + PathText("ray-traced shadows", paths.rayShadows));
	lines.push_back("Path " + PathText("ray-traced ambient occlusion", paths.rayOcclusion));
	lines.push_back("Path " + PathText("ray-traced reflections", paths.rayReflections));
	lines.push_back("Path " + PathText("soft shadows", paths.softShadows));
	lines.push_back("Path " + PathText("glossy reflections", paths.glossyReflections));
	lines.push_back("Path " + PathText("opacity micromaps", paths.opacityMicromaps));
	lines.push_back("Path " + PathText("mega geometry", paths.megaGeometry));
	lines.push_back("Path " + PathText("views of cost", paths.costViews));
	lines.push_back("Path " + PathText("smooth UI edges", paths.smoothUi));

	const std::array<StencilChoice, kStencilFormats> choices = StencilChoices(c);
	lines.push_back(
	    std::format(
	        "Stencil formats: {} {}, {} {}, {} {}", choices[0].name, YesNo(choices[0].offered),
	        choices[1].name, YesNo(choices[1].offered), choices[2].name, YesNo(choices[2].offered)));
	const auto chosen = std::ranges::find(choices, paths.uiStencil, &StencilChoice::format);
	lines.push_back(
	    std::format(
	        "UI stencil: {}{}", chosen->name,
	        paths.uiStencilWhy.empty() ? "" : ", " + paths.uiStencilWhy));
	return lines;
}
} // namespace Jettison::Render
