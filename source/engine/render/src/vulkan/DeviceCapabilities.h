#pragma once

#include <vulkan/vulkan.h>

#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include <jettison/render/PathSettings.h>

namespace Jettison::Render
{
// What the device offers beyond what the engine requires of every device (DeviceContext::Unsuitable),
// read once when the device is chosen. Each optional path asks this table and nothing else
// (docs/dense-geometry-and-ray-tracing.md, "Device capabilities and paths").
// A feature that needs an extension the device does not list is false, and so are its limits zero.
struct DeviceCapabilities
{
	// VkPhysicalDeviceProperties::apiVersion, VK_MAKE_API_VERSION's encoding.
	std::uint32_t apiVersion{0};

	// A software driver, as lavapipe is, for which an effect may be off by default.
	bool cpu{false};

	// What Vulkan 1.4 makes required (VkPhysicalDeviceVulkan14Features), read so the log shows the
	// device keeps the promise.
	bool pushDescriptor{false};
	bool maintenance5{false};
	bool maintenance6{false};
	bool dynamicRenderingLocalRead{false};
	bool hostImageCopy{false};

	// Optional in every version: the core features, and the 1.2 ones, the paths build on.
	bool multiDrawIndirect{false};
	bool drawIndirectCount{false};
	bool bufferDeviceAddress{false};
	bool descriptorIndexing{false};
	bool samplerFilterMinmax{false};

	// 64-bit atomics: the storage buffer form (1.2), and the image form
	// (VK_EXT_shader_image_atomic_int64).
	bool shaderBufferInt64Atomics{false};
	bool shaderImageInt64Atomics{false};

	// VK_EXT_mesh_shader, and the limits the meshlet size and the mesh shader's group are chosen from.
	bool meshShader{false};
	bool taskShader{false};
	std::uint32_t maxMeshOutputVertices{0};
	std::uint32_t maxMeshOutputPrimitives{0};
	std::uint32_t maxMeshWorkGroupInvocations{0};
	std::uint32_t maxPreferredMeshWorkGroupInvocations{0};
	std::uint32_t maxTaskWorkGroupInvocations{0};
	std::uint32_t maxPreferredTaskWorkGroupInvocations{0};

	// VK_KHR_ray_query and VK_KHR_acceleration_structure, and the structure's limits.
	bool rayQuery{false};
	bool accelerationStructure{false};
	std::uint64_t maxGeometryCount{0};
	std::uint64_t maxInstanceCount{0};
	std::uint64_t maxPrimitiveCount{0};
	std::uint32_t minScratchAlignment{0};

	// VK_NV_cluster_acceleration_structure (Mega Geometry), and the size of a cluster it builds.
	bool clusterAccelerationStructure{false};
	std::uint32_t maxVerticesPerCluster{0};
	std::uint32_t maxTrianglesPerCluster{0};

	// VK_EXT_device_fault's deviceFault: the device's account of a fault when it is lost.
	bool deviceFault{false};

	// Each stencil format as an attachment with optimal tiling: S8_UINT, D24_UNORM_S8_UINT and
	// D32_SFLOAT_S8_UINT, in the order the UI's stencil prefers them: the stencil alone, which is
	// optional in Vulkan, then one beside a depth, of which the specification gives every device at
	// least one.
	bool stencilS8{false};
	bool stencilD24S8{false};
	bool stencilD32S8{false};
};

// The device extensions the device lists. Throws std::runtime_error when the device will not say.
std::vector<VkExtensionProperties> DeviceExtensions(VkPhysicalDevice device);

// Whether the list has the extension.
bool Lists(std::span<const VkExtensionProperties> extensions, std::string_view name);

// Asks the device what it offers. The device is at Vulkan 1.4, as the chosen one is.
DeviceCapabilities ReadCapabilities(VkPhysicalDevice device);


// Whether a path runs, and when it does not, why: what the device lacks, or that the player turned
// it off.
struct PathState
{
	bool enabled{false};
	std::string why;
};


struct DevicePaths
{
	// Mesh and task shaders drawing clusters of triangles; the indexed path without.
	PathState meshlets;

	// Ray queries over acceleration structures; the screen-space and cascaded effects without.
	PathState rayTracing;

	// The sun's and the local lights' shadows by rays, on the ray tracing path; the cascades and none
	// without.
	PathState rayShadows;

	// Ambient occlusion by rays, on the ray tracing path; from the screen's depth without.
	PathState rayOcclusion;

	// What smooth surfaces mirror by rays, on the ray-traced shadows' path, whose programs trace it;
	// the environment's cube without.
	PathState rayReflections;

	// Cluster acceleration structures, built on the ray tracing path's structures; plain
	// bottom-level structures without.
	PathState megaGeometry;

	// The game UI's clip mask's stencil, and why it is not the first the device could have, if it is
	// not.
	VkFormat uiStencil{VK_FORMAT_S8_UINT};
	std::string uiStencilWhy;
};

// Each path's state, from what the device offers and what the player allows. Throws
// std::runtime_error for a forced UI stencil that names no format or one the device lacks, and for a
// device with no stencil format, which the specification rules out.
DevicePaths ChoosePaths(const DeviceCapabilities &capabilities, const PathSettings &settings);

// The table and the paths as the lines the log carries at start-up, one fact or group to a line.
std::vector<std::string> DescribeCapabilities(
    const DeviceCapabilities &capabilities, const DevicePaths &paths);
} // namespace Jettison::Render
