#pragma once

#include <vulkan/vulkan.h>

#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <optional>
#include <source_location>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include <jettison/core/Bytes.h>
#include <jettison/profile/FrameEvents.h>
#include <jettison/render/DisplayState.h>

#include "vulkan/DeviceCapabilities.h"
#include "vulkan/Owned.h"
#include "vulkan/Window.h"

// The Vulkan Memory Allocator's handles, declared as it declares them (VK_DEFINE_HANDLE), so this
// header does not carry vk_mem_alloc.h to everything that includes it.
struct VmaAllocator_T;
struct VmaAllocation_T;


namespace Jettison::Render
{
// Ends the run where the result is a failure, with a crash report that says what call failed and where,
// the card and its driver, and, where the device was lost, its own account of the fault
// (VK_EXT_device_fault, J106). The log has the same. A result that is neither is a warning.
void check_vk_result(
    VkResult err, std::string_view call = "a Vulkan call",
    const std::source_location &where = std::source_location::current());


// Throws std::runtime_error naming the call unless it succeeded, for one whose failure leaves nothing
// safe to go on with; a lost device is reported and ends the run (check_vk_result).
void RequireSuccess(
    VkResult result, std::string_view call,
    const std::source_location &where = std::source_location::current());


// The frame's colour targets: the scene in HDR; and the depth prepass's view-space
// normals, from [-1, 1] to [0, 1], and its object IDs as whole numbers in a float
// (render/PostProcess.h).
inline constexpr VkFormat kHdrFormat = VK_FORMAT_R16G16B16A16_SFLOAT;
inline constexpr VkFormat kNormalFormat = VK_FORMAT_A2B10G10R10_UNORM_PACK32;
inline constexpr VkFormat kObjectIdFormat = VK_FORMAT_R32_SFLOAT;

// How far each pixel moved over the last frame (temporal.glsl's MotionOf).
inline constexpr VkFormat kMotionFormat = VK_FORMAT_R16G16B16A16_SFLOAT;

// The kind of the events round a wait for the device (Profile::ScopedEvent).
inline constexpr std::string_view kDeviceWaits{"device waits"};

// What a device draws the frame into: a float depth with a stencil, rendered into and sampled; a depth
// for the sun's shadow maps, sampled with a filtered comparison.
struct FrameTargets
{
	VkFormat depth{VK_FORMAT_UNDEFINED};
	VkFormat shadow{VK_FORMAT_UNDEFINED};
};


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

// A buffer and the allocation it is bound to, both freed by its destructor, through the allocator
// that made them; empty when the handle is null, and assigning one frees what it held. An upload
// buffer is mapped from creation to destruction.
struct Buffer
{
	Buffer() = default;

	Buffer(Buffer &&other) noexcept;

	Buffer &operator=(Buffer &&other) noexcept;

	Buffer(const Buffer &) = delete;

	Buffer &operator=(const Buffer &) = delete;

	~Buffer();

	VkBuffer handle{VK_NULL_HANDLE};
	VmaAllocation_T *allocation{nullptr};
	VkDeviceSize size{0};
	void *mapped{nullptr};
	VmaAllocator_T *allocator{nullptr};
};

// An image and its allocation, owned as Buffer owns a buffer.
struct Image
{
	Image() = default;

	Image(Image &&other) noexcept;

	Image &operator=(Image &&other) noexcept;

	Image(const Image &) = delete;

	Image &operator=(const Image &) = delete;

	~Image();

	VkImage handle{VK_NULL_HANDLE};
	VmaAllocation_T *allocation{nullptr};
	VmaAllocator_T *allocator{nullptr};
};


struct SwapChainSupportDetails
{
	VkSurfaceCapabilitiesKHR capabilities = {};
	std::vector<VkSurfaceFormatKHR> formats;
	std::vector<VkPresentModeKHR> presentModes;
};


// The object type of each handle DeviceContext::SetDebugName names.
template <typename Handle> constexpr VkObjectType kObjectType = VK_OBJECT_TYPE_UNKNOWN;
template <> inline constexpr VkObjectType kObjectType<VkBuffer> = VK_OBJECT_TYPE_BUFFER;
template <> inline constexpr VkObjectType kObjectType<VkImage> = VK_OBJECT_TYPE_IMAGE;
template <> inline constexpr VkObjectType kObjectType<VkImageView> = VK_OBJECT_TYPE_IMAGE_VIEW;
template <> inline constexpr VkObjectType kObjectType<VkPipeline> = VK_OBJECT_TYPE_PIPELINE;
template <>
inline constexpr VkObjectType kObjectType<VkPipelineLayout> = VK_OBJECT_TYPE_PIPELINE_LAYOUT;
template <>
inline constexpr VkObjectType kObjectType<VkDescriptorPool> = VK_OBJECT_TYPE_DESCRIPTOR_POOL;
template <> inline constexpr VkObjectType kObjectType<VkDescriptorSet> = VK_OBJECT_TYPE_DESCRIPTOR_SET;
template <> inline constexpr VkObjectType kObjectType<VkCommandBuffer> = VK_OBJECT_TYPE_COMMAND_BUFFER;
template <> inline constexpr VkObjectType kObjectType<VkSemaphore> = VK_OBJECT_TYPE_SEMAPHORE;
template <> inline constexpr VkObjectType kObjectType<VkFence> = VK_OBJECT_TYPE_FENCE;
template <> inline constexpr VkObjectType kObjectType<VkSampler> = VK_OBJECT_TYPE_SAMPLER;
template <> inline constexpr VkObjectType kObjectType<VkShaderModule> = VK_OBJECT_TYPE_SHADER_MODULE;
template <>
inline constexpr VkObjectType kObjectType<VkDescriptorSetLayout> = VK_OBJECT_TYPE_DESCRIPTOR_SET_LAYOUT;
template <> inline constexpr VkObjectType kObjectType<VkQueryPool> = VK_OBJECT_TYPE_QUERY_POOL;
template <>
inline constexpr VkObjectType kObjectType<VkAccelerationStructureKHR> =
    VK_OBJECT_TYPE_ACCELERATION_STRUCTURE_KHR;
template <> inline constexpr VkObjectType kObjectType<VkMicromapEXT> = VK_OBJECT_TYPE_MICROMAP_EXT;


// VK_KHR_acceleration_structure's commands, each null unless the ray-tracing path is on.
struct StructureCommands
{
	PFN_vkCreateAccelerationStructureKHR create{nullptr};
	PFN_vkDestroyAccelerationStructureKHR destroy{nullptr};
	PFN_vkGetAccelerationStructureBuildSizesKHR buildSizes{nullptr};
	PFN_vkGetAccelerationStructureDeviceAddressKHR address{nullptr};
	PFN_vkCmdBuildAccelerationStructuresKHR build{nullptr};
	PFN_vkCmdWriteAccelerationStructuresPropertiesKHR writeProperties{nullptr};
	PFN_vkCmdCopyAccelerationStructureKHR copy{nullptr};
};

// VK_EXT_opacity_micromap's, each null where the path is off (RenderPaths::opacityMicromaps).
struct MicromapCommands
{
	PFN_vkCreateMicromapEXT create{nullptr};
	PFN_vkDestroyMicromapEXT destroy{nullptr};
	PFN_vkGetMicromapBuildSizesEXT buildSizes{nullptr};
	PFN_vkCmdBuildMicromapsEXT build{nullptr};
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

	// The bytes that may wait for the next submission (Ahead), a best guess: many times what a
	// frame that travels brings in.
	static constexpr VkDeviceSize kMostAhead = 64 * Core::kMebibyte;

	DeviceContext(std::shared_ptr<Window> pWindow) : m_pWindow{pWindow}
	{
	}

	// Waits for nothing: what was made on the device is gone, and its owners waited on the fences of
	// the work that read it, before this runs.
	~DeviceContext();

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

	VkResult WaitIdle()
	{
		const Profile::ScopedEvent event{kDeviceWaits, "the device idle"};
		return m_logicalDevice != VK_NULL_HANDLE ? vkDeviceWaitIdle(m_logicalDevice) : VK_SUCCESS;
	}

	// Names a Vulkan object for the validation layer and debug tools. A validation message
	// about "VkBuffer 0x3" identifies a buffer to whoever wrote the code that made it, not to
	// anyone reading a bug report; a name says which of the engine's buffers it is and which
	// image slot. No-ops when VK_EXT_debug_utils is unavailable, which is every release build.
	template <typename Handle> void SetDebugName(Handle object, const std::string &name) const
	{
		static_assert(
		    kObjectType<Handle> != VK_OBJECT_TYPE_UNKNOWN, "a handle kObjectType has no type for");
		SetObjectName(kObjectType<Handle>, reinterpret_cast<uint64_t>(object), name);
	}

	template <typename Handle>
	void SetDebugName(const Owned<Handle> &object, const std::string &name) const
	{
		SetDebugName(static_cast<Handle>(object), name);
	}

	// Marks a labelled region of a command buffer, so a layer message raised while a command
	// is executing names the frame region it came from. No-ops without the extension.
	void BeginDebugLabel(VkCommandBuffer commandBuffer, const std::string &name) const;

	void EndDebugLabel(VkCommandBuffer commandBuffer) const;

	// vkCmdDrawMeshTasksEXT, which the meshlet path's draws record; only with that path enabled.
	void DrawMeshTasks(VkCommandBuffer commandBuffer, uint32_t x, uint32_t y) const;

	// vkCmdDrawMeshTasksIndirectEXT, of one draw.
	void DrawMeshTasksIndirect(
	    VkCommandBuffer commandBuffer, VkBuffer buffer, VkDeviceSize offset) const;

	// Waits, after a resize, while the window's framebuffer has no size (a minimized window) and the
	// window is not asked to close, then for the device to be idle. True when the framebuffer has a
	// size, false when the close came first: the swapchain is left as it was for the frame loop to
	// leave. Throws std::runtime_error when the device cannot go idle; a lost one is reported and ends
	// the run (check_vk_result).
	[[nodiscard]] bool WaitOnWindowResized() const;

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

	const FrameTargets &Targets() const
	{
		return m_targets;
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

	// The card and its driver, as a line.
	std::string DescribeDriver() const;

	// The lost device's account of its fault: its description, the addresses it names and its vendor's
	// codes, a line each; or that it has none to give.
	std::string DescribeFault() const;

	// The most anisotropy the material sampler filters with (MaterialCache): kMaterialAnisotropy, or 1
	// on a CPU, which takes each anisotropic tap in software.
	float MaterialAnisotropy() const;

	// Which optional paths the device and the player's settings leave on; the device is made with
	// what an enabled path needs.
	const DevicePaths &Paths() const
	{
		return m_paths;
	}

	// The largest heap of the device's own memory, in bytes.
	std::uint64_t LocalMemory() const;

	// The most one buffer, with memory of its own, can hold, in bytes.
	std::uint64_t LargestBuffer() const;

	// What the chosen device offers, as the paths were decided from it.
	const DeviceCapabilities &Capabilities() const
	{
		return m_capabilities;
	}

	const StructureCommands &Structures() const
	{
		return m_structures;
	}

	const MicromapCommands &Micromaps() const
	{
		return m_micromaps;
	}

	// What a buffer that acceleration structures are built from, and a hit's surface is fetched from
	// by its address, is made with besides its own usage: none where the ray-tracing path is off.
	VkBufferUsageFlags StructureInputUsage() const
	{
		return m_paths.rayTracing.enabled
		           ? VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_BUILD_INPUT_READ_ONLY_BIT_KHR |
		                 VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT
		           : 0;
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

	// The families its queues are of, one or two.
	const QueueFamilyIndices &QueueFamilies() const
	{
		return m_queueFamilies;
	}

	inline VkQueue GetPresentQueue() const
	{
		return m_presentQueue;
	}

	inline std::shared_ptr<Window> GetWindow() const
	{
		return m_pWindow;
	}

	// Every buffer and image the engine allocates goes through these, and through VMA: one
	// allocator per device, sub-allocating from large blocks where vkAllocateMemory would make
	// each its own allocation against a driver limit of as few as 4096. The name goes to the
	// object and to its allocation, so a leak reported at teardown says what leaked. minAlignment, a
	// power of two or 0, is the least alignment of the buffer's start beyond what the device asks, for
	// a shader that reads it by address at an alignment it declares (VMA's own minimum is 1).
	Buffer CreateBuffer(
	    VkDeviceSize size, VkBufferUsageFlags usage, MemoryUse memory, const std::string &name,
	    VkDeviceSize minAlignment = 0);

	// How many buffers and images are live, as the allocator counts them: what a test compares before
	// and after work that has to give back all it made.
	std::uint32_t LiveAllocations() const;

	// Copies into an upload buffer and flushes the range, which memory that is not host-coherent
	// needs before the device may read it; on coherent memory the flush does nothing. Several threads
	// may write one buffer at once, each a range of its own.
	void WriteBuffer(
	    const Buffer &buffer, const void *data, VkDeviceSize size, VkDeviceSize offset = 0);

	// Copies out of a readback buffer, after invalidating the range, which memory that is not
	// host-coherent needs before the CPU may see what the device wrote. The device's writes have to
	// have been made available to the host first: a barrier to the host stage, and a fence.
	void ReadBuffer(const Buffer &buffer, void *data, VkDeviceSize size, VkDeviceSize offset = 0);

	// A device-local buffer holding the bytes given, as CreateDeviceBuffers' are; minAlignment as
	// CreateBuffer's.
	Buffer CreateDeviceBuffer(
	    const void *data, VkDeviceSize size, VkBufferUsageFlags usage, const std::string &name,
	    VkDeviceSize minAlignment = 0);

	// The bytes of one of CreateDeviceBuffers' buffers, and how it is made, as CreateDeviceBuffer's.
	struct DeviceBufferData
	{
		const void *data{nullptr};
		VkDeviceSize size{0};
		VkBufferUsageFlags usage{0};
		std::string name;
		VkDeviceSize minAlignment{0};
	};

	// Device-local buffers holding the bytes given, in order, once the next submission begins (Ahead),
	// filled through one staging buffer; none is left made where any fails.
	std::vector<Buffer> CreateDeviceBuffers(std::span<const DeviceBufferData> buffers);

	// Where a buffer made with VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT is on the device, for a
	// shader that reads it by address.
	VkDeviceAddress GetBufferAddress(const Buffer &buffer) const;

	void CopyBuffer(Buffer staging, VkBuffer dstBuffer, std::span<const VkBufferCopy> regions);

	// Each region of the staging buffer copied ahead of the next submission (Ahead) to its buffer,
	// after the work queued before it, and the writes made visible to what reads the buffers after.
	void CopyBuffers(Buffer staging, std::span<const std::pair<VkBuffer, VkBufferCopy>> copies);

	// The commands to run ahead of the next submission, a frame's or EndSingleTimeCommands', to record
	// into: nothing waits for them, nor are they a submission of their own, either of which holds up a
	// frame that brings much in. What they name is freed no sooner than a frame submitted with them is
	// done, or Finish has returned.
	VkCommandBuffer Ahead();

	// The same, with a buffer only they read, freed once they are done. Where it would be past
	// kMostAhead of them, those before it are submitted and waited for first: a scene that loads whole
	// would hold all of it a second time. Throws before it gives any to record into, so that what they
	// are to name can be freed.
	VkCommandBuffer Ahead(Buffer kept);

	// Those recorded, ended and in order, for a frame to submit before its own and keep until it is
	// done; none where nothing was. More than one where a submission was refused.
	struct AheadCommands
	{
		std::vector<Owned<VkCommandBuffer>> commandBuffers;
		std::vector<Buffer> kept;
		VkDeviceSize bytes{0};
	};
	AheadCommands TakeAhead();

	// A command buffer for work done at once, freed when it goes: recorded, then given to
	// EndSingleTimeCommands, which submits it and waits for the queue.
	Owned<VkCommandBuffer> BeginSingleTimeCommands();

	// Throws where the device refuses it, and what was ahead of it is then ahead of the next.
	void EndSingleTimeCommands(Owned<VkCommandBuffer> commandBuffer);

	// Submits what is ahead with no frame to go with, if anything is, and waits for the queue.
	void Finish();

	// A device-local 2D image. Attachments get memory of their own (VMA's dedicated allocation),
	// as drivers prefer for render targets.
	Image CreateImage(
	    uint32_t width, uint32_t height, uint32_t mipLevels, VkFormat format, VkImageTiling tiling,
	    VkImageUsageFlags usage, const std::string &name);

	// A device-local cube map: six square layers, in Vulkan's face order (+X, -X, +Y, -Y, +Z, -Z).
	Image CreateCubeImage(
	    uint32_t size, uint32_t mipLevels, VkFormat format, VkImageUsageFlags usage,
	    const std::string &name);

	// A device-local 2D array image: the sun's shadow cascades.
	Image CreateArrayImage(
	    uint32_t width, uint32_t height, uint32_t layers, VkFormat format, VkImageUsageFlags usage,
	    const std::string &name, uint32_t mipLevels = 1);

	// A device-local 3D image, one level, single-sampled: a colour grade's table, a grid of light.
	Image CreateVolumeImage(
	    VkExtent3D size, VkFormat format, VkImageUsageFlags usage, const std::string &name);

	Owned<VkImageView> CreateImageView(
	    VkImage image, VkFormat format, VkImageAspectFlags aspectFlags, uint32_t mipLevels);

	// A view of any part of an image: a cube, or one level of one face to render into.
	Owned<VkImageView> CreateImageView(
	    VkImage image, VkFormat format, VkImageViewType viewType, const VkImageSubresourceRange &range);

	Owned<VkShaderModule> CreateShaderModule(std::span<const std::byte> code, const std::string &name);

	VkSurfaceKHR GetSurface() const
	{
		return m_surface;
	}

	VkCommandPool GetCommandPool() const
	{
		return m_commandPool;
	}

	// What the surface offers the device. Throws std::runtime_error when the surface will not say.
	SwapChainSupportDetails QuerySwapChainSupport(VkPhysicalDevice device);

	// True when the debug messenger is live, i.e. validation layers and VK_EXT_debug_utils
	// are both in play, which is the debug build. Callers use it to make a run that has to be
	// silent (the headless smoke test) check that nothing reported anything.
	bool DebugUtilsActive() const
	{
		return m_debugUtilsActive;
	}

  private:
	// Throws std::runtime_error when the surface will not say whether a family can present to it.
	QueueFamilyIndices FindQueueFamilies(VkPhysicalDevice device) const;

	bool CheckValidationLayerSupport();

	void CreateInstance();

	void CreateSurface();

	bool CheckDeviceExtensionSupport(VkPhysicalDevice device);

	// Why the device cannot be drawn with, or empty when it can.
	std::string Unsuitable(VkPhysicalDevice device);

	// Throws std::runtime_error saying what the device lacks to draw the frame into.
	static FrameTargets FindTargets(VkPhysicalDevice device);

	// Whether a monitor is connected to the device's DRM card, when it says which card it is.
	std::optional<bool> DrivesDisplay(VkPhysicalDevice device);

	// The device to draw with, of those the instance lists (DeviceChoice.h), each one and the choice
	// logged.
	void PickPhysicalDevice();

	void CreateLogicalDevice();

	void CreateAllocator();

	void CreateCommandPool();

	// Whether the loader (or, given one, the layer) offers the instance extension.
	bool HasInstanceExtension(const char *name, const char *layer = nullptr) const;

	static VKAPI_ATTR VkBool32 VKAPI_CALL DebugUtilsCallback(
	    VkDebugUtilsMessageSeverityFlagBitsEXT severity, VkDebugUtilsMessageTypeFlagsEXT types,
	    const VkDebugUtilsMessengerCallbackDataEXT *pData, void *pUserData);

	void SetObjectName(VkObjectType type, uint64_t handle, const std::string &name) const;

	// The window first, so it outlives its surface; then the handles in the order they are made, each
	// freed before what it was made from.
	std::shared_ptr<Window> m_pWindow{nullptr};
	Owned<VkInstance> m_instance;
	Owned<VkDebugUtilsMessengerEXT> m_debugMessenger;
	Owned<VkSurfaceKHR> m_surface;
	VkPhysicalDevice m_physicalDevice{VK_NULL_HANDLE};
	Owned<VkDevice> m_logicalDevice;

	// Its teardown reports every allocation still live, as a validation error would be reported: a
	// leak fails the headless render test, which reads that stream.
	Owned<VmaAllocator_T *> m_allocator;
	Owned<VkCommandPool> m_commandPool;
	AheadCommands m_ahead;

	// Whether the last of them is still recorded into.
	bool m_aheadRecording{false};

	VkQueue m_graphicsQueue{VK_NULL_HANDLE};

	VkQueue m_presentQueue{VK_NULL_HANDLE};

	QueueFamilyIndices m_queueFamilies;
	FrameTargets m_targets;
	std::string m_deviceName;
	std::string m_requestedDevice;
	PathSettings m_pathSettings;
	DeviceCapabilities m_capabilities;
	DevicePaths m_paths;
	bool m_blockCompression{false};
	bool m_cpu{false};
	PFN_vkSetDebugUtilsObjectNameEXT m_pfnSetDebugUtilsObjectName{nullptr};
	PFN_vkCmdBeginDebugUtilsLabelEXT m_pfnCmdBeginDebugLabel{nullptr};
	PFN_vkCmdEndDebugUtilsLabelEXT m_pfnCmdEndDebugLabel{nullptr};
	bool m_debugUtilsActive{false};
	PFN_vkCmdDrawMeshTasksEXT m_pfnCmdDrawMeshTasks{nullptr};
	PFN_vkCmdDrawMeshTasksIndirectEXT m_pfnCmdDrawMeshTasksIndirect{nullptr};
	StructureCommands m_structures;
	MicromapCommands m_micromaps;
	// VK_EXT_device_fault's query, where the device has it, for ReportDeviceLost.
	PFN_vkGetDeviceFaultInfoEXT m_pfnGetDeviceFaultInfo{nullptr};
};
} // namespace Jettison::Render
