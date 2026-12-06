#pragma once

#include <vulkan/vulkan.h>

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "vulkan/DeviceCapabilities.h"
#include "vulkan/Window.h"

// The Vulkan Memory Allocator's handles, declared as it declares them (VK_DEFINE_HANDLE), so this
// header does not carry vk_mem_alloc.h to everything that includes it.
struct VmaAllocator_T;
struct VmaAllocation_T;


namespace Jettison::Render
{
// Inline, not static: this is a header, and a static function gives every translation
// unit that includes it its own copy, seven of which then report it as an unused function.
// What the device says of its fault when it is lost (VK_EXT_device_fault, where it has it), to stderr,
// so a crash report carries the GPU's own account (J106).
void ReportDeviceLost();

inline void check_vk_result(VkResult err)
{
	if (err == 0)
		return;
	fprintf(stderr, "[vulkan] Error: VkResult = %d\n", err);
	if (err == VK_ERROR_DEVICE_LOST)
		ReportDeviceLost();
	if (err < 0)
		abort();
}


struct QueueFamilyIndices
{
	std::optional<uint32_t> graphicsFamily;
	std::optional<uint32_t> presentFamily;

	bool isComplete()
	{
		return graphicsFamily.has_value() && presentFamily.has_value();
	}
};


// Where an allocation lives. Device memory is for what the GPU reads and writes; upload memory is
// host-visible, mapped for the allocation's lifetime and written front to back by the CPU, which
// is what per-frame data and staging copies do; readback memory is host-visible and cached, for
// what the GPU copies out and the CPU reads. VMA picks the memory type for each.
enum class MemoryUse
{
	Device,
	Upload,
	Readback
};

// A buffer and the allocation it is bound to. Empty when the handle is null; DestroyBuffer empties
// it. An upload buffer is mapped from creation to destruction.
struct Buffer
{
	VkBuffer handle{VK_NULL_HANDLE};
	VmaAllocation_T *allocation{nullptr};
	VkDeviceSize size{0};
	void *mapped{nullptr};
};

struct Image
{
	VkImage handle{VK_NULL_HANDLE};
	VmaAllocation_T *allocation{nullptr};
};


struct SwapChainSupportDetails
{
	VkSurfaceCapabilitiesKHR capabilities = {};
	std::vector<VkSurfaceFormatKHR> formats;
	std::vector<VkPresentModeKHR> presentModes;
};


class DeviceContext
{
  public:
	// The Vulkan version the instance asks for, and the one VMA and ImGui are told about. 1.3 for
	// dynamic rendering, which the declared pass list records passes with instead of render pass
	// objects, and for synchronization2, which its barriers are written in; 1.4 because every device
	// with mesh shaders and ray queries reports it, and it makes push descriptors and scalar block
	// layout required (docs/decisions.md, "Vulkan 1.4"). Lavapipe, where the gate runs, has both.
	static constexpr uint32_t kApiVersion = VK_API_VERSION_1_4;

	// The sampled images the texture table holds (MaterialCache), every material texture and model's
	// own image at once. Device choice requires a stage to reach as many in update-after-bind sets;
	// lavapipe and the RTX 5060 Ti reach a million.
	static constexpr uint32_t kTextureTableSize = 4096;

	// The most samples the HDR target is given. Every device supports four for colour and depth
	// attachments (the spec's required minimum), and a 1080p RGBA16F target at eight costs 66 MB
	// more than at four, for an edge quality the resolve barely shows.
	static constexpr VkSampleCountFlagBits kMaxMsaaSamples = VK_SAMPLE_COUNT_4_BIT;

	DeviceContext(std::shared_ptr<Window> pWindow) : m_pWindow{pWindow}
	{
	}

	DeviceContext() = default;

	DeviceContext(const DeviceContext &) = delete;

	DeviceContext &operator=(const DeviceContext &) = delete;

	// Part of the name of the GPU Init is to draw with, in place of the one it would choose
	// (DeviceChoice.h). Before Init.
	void SetRequestedDevice(std::string name)
	{
		m_requestedDevice = std::move(name);
	}

	// Which optional paths the player allows (DeviceCapabilities.h). Before Init.
	void SetPathSettings(const PathSettings &settings)
	{
		m_pathSettings = settings;
	}

	void Init();

	void Destroy();

	VkResult WaitIdle()
	{
		return m_logicalDevice != VK_NULL_HANDLE ? vkDeviceWaitIdle(m_logicalDevice) : VK_SUCCESS;
	}

	// Names a Vulkan object for the validation layer and debug tools. A validation message
	// about "VkBuffer 0x3" identifies a buffer to whoever wrote the code that made it, not to
	// anyone reading a bug report; a name says which of the engine's buffers it is and which
	// image slot. No-ops when VK_EXT_debug_utils is unavailable, which is every release build.
	void SetDebugName(VkBuffer object, const std::string &name) const
	{
		SetObjectName(VK_OBJECT_TYPE_BUFFER, reinterpret_cast<uint64_t>(object), name);
	}

	void SetDebugName(VkImage object, const std::string &name) const
	{
		SetObjectName(VK_OBJECT_TYPE_IMAGE, reinterpret_cast<uint64_t>(object), name);
	}

	void SetDebugName(VkImageView object, const std::string &name) const
	{
		SetObjectName(VK_OBJECT_TYPE_IMAGE_VIEW, reinterpret_cast<uint64_t>(object), name);
	}

	void SetDebugName(VkFramebuffer object, const std::string &name) const
	{
		SetObjectName(VK_OBJECT_TYPE_FRAMEBUFFER, reinterpret_cast<uint64_t>(object), name);
	}

	void SetDebugName(VkPipeline object, const std::string &name) const
	{
		SetObjectName(VK_OBJECT_TYPE_PIPELINE, reinterpret_cast<uint64_t>(object), name);
	}

	void SetDebugName(VkRenderPass object, const std::string &name) const
	{
		SetObjectName(VK_OBJECT_TYPE_RENDER_PASS, reinterpret_cast<uint64_t>(object), name);
	}

	void SetDebugName(VkPipelineLayout object, const std::string &name) const
	{
		SetObjectName(VK_OBJECT_TYPE_PIPELINE_LAYOUT, reinterpret_cast<uint64_t>(object), name);
	}

	void SetDebugName(VkDescriptorPool object, const std::string &name) const
	{
		SetObjectName(VK_OBJECT_TYPE_DESCRIPTOR_POOL, reinterpret_cast<uint64_t>(object), name);
	}

	void SetDebugName(VkDescriptorSet object, const std::string &name) const
	{
		SetObjectName(VK_OBJECT_TYPE_DESCRIPTOR_SET, reinterpret_cast<uint64_t>(object), name);
	}

	void SetDebugName(VkCommandBuffer object, const std::string &name) const
	{
		SetObjectName(VK_OBJECT_TYPE_COMMAND_BUFFER, reinterpret_cast<uint64_t>(object), name);
	}

	void SetDebugName(VkSemaphore object, const std::string &name) const
	{
		SetObjectName(VK_OBJECT_TYPE_SEMAPHORE, reinterpret_cast<uint64_t>(object), name);
	}

	void SetDebugName(VkFence object, const std::string &name) const
	{
		SetObjectName(VK_OBJECT_TYPE_FENCE, reinterpret_cast<uint64_t>(object), name);
	}

	void SetDebugName(VkSampler object, const std::string &name) const
	{
		SetObjectName(VK_OBJECT_TYPE_SAMPLER, reinterpret_cast<uint64_t>(object), name);
	}

	void SetDebugName(VkDeviceMemory object, const std::string &name) const
	{
		SetObjectName(VK_OBJECT_TYPE_DEVICE_MEMORY, reinterpret_cast<uint64_t>(object), name);
	}

	void SetDebugName(VkShaderModule object, const std::string &name) const
	{
		SetObjectName(VK_OBJECT_TYPE_SHADER_MODULE, reinterpret_cast<uint64_t>(object), name);
	}

	void SetDebugName(VkDescriptorSetLayout object, const std::string &name) const
	{
		SetObjectName(VK_OBJECT_TYPE_DESCRIPTOR_SET_LAYOUT, reinterpret_cast<uint64_t>(object), name);
	}

	void SetDebugName(VkQueryPool object, const std::string &name) const
	{
		SetObjectName(VK_OBJECT_TYPE_QUERY_POOL, reinterpret_cast<uint64_t>(object), name);
	}

	// Marks a labelled region of a command buffer, so a layer message raised while a command
	// is executing names the frame region it came from. No-ops without the extension.
	void BeginDebugLabel(VkCommandBuffer commandBuffer, const std::string &name) const;

	void EndDebugLabel(VkCommandBuffer commandBuffer) const;

	// vkCmdDrawMeshTasksEXT, which the meshlet path's draws record; only with that path enabled.
	void DrawMeshTasks(VkCommandBuffer commandBuffer, uint32_t x, uint32_t y) const;

	// Wait for the device to return sensible values for the window size after a resize event.
	void WaitOnWindowResized() const;

	inline VkPhysicalDevice GetPhysicalDevice() const
	{
		return m_physicalDevice;
	}

	inline VkDevice GetLogicalDevice() const
	{
		return m_logicalDevice;
	}

	inline VkInstance GetInstance() const
	{
		return m_instance;
	}

	inline VkSampleCountFlagBits GetMsaaSamples() const
	{
		return m_msaaSamples;
	}

	// Whether textures go to the device block-compressed: BC enabled, BC7 sampled and filtered, and
	// the device not a CPU, which decodes it in software at every fetch.
	inline bool HasBlockCompression() const
	{
		return m_blockCompression;
	}

	// Whether the device is a CPU (lavapipe), which filters in software: the material sampler takes
	// no anisotropy on one (MaterialAnisotropy).
	inline bool IsCpu() const
	{
		return m_cpu;
	}

	// Writes the device's account of its fault to stderr: its description, the addresses it names and
	// its vendor's codes; or that it has none to give.
	void ReportFault() const;

	// The most anisotropy the material sampler filters with (MaterialCache): kMaterialAnisotropy, or 1
	// on a CPU, which takes each anisotropic tap in software.
	float MaterialAnisotropy() const;

	// What the chosen device offers, read once and logged when it was chosen, and which optional
	// paths that and the player's settings leave on; the device is made with what an enabled path
	// needs.
	const DeviceCapabilities &Capabilities() const
	{
		return m_capabilities;
	}

	const DevicePaths &Paths() const
	{
		return m_paths;
	}

	// The physical device's name, for a report of what a measurement ran on.
	const std::string &GetDeviceName() const
	{
		return m_deviceName;
	}

	inline VkQueue GetGraphicsQueue() const
	{
		return m_graphicsQueue;
	}

	inline uint32_t GetGraphicsQueueIndex() const
	{
		return m_graphicsQueueIndex;
	}

	inline VkQueue GetPresentQueue() const
	{
		return m_presentQueue;
	}

	inline uint32_t GetPresentQueueIndex() const
	{
		return m_presentQueueIndex;
	}

	inline std::shared_ptr<Window> GetWindow() const
	{
		return m_pWindow;
	}

	// The depth target's format, a float depth and a stencil (D32_SFLOAT_S8_UINT), rendered into and
	// sampled. Throws when the device does not have it.
	VkFormat FindDepthFormat();

	// A depth format that can be rendered into and then sampled with a filtered comparison, as the
	// sun's shadow maps are. Throws when the device has none.
	VkFormat FindShadowFormat();

	// The UI stencil's format, as ChoosePaths chose it: the stencil alone where the device has it
	// (S8_UINT), else one beside a depth, unless --ui-stencil forced another. After Init.
	VkFormat FindStencilFormat() const;

	// Every buffer and image the engine allocates goes through these, and through VMA: one
	// allocator per device, sub-allocating from large blocks where vkAllocateMemory would make
	// each its own allocation against a driver limit of as few as 4096. The name goes to the
	// object and to its allocation, so a leak reported at teardown says what leaked. minAlignment, a
	// power of two or 0, is the least alignment of the buffer's start beyond what the device asks, for
	// a shader that reads it by address at an alignment it declares (VMA's own minimum is 1).
	Buffer CreateBuffer(
	    VkDeviceSize size, VkBufferUsageFlags usage, MemoryUse memory, const std::string &name,
	    VkDeviceSize minAlignment = 0);

	void DestroyBuffer(Buffer &buffer);

	// How many buffers and images are live, as the allocator counts them: what a test compares before
	// and after work that has to give back all it made.
	std::uint32_t LiveAllocations() const;

	// Copies into an upload buffer and flushes the range, which memory that is not host-coherent
	// needs before the device may read it; on coherent memory the flush does nothing.
	void WriteBuffer(
	    const Buffer &buffer, const void *data, VkDeviceSize size, VkDeviceSize offset = 0);

	// Copies out of a readback buffer, after invalidating the range, which memory that is not
	// host-coherent needs before the CPU may see what the device wrote. The device's writes have to
	// have been made available to the host first: a barrier to the host stage, and a fence.
	void ReadBuffer(const Buffer &buffer, void *data, VkDeviceSize size, VkDeviceSize offset = 0);

	// A device-local buffer holding the bytes given, filled through a staging buffer that is gone
	// by the time this returns; minAlignment as CreateBuffer's.
	Buffer CreateDeviceBuffer(
	    const void *data, VkDeviceSize size, VkBufferUsageFlags usage, const std::string &name,
	    VkDeviceSize minAlignment = 0);

	// Where a buffer made with VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT is on the device, for a
	// shader that reads it by address.
	VkDeviceAddress GetBufferAddress(const Buffer &buffer) const;

	void CopyBuffer(VkBuffer srcBuffer, VkBuffer dstBuffer, VkDeviceSize size);

	// Each region copied after the work queued before it, the queue waited on, and the writes made
	// visible to what reads the buffer after.
	void CopyBuffer(VkBuffer srcBuffer, VkBuffer dstBuffer, std::span<const VkBufferCopy> regions);

	void CopyBufferToImage(VkBuffer buffer, VkImage image, uint32_t width, uint32_t height);

	VkCommandBuffer BeginSingleTimeCommands();

	void EndSingleTimeCommands(VkCommandBuffer commandBuffer);

	void TransitionImageLayout(
	    VkImage image, VkFormat format, VkImageLayout oldLayout, VkImageLayout newLayout,
	    uint32_t mipLevels);

	// A device-local 2D image. Attachments get memory of their own (VMA's dedicated allocation),
	// as drivers prefer for render targets.
	Image CreateImage(
	    uint32_t width, uint32_t height, uint32_t mipLevels, VkSampleCountFlagBits numSamples,
	    VkFormat format, VkImageTiling tiling, VkImageUsageFlags usage, const std::string &name);

	// A device-local cube map: six square layers, in Vulkan's face order (+X, -X, +Y, -Y, +Z, -Z).
	Image CreateCubeImage(
	    uint32_t size, uint32_t mipLevels, VkFormat format, VkImageUsageFlags usage,
	    const std::string &name);

	// A device-local 2D array image, one level, single-sampled: the sun's shadow cascades.
	Image CreateArrayImage(
	    uint32_t width, uint32_t height, uint32_t layers, VkFormat format, VkImageUsageFlags usage,
	    const std::string &name);

	// A device-local 3D image, one level, single-sampled, a cube of texels: a colour grade's table.
	Image CreateVolumeImage(
	    uint32_t size, VkFormat format, VkImageUsageFlags usage, const std::string &name);

	void DestroyImage(Image &image);

	VkImageView CreateImageView(
	    VkImage image, VkFormat format, VkImageAspectFlags aspectFlags, uint32_t mipLevels);

	// A view of any part of an image: a cube, or one level of one face to render into.
	VkImageView CreateImageView(
	    VkImage image, VkFormat format, VkImageViewType viewType, const VkImageSubresourceRange &range);

	VkShaderModule CreateShaderModule(std::span<const std::byte> code, const std::string &name);

	VkSurfaceKHR GetSurface() const
	{
		return m_surface;
	}

	VkCommandPool GetCommandPool() const
	{
		return m_commandPool;
	}

	SwapChainSupportDetails QuerySwapChainSupport(VkPhysicalDevice device);

	// True when the debug messenger is live, i.e. validation layers and VK_EXT_debug_utils
	// are both in play, which is the debug build. Callers use it to make a run that has to be
	// silent (the headless smoke test) check that nothing reported anything.
	bool DebugUtilsActive() const
	{
		return m_debugUtilsActive;
	}

	QueueFamilyIndices FindQueueFamilies(VkPhysicalDevice m_device);

	VkSurfaceFormatKHR FindSupportedSurfaceFormat(
	    const std::vector<VkFormat> &candidates, VkColorSpaceKHR requestedColourSpace);

	// The first of the candidates the surface offers, or else FIFO, which every surface has.
	VkPresentModeKHR FindSupportedPresentMode(const std::vector<VkPresentModeKHR> candidates);

  private:
	bool CheckValidationLayerSupport();

	void CreateInstance();

	void CreateSurface();

	bool CheckDeviceExtensionSupport(VkPhysicalDevice device);

	// Why the device cannot be drawn with, or empty when it can.
	std::string Unsuitable(VkPhysicalDevice device);

	// Whether a monitor is connected to the device's DRM card, when it says which card it is.
	std::optional<bool> DrivesDisplay(VkPhysicalDevice device);

	// The device to draw with, of those the instance lists (DeviceChoice.h), each one and the choice
	// logged.
	void PickPhysicalDevice();

	void CreateLogicalDevice();

	void CreateAllocator();

	// Reports every allocation still live, as a validation error would be reported, then
	// destroys the allocator: a leak fails the headless render test, which reads that stream.
	void DestroyAllocator();

	bool HasStencilComponent(VkFormat format);

	VkSampleCountFlagBits GetMaxUsableSampleCount();

	VkFormat FindSupportedFormat(
	    const std::vector<VkFormat> &candidates, VkImageTiling tiling, VkFormatFeatureFlags features);

	void CreateCommandPool();

	// Whether the loader (or, given one, the layer) offers the instance extension.
	bool HasInstanceExtension(const char *name, const char *layer = nullptr) const;

	static VKAPI_ATTR VkBool32 VKAPI_CALL DebugUtilsCallback(
	    VkDebugUtilsMessageSeverityFlagBitsEXT severity, VkDebugUtilsMessageTypeFlagsEXT types,
	    const VkDebugUtilsMessengerCallbackDataEXT *pData, void *pUserData);

	void SetObjectName(VkObjectType type, uint64_t handle, const std::string &name) const;

	std::shared_ptr<Window> m_pWindow{nullptr};

	VkInstance m_instance{VK_NULL_HANDLE};

	VkPhysicalDevice m_physicalDevice{VK_NULL_HANDLE};

	VkDevice m_logicalDevice{VK_NULL_HANDLE};

	VkQueue m_graphicsQueue{VK_NULL_HANDLE};

	uint32_t m_graphicsQueueIndex{std::numeric_limits<uint32_t>::max()};

	VkQueue m_presentQueue{VK_NULL_HANDLE};

	uint32_t m_presentQueueIndex{std::numeric_limits<uint32_t>::max()};

	VkSampleCountFlagBits m_msaaSamples{VK_SAMPLE_COUNT_1_BIT};
	std::string m_deviceName;
	std::string m_requestedDevice;
	PathSettings m_pathSettings;
	DeviceCapabilities m_capabilities;
	DevicePaths m_paths;
	bool m_blockCompression{false};
	bool m_cpu{false};

	VkSurfaceKHR m_surface{VK_NULL_HANDLE};

	VkCommandPool m_commandPool{VK_NULL_HANDLE};

	VmaAllocator_T *m_allocator{nullptr};

	VkDebugUtilsMessengerEXT m_debugMessenger{VK_NULL_HANDLE};
	PFN_vkDestroyDebugUtilsMessengerEXT m_pfnDestroyDebugUtilsMessenger{nullptr};
	PFN_vkSetDebugUtilsObjectNameEXT m_pfnSetDebugUtilsObjectName{nullptr};
	PFN_vkCmdBeginDebugUtilsLabelEXT m_pfnCmdBeginDebugLabel{nullptr};
	PFN_vkCmdEndDebugUtilsLabelEXT m_pfnCmdEndDebugLabel{nullptr};
	bool m_debugUtilsActive{false};
	PFN_vkCmdDrawMeshTasksEXT m_pfnCmdDrawMeshTasks{nullptr};
	// VK_EXT_device_fault's query, where the device has it, for ReportDeviceLost.
	PFN_vkGetDeviceFaultInfoEXT m_pfnGetDeviceFaultInfo{nullptr};
};
} // namespace Jettison::Render
