#include "vulkan/DeviceContext.h"

#define GLFW_INCLUDE_VULKAN
#include <GLFW/glfw3.h>

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>
#include <format>
#include <set>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include <jettison/core/Assert.h>
#include <jettison/core/Log.h>
#include <jettison/platform/Crash.h>
#include <jettison/render/Texture.h>

#include "RenderLog.h"
#include "vulkan/DeviceChoice.h"
#include "vulkan/Enumerate.h"
#include "vulkan/PassBarriers.h"


const std::vector<const char *> deviceExtensions = {VK_KHR_SWAPCHAIN_EXTENSION_NAME};

const std::vector<const char *> validationLayers = {"VK_LAYER_KHRONOS_validation"};


#ifdef NDEBUG
constexpr bool kEnableValidationLayers = false;
#else
constexpr bool kEnableValidationLayers = true;
#endif // NDEBUG


namespace Jettison::Render
{
namespace
{
// The device check_vk_result asks of its fault, the one made last and not yet destroyed: it is given
// a result alone.
const DeviceContext *pFaultReporter = nullptr;
} // namespace


void check_vk_result(VkResult err, std::string_view call, const std::source_location &where)
{
	if (err == VK_SUCCESS)
		return;
	std::string said =
	    std::format("{} at {}:{} gave VkResult = {}", call, where.file_name(), where.line(), int{err});
	if (err > 0)
	{
		Core::Log(Core::Severity::Warning, kRender, "{}", said);
		return;
	}
	if (err == VK_ERROR_DEVICE_LOST)
		said += ", the graphics device was lost";
	if (pFaultReporter != nullptr)
	{
		said += "\n" + pFaultReporter->DescribeDriver();
		if (err == VK_ERROR_DEVICE_LOST)
			said += "\n" + pFaultReporter->DescribeFault();
	}
	Core::Log(Core::Severity::Fatal, kRender, "{}", said);
	Platform::ReportAndAbort(said);
}


std::string DeviceContext::DescribeDriver() const
{
	VkPhysicalDeviceDriverProperties driver{};
	driver.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DRIVER_PROPERTIES;
	VkPhysicalDeviceProperties2 properties{};
	properties.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2;
	properties.pNext = &driver;
	vkGetPhysicalDeviceProperties2(m_physicalDevice, &properties);
	return std::format("{}, driver {} {}", m_deviceName, driver.driverName, driver.driverInfo);
}


std::string DeviceContext::DescribeFault() const
{
	if (m_pfnGetDeviceFaultInfo == nullptr)
		return "device fault: the device has no VK_EXT_device_fault to say why";
	VkDeviceFaultCountsEXT counts{};
	counts.sType = VK_STRUCTURE_TYPE_DEVICE_FAULT_COUNTS_EXT;
	if (const VkResult result = m_pfnGetDeviceFaultInfo(m_logicalDevice, &counts, nullptr);
	    result != VK_SUCCESS)
		return std::format("device fault: the device would not say why (VkResult {})", int{result});
	std::vector<VkDeviceFaultAddressInfoEXT> addresses(counts.addressInfoCount);
	std::vector<VkDeviceFaultVendorInfoEXT> vendors(counts.vendorInfoCount);
	counts.vendorBinarySize = 0;
	VkDeviceFaultInfoEXT info{};
	info.sType = VK_STRUCTURE_TYPE_DEVICE_FAULT_INFO_EXT;
	info.pAddressInfos = addresses.data();
	info.pVendorInfos = vendors.data();
	const VkResult result = m_pfnGetDeviceFaultInfo(m_logicalDevice, &counts, &info);
	if (result != VK_SUCCESS && result != VK_INCOMPLETE)
		return std::format("device fault: the device would not say why (VkResult {})", int{result});
	std::string account = std::format("device fault: {}", info.description);
	for (const VkDeviceFaultAddressInfoEXT &address : addresses)
		account += std::format(
		    "\n  address: type {} at {:#x}, to within {:#x}", static_cast<int>(address.addressType),
		    address.reportedAddress, address.addressPrecision);
	for (const VkDeviceFaultVendorInfoEXT &vendor : vendors)
		account += std::format(
		    "\n  vendor: {} (code {:#x}, data {:#x})", vendor.description, vendor.vendorFaultCode,
		    vendor.vendorFaultData);
	return account;
}


void RequireSuccess(VkResult result, std::string_view call, const std::source_location &where)
{
	if (result == VK_SUCCESS)
		return;
	if (result == VK_ERROR_DEVICE_LOST)
		check_vk_result(result, call, where);
	throw std::runtime_error(std::format("{} failed (VkResult {})", call, int{result}));
}


void DeviceContext::Init()
{
	CreateInstance();
	if (!m_pWindow->IsOffscreen())
		CreateSurface();
	PickPhysicalDevice();
	CreateLogicalDevice();
	CreateAllocator();

	// One pool for the life of the device, and not recreated with the swapchain: the pool belongs
	// to the graphics queue family of this physical device, and a swapchain recreate replaces the
	// swapchain handle for the same surface, so neither the device nor its queue families change.
	// What does belong to the swapchain is the work recorded against the pool - the pipeline's
	// per-image command buffers, reallocated by Pipeline::Recreate for the new image count - and
	// the single-time copies that upload a texture, which open and close inside one call.
	CreateCommandPool();
}


DeviceContext::~DeviceContext()
{
	if (pFaultReporter == this)
		pFaultReporter = nullptr;
}


float DeviceContext::MaterialAnisotropy() const
{
	return m_cpu ? 1.0f : kMaterialAnisotropy;
}


bool DeviceContext::CheckValidationLayerSupport()
{
	const std::vector<VkLayerProperties> availableLayers = Enumerate<VkLayerProperties>(
	    "vkEnumerateInstanceLayerProperties", vkEnumerateInstanceLayerProperties);

	for (const char *layerName : validationLayers)
	{
		bool layerFound = false;

		for (const auto &layerProperties : availableLayers)
		{
			if (strcmp(layerName, layerProperties.layerName) == 0)
			{
				layerFound = true;
				break;
			}
		}

		if (!layerFound)
		{
			return false;
		}
	}

	return true;
}


void DeviceContext::CreateInstance()
{
	if (kEnableValidationLayers && !CheckValidationLayerSupport())
	{
		throw std::runtime_error("validation layers requested, but not available");
	}

	VkApplicationInfo appInfo{};
	appInfo.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
	appInfo.pApplicationName = "Render Test";
	appInfo.applicationVersion = VK_MAKE_VERSION(1, 0, 0);
	appInfo.pEngineName = "Jettison";
	appInfo.engineVersion = VK_MAKE_VERSION(1, 0, 0);
	appInfo.apiVersion = kApiVersion;

	VkInstanceCreateInfo createInfo{};
	createInfo.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
	createInfo.pApplicationInfo = &appInfo;

	// Offscreen there is no surface, so none of the window system's extensions.
	uint32_t glfwExtensionCount = 0;
	const char **glfwExtensions =
	    m_pWindow->IsOffscreen() ? nullptr : glfwGetRequiredInstanceExtensions(&glfwExtensionCount);

	std::vector<const char *> extensions(glfwExtensions, glfwExtensions + glfwExtensionCount);

	// A messenger in the instance's pNext chain sees the messages emitted while the instance
	// and the logical device are being built, which is where object-lifetime misuse in device
	// setup shows up. Requested only with the validation layer, and only when it is present:
	// an extension the loader cannot supply fails instance creation, so asking unconditionally
	// would break machines without it.
	auto messengerInfo = VkDebugUtilsMessengerCreateInfoEXT{};
	const bool wantDebugUtils =
	    kEnableValidationLayers && HasInstanceExtension(VK_EXT_DEBUG_UTILS_EXTENSION_NAME);
	if (wantDebugUtils)
		extensions.push_back(VK_EXT_DEBUG_UTILS_EXTENSION_NAME);
	if (wantDebugUtils)
	{
		messengerInfo.sType = VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT;

		// Errors and warnings only. Validation's info messages name every object the engine
		// creates, which buries the two lines that matter under a message per buffer, and the
		// smoke test reads this stream as pass/fail.
		messengerInfo.messageSeverity = VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT |
		                                VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT;
		messengerInfo.messageType = VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT |
		                            VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT |
		                            VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT;
		messengerInfo.pfnUserCallback = DebugUtilsCallback;
		createInfo.pNext = &messengerInfo;
	}

	// Synchronization validation, on top of the layer's default checks, which do not look at
	// barriers at all: the pass list derives every barrier in the frame, and this is what reports
	// one that is missing or too weak (a read racing a write, a layout used before its
	// transition) in the run the smoke test reads. It costs CPU time in the layer, which only a
	// Debug build pays. The setting goes through VK_EXT_layer_settings, which the layer itself
	// provides, so it is asked for only when the layer offers it.
	const VkBool32 validateSync = VK_TRUE;
	VkLayerSettingEXT syncSetting{};
	syncSetting.pLayerName = validationLayers[0];
	syncSetting.pSettingName = "validate_sync";
	syncSetting.type = VK_LAYER_SETTING_TYPE_BOOL32_EXT;
	syncSetting.valueCount = 1;
	syncSetting.pValues = &validateSync;
	VkLayerSettingsCreateInfoEXT layerSettings{};
	layerSettings.sType = VK_STRUCTURE_TYPE_LAYER_SETTINGS_CREATE_INFO_EXT;
	layerSettings.settingCount = 1;
	layerSettings.pSettings = &syncSetting;
	if (kEnableValidationLayers &&
	    HasInstanceExtension(VK_EXT_LAYER_SETTINGS_EXTENSION_NAME, validationLayers[0]))
	{
		extensions.push_back(VK_EXT_LAYER_SETTINGS_EXTENSION_NAME);
		layerSettings.pNext = createInfo.pNext;
		createInfo.pNext = &layerSettings;
	}

	createInfo.enabledExtensionCount = static_cast<uint32_t>(extensions.size());
	createInfo.ppEnabledExtensionNames = extensions.data();

	if (kEnableValidationLayers)
	{
		createInfo.enabledLayerCount = static_cast<uint32_t>(validationLayers.size());
		createInfo.ppEnabledLayerNames = validationLayers.data();
	}
	else
	{
		createInfo.enabledLayerCount = 0;
	}

	VkInstance instance = VK_NULL_HANDLE;
	if (vkCreateInstance(&createInfo, nullptr, &instance) != VK_SUCCESS)
	{
		throw std::runtime_error("failed to create m_instance");
	}
	m_instance = {nullptr, instance};

	// Resolved through the loader: the promoted entry points of VK_EXT_debug_utils are absent
	// from a Vulkan 1.0 loader, and linking against them would make this project unbuildable
	// on a machine whose SDK predates them. A device-level command resolved from the instance
	// is valid; the loader routes it to the device the object belongs to.
	if (wantDebugUtils)
	{
		const auto createMessenger = reinterpret_cast<PFN_vkCreateDebugUtilsMessengerEXT>(
		    vkGetInstanceProcAddr(m_instance, "vkCreateDebugUtilsMessengerEXT"));
		const auto destroyMessenger = reinterpret_cast<PFN_vkDestroyDebugUtilsMessengerEXT>(
		    vkGetInstanceProcAddr(m_instance, "vkDestroyDebugUtilsMessengerEXT"));
		VkDebugUtilsMessengerEXT messenger = VK_NULL_HANDLE;
		if (!createMessenger || !destroyMessenger ||
		    createMessenger(m_instance, &messengerInfo, nullptr, &messenger) != VK_SUCCESS)
			throw std::runtime_error("failed to create Vulkan debug messenger");
		m_debugMessenger = {{m_instance, destroyMessenger}, messenger};
		m_pfnSetDebugUtilsObjectName = reinterpret_cast<PFN_vkSetDebugUtilsObjectNameEXT>(
		    vkGetInstanceProcAddr(m_instance, "vkSetDebugUtilsObjectNameEXT"));
		m_pfnCmdBeginDebugLabel = reinterpret_cast<PFN_vkCmdBeginDebugUtilsLabelEXT>(
		    vkGetInstanceProcAddr(m_instance, "vkCmdBeginDebugUtilsLabelEXT"));
		m_pfnCmdEndDebugLabel = reinterpret_cast<PFN_vkCmdEndDebugUtilsLabelEXT>(
		    vkGetInstanceProcAddr(m_instance, "vkCmdEndDebugUtilsLabelEXT"));
		m_debugUtilsActive = true;
	}
}


bool DeviceContext::HasInstanceExtension(const char *name, const char *layer) const
{
	const std::vector<VkExtensionProperties> available = Enumerate<VkExtensionProperties>(
	    "vkEnumerateInstanceExtensionProperties",
	    [layer](uint32_t *pCount, VkExtensionProperties *pExtensions)
	    { return vkEnumerateInstanceExtensionProperties(layer, pCount, pExtensions); });
	for (const auto &extension : available)
		if (strcmp(extension.extensionName, name) == 0)
			return true;
	return false;
}


VKAPI_ATTR VkBool32 VKAPI_CALL DeviceContext::DebugUtilsCallback(
    VkDebugUtilsMessageSeverityFlagBitsEXT severity, VkDebugUtilsMessageTypeFlagsEXT types,
    const VkDebugUtilsMessengerCallbackDataEXT *pData, void *pUserData)
{
	// The severity spelled out, because a validation message that only says "Warning" is read
	// as an invitation to stop looking. Performance notes are kept: object lifetimes are what
	// this engine gets wrong, and the layer's performance messages name the same objects.
	(void)pUserData;
	const char *level = "info";
	if (severity & VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT)
		level = "error";
	else if (severity & VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT)
		level = "warning";

	std::string objects;
	for (uint32_t i = 0; i < pData->objectCount; ++i)
	{
		const auto &object = pData->pObjects[i];
		if (object.pObjectName)
			objects += " '\"" + std::string{object.pObjectName} + "\"'";
		else
			objects += " 0x" + std::to_string(object.objectHandle);
	}
	std::string labels;
	for (uint32_t i = 0; i < pData->cmdBufLabelCount; ++i)
		if (pData->pCmdBufLabels[i].pLabelName)
			labels += " [" + std::string{pData->pCmdBufLabels[i].pLabelName} + "]";

	std::string kind;
	if (types & VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT)
		kind += "validation+";
	if (types & VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT)
		kind += "performance+";
	if (types & VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT)
		kind += "general+";
	if (!kind.empty())
		kind.pop_back();

	// To stderr, not the layer's own stdout: the smoke test greps this stream for a clean run.
	std::fprintf(
	    stderr, "[vulkan:%s%s%s] %s: %s%s%s\n", level, kind.empty() ? "" : ":", kind.c_str(),
	    pData->pMessageIdName ? pData->pMessageIdName : "message", pData->pMessage,
	    objects.empty() ? "" : " objects:", objects.c_str());
	if (!labels.empty())
		std::fprintf(stderr, "[vulkan] labels:%s\n", labels.c_str());

	// False: the layer's own report continues, and the callback is a listener here.
	return VK_FALSE;
}


void DeviceContext::SetObjectName(VkObjectType type, uint64_t handle, const std::string &name) const
{
	if (!m_pfnSetDebugUtilsObjectName || handle == 0)
		return;
	VkDebugUtilsObjectNameInfoEXT nameInfo{};
	nameInfo.sType = VK_STRUCTURE_TYPE_DEBUG_UTILS_OBJECT_NAME_INFO_EXT;
	nameInfo.objectType = type;
	nameInfo.objectHandle = handle;
	nameInfo.pObjectName = name.c_str();
	const VkResult result = m_pfnSetDebugUtilsObjectName(m_logicalDevice, &nameInfo);

	// A name is diagnostics. A failure to set one is not a reason to stop a frame, and it is
	// not silent either: this is the only place the engine would learn that names are absent.
	if (result != VK_SUCCESS && result != VK_ERROR_EXTENSION_NOT_PRESENT)
		std::fprintf(stderr, "[vulkan] vkSetDebugUtilsObjectNameEXT: VkResult = %d\n", result);
}


void DeviceContext::BeginDebugLabel(VkCommandBuffer commandBuffer, const std::string &name) const
{
	if (!m_pfnCmdBeginDebugLabel || commandBuffer == VK_NULL_HANDLE)
		return;
	VkDebugUtilsLabelEXT label{};
	label.sType = VK_STRUCTURE_TYPE_DEBUG_UTILS_LABEL_EXT;
	label.pLabelName = name.c_str();

	// No device argument: the command-buffer label entry points of VK_EXT_debug_utils take the
	// command buffer alone. The Vulkan 1.3 core promotion is what adds the device parameter,
	// and that entry point has a different name.
	m_pfnCmdBeginDebugLabel(commandBuffer, &label);
}


void DeviceContext::EndDebugLabel(VkCommandBuffer commandBuffer) const
{
	if (!m_pfnCmdEndDebugLabel || commandBuffer == VK_NULL_HANDLE)
		return;
	m_pfnCmdEndDebugLabel(commandBuffer);
}


void DeviceContext::DrawMeshTasks(VkCommandBuffer commandBuffer, uint32_t x, uint32_t y) const
{
	JETTISON_VERIFY(m_pfnCmdDrawMeshTasks != nullptr);
	m_pfnCmdDrawMeshTasks(commandBuffer, x, y, 1);
}


void DeviceContext::DrawMeshTasksIndirect(
    VkCommandBuffer commandBuffer, VkBuffer buffer, VkDeviceSize offset) const
{
	JETTISON_VERIFY(m_pfnCmdDrawMeshTasksIndirect != nullptr);
	m_pfnCmdDrawMeshTasksIndirect(commandBuffer, buffer, offset, 1, 0);
}


std::uint64_t DeviceContext::LocalMemory() const
{
	VkPhysicalDeviceMemoryProperties memory{};
	vkGetPhysicalDeviceMemoryProperties(m_physicalDevice, &memory);
	std::uint64_t largest = 0;
	for (const VkMemoryHeap &heap : std::span{memory.memoryHeaps}.first(memory.memoryHeapCount))
		if ((heap.flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT) != 0)
			largest = std::max<std::uint64_t>(largest, heap.size);
	return largest;
}


std::uint64_t DeviceContext::LargestBuffer() const
{
	VkPhysicalDeviceMaintenance3Properties allocations{};
	allocations.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MAINTENANCE_3_PROPERTIES;
	VkPhysicalDeviceMaintenance4Properties buffers{};
	buffers.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MAINTENANCE_4_PROPERTIES;
	buffers.pNext = &allocations;
	VkPhysicalDeviceProperties2 properties{};
	properties.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2;
	properties.pNext = &buffers;
	vkGetPhysicalDeviceProperties2(m_physicalDevice, &properties);
	return std::min(buffers.maxBufferSize, allocations.maxMemoryAllocationSize);
}


SwapChainSupportDetails DeviceContext::QuerySwapChainSupport(VkPhysicalDevice device)
{
	SwapChainSupportDetails details;
	if (const VkResult result =
	        vkGetPhysicalDeviceSurfaceCapabilitiesKHR(device, m_surface, &details.capabilities);
	    result != VK_SUCCESS)
		throw std::runtime_error(
		    std::format("vkGetPhysicalDeviceSurfaceCapabilitiesKHR failed (VkResult {})", int{result}));
	details.formats = Enumerate<VkSurfaceFormatKHR>(
	    "vkGetPhysicalDeviceSurfaceFormatsKHR", [&](uint32_t *pCount, VkSurfaceFormatKHR *pFormats)
	    { return vkGetPhysicalDeviceSurfaceFormatsKHR(device, m_surface, pCount, pFormats); });
	details.presentModes = Enumerate<VkPresentModeKHR>(
	    "vkGetPhysicalDeviceSurfacePresentModesKHR", [&](uint32_t *pCount, VkPresentModeKHR *pModes)
	    { return vkGetPhysicalDeviceSurfacePresentModesKHR(device, m_surface, pCount, pModes); });
	return details;
}


bool DeviceContext::CheckDeviceExtensionSupport(VkPhysicalDevice device)
{
	const std::vector<VkExtensionProperties> available = DeviceExtensions(device);
	return std::ranges::all_of(
	    deviceExtensions, [&available](const char *name) { return Lists(available, name); });
}


QueueFamilyIndices DeviceContext::FindQueueFamilies(VkPhysicalDevice device) const
{
	QueueFamilyIndices indices;

	uint32_t queueFamilyCount = 0;
	vkGetPhysicalDeviceQueueFamilyProperties(device, &queueFamilyCount, nullptr);

	std::vector<VkQueueFamilyProperties> queueFamilies(queueFamilyCount);
	vkGetPhysicalDeviceQueueFamilyProperties(device, &queueFamilyCount, queueFamilies.data());

	uint32_t i = 0;
	for (const auto &queueFamily : queueFamilies)
	{
		// The cluster passes are compute dispatches in the frame's command buffer, so the graphics
		// queue has to take compute work too. The specification promises a family that does both
		// on any device with graphics.
		const VkQueueFlags graphicsAndCompute = VK_QUEUE_GRAPHICS_BIT | VK_QUEUE_COMPUTE_BIT;
		if ((queueFamily.queueFlags & graphicsAndCompute) == graphicsAndCompute)
		{
			indices.graphicsFamily = i;
		}

		// Offscreen nothing is presented, and the present queue is the graphics queue.
		VkBool32 presentSupport = false;
		if (m_surface == VK_NULL_HANDLE)
			presentSupport = indices.graphicsFamily == i;
		else if (const VkResult result =
		             vkGetPhysicalDeviceSurfaceSupportKHR(device, i, m_surface, &presentSupport);
		         result != VK_SUCCESS)
			throw std::runtime_error(
			    std::format("vkGetPhysicalDeviceSurfaceSupportKHR failed (VkResult {})", int{result}));
		if (presentSupport)
		{
			indices.presentFamily = i;
		}

		if (indices.isComplete())
		{
			break;
		}

		++i;
	}

	return indices;
}


std::string DeviceContext::Unsuitable(VkPhysicalDevice device)
{
	QueueFamilyIndices indices = FindQueueFamilies(device);
	if (!indices.graphicsFamily)
		return "no queue does graphics and compute";
	if (!indices.presentFamily)
		return "it cannot present to the window";

	// Offscreen the swapchain extension is neither needed nor allowed: it requires VK_KHR_surface,
	// which the instance then does not have (VUID-vkCreateDevice-ppEnabledExtensionNames-01387).
	if (m_surface != VK_NULL_HANDLE && !CheckDeviceExtensionSupport(device))
		return "it has no swapchain extension";

	// The surface is asked about only by a device that can present to it: asking one that cannot is
	// an error to the validation layer (VUID-vkGetPhysicalDeviceSurfaceCapabilitiesKHR-surface-06211).
	// An NVIDIA card under Xvfb is one, and was reported as such before lavapipe was picked over it.
	if (m_surface != VK_NULL_HANDLE)
	{
		const SwapChainSupportDetails swapChainSupport = QuerySwapChainSupport(device);
		if (swapChainSupport.formats.empty() || swapChainSupport.presentModes.empty())
			return "it offers the window no format or present mode";
	}

	VkPhysicalDeviceProperties properties{};
	vkGetPhysicalDeviceProperties(device, &properties);
	if (std::string tooOld = ApiVersionUnsuitable(properties.apiVersion, kApiVersion); !tooOld.empty())
		return tooOld;
	DeviceFeatures features;
	vkGetPhysicalDeviceFeatures2(device, &features.core);
	if (std::string lacking = FeaturesUnsuitable(features); !lacking.empty())
		return lacking;

	VkPhysicalDeviceVulkan12Properties properties12{};
	properties12.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_PROPERTIES;
	VkPhysicalDeviceProperties2 properties2{};
	properties2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2;
	properties2.pNext = &properties12;
	vkGetPhysicalDeviceProperties2(device, &properties2);
	return TextureTableUnsuitable(
	    std::min(
	        properties12.maxPerStageDescriptorUpdateAfterBindSampledImages,
	        properties12.maxDescriptorSetUpdateAfterBindSampledImages),
	    kTextureTableSize);
}


FrameTargets DeviceContext::FindTargets(VkPhysicalDevice device)
{
	const auto offers = [device](VkFormat format, VkFormatFeatureFlags features)
	{
		VkFormatProperties properties{};
		vkGetPhysicalDeviceFormatProperties(device, format, &properties);
		return (properties.optimalTilingFeatures & features) == features;
	};
	constexpr VkFormatFeatureFlags kDrawnAndSampled =
	    VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT;
	FrameTargets targets;

	// A float depth, which reversed-Z needs (D24's integer steps would throw its precision away), and
	// a stencil beside it for the frame's masks (docs/rendering-effects.md, "Masks"). Sampled, since
	// the post passes read the stencil and ambient occlusion the depth.
	targets.depth = VK_FORMAT_D32_SFLOAT_S8_UINT;
	if (!offers(targets.depth, kDrawnAndSampled))
		throw std::runtime_error("it cannot sample a float depth with a stencil");
	for (const VkFormat format : {VK_FORMAT_D32_SFLOAT, VK_FORMAT_D16_UNORM})
		if (targets.shadow == VK_FORMAT_UNDEFINED &&
		    offers(format, kDrawnAndSampled | VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT))
			targets.shadow = format;
	if (targets.shadow == VK_FORMAT_UNDEFINED)
		throw std::runtime_error("it has no depth to filter shadows from");

	// The colour targets, as Renderer::CreateTargets makes them.
	for (const VkFormat format : {kHdrFormat, kNormalFormat, kObjectIdFormat, kMotionFormat})
		if (!offers(
		        format, VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT | VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT))
			throw std::runtime_error(
			    std::format("it cannot draw into format {}", static_cast<int>(format)));
	return targets;
}


std::optional<bool> DeviceContext::DrivesDisplay(VkPhysicalDevice device)
{
	if (!Lists(DeviceExtensions(device), VK_EXT_PHYSICAL_DEVICE_DRM_EXTENSION_NAME))
		return std::nullopt;

	VkPhysicalDeviceDrmPropertiesEXT drm{};
	drm.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DRM_PROPERTIES_EXT;
	VkPhysicalDeviceProperties2 properties{};
	properties.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2;
	properties.pNext = &drm;
	vkGetPhysicalDeviceProperties2(device, &properties);
	if (!drm.hasPrimary)
		return std::nullopt;
	return Render::DrivesDisplay(drm.primaryMajor, drm.primaryMinor);
}


void DeviceContext::PickPhysicalDevice()
{
	const std::vector<VkPhysicalDevice> devices = Enumerate<VkPhysicalDevice>(
	    "vkEnumeratePhysicalDevices", [this](uint32_t *pCount, VkPhysicalDevice *pDevices)
	    { return vkEnumeratePhysicalDevices(m_instance, pCount, pDevices); });

	std::vector<DeviceCandidate> candidates;
	candidates.reserve(devices.size());
	std::vector<FrameTargets> targets(devices.size());
	for (VkPhysicalDevice device : devices)
	{
		VkPhysicalDeviceProperties properties{};
		vkGetPhysicalDeviceProperties(device, &properties);
		DeviceCandidate candidate;
		candidate.name = properties.deviceName;
		candidate.type = properties.deviceType;

		// A device that will not answer a query is not drawn with, and the others are still asked.
		try
		{
			candidate.unsuitable = Unsuitable(device);
			candidate.drivesDisplay = DrivesDisplay(device);
			if (candidate.unsuitable.empty())
				targets[candidates.size()] = FindTargets(device);
		}
		catch (const std::runtime_error &error)
		{
			candidate.unsuitable = error.what();
		}
		Core::Log(
		    Core::Severity::Info, kRender, "GPU {}: {}, {}{}", candidates.size(), candidate.name,
		    DeviceTypeName(candidate.type),
		    candidate.unsuitable.empty()
		        ? (candidate.drivesDisplay == true ? ", a monitor connected" : "")
		        : ", not usable: " + candidate.unsuitable);
		candidates.push_back(std::move(candidate));
	}

	const DeviceChoice choice = ChooseDevice(candidates, m_requestedDevice);
	if (!choice.index)
		throw std::runtime_error("failed to find a GPU to draw with: " + choice.reason);
	Core::Log(Core::Severity::Info, kRender, "Drawing with {}", choice.reason);
	m_physicalDevice = devices[*choice.index];
	m_queueFamilies = FindQueueFamilies(m_physicalDevice);
	m_targets = targets[*choice.index];

	m_capabilities = ReadCapabilities(m_physicalDevice);
	m_paths = ChoosePaths(m_capabilities, m_pathSettings);
	for (const std::string &line : DescribeCapabilities(m_capabilities, m_paths))
		Core::Log(Core::Severity::Info, kRender, "{}", line);
}


void DeviceContext::CreateLogicalDevice()
{
	std::vector<VkDeviceQueueCreateInfo> queueCreateInfos;
	std::set<uint32_t> uniqueQueueFamilies = {
	    m_queueFamilies.graphicsFamily.value(), m_queueFamilies.presentFamily.value()};

	float queuePriority = 1.0f;
	for (uint32_t queueFamily : uniqueQueueFamilies)
	{
		VkDeviceQueueCreateInfo queueCreateInfo{};
		queueCreateInfo.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
		queueCreateInfo.queueFamilyIndex = queueFamily;
		queueCreateInfo.queueCount = 1;
		queueCreateInfo.pQueuePriorities = &queuePriority;
		queueCreateInfos.push_back(queueCreateInfo);
	}

	DeviceFeatures features;
	RequireFeatures(features);
	VkPhysicalDeviceFeatures2 &deviceFeatures = features.core;

	// Block compression where the device has it in hardware, which is every desktop GPU: Basis
	// Universal textures transcode to BC7 then, and to RGBA8, four times the memory, without it. A CPU
	// device (lavapipe) has BC7 but decodes it in software at every fetch: measured in phase 5e, the
	// orbit scene's opaque pass took 469 ms at 640 x 480 with its plating in BC7 and 23 ms in
	// RGBA8, so it gets RGBA8 and keeps the memory to spend.
	VkPhysicalDeviceFeatures supported{};
	vkGetPhysicalDeviceFeatures(m_physicalDevice, &supported);
	VkPhysicalDeviceProperties properties{};
	vkGetPhysicalDeviceProperties(m_physicalDevice, &properties);
	VkFormatProperties bc7{};
	vkGetPhysicalDeviceFormatProperties(m_physicalDevice, VK_FORMAT_BC7_SRGB_BLOCK, &bc7);
	constexpr VkFormatFeatureFlags kSampled =
	    VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT | VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT;
	m_blockCompression = supported.textureCompressionBC == VK_TRUE &&
	                     (bc7.optimalTilingFeatures & kSampled) == kSampled &&
	                     properties.deviceType != VK_PHYSICAL_DEVICE_TYPE_CPU;
	m_cpu = properties.deviceType == VK_PHYSICAL_DEVICE_TYPE_CPU;
	m_deviceName = properties.deviceName;
	deviceFeatures.features.textureCompressionBC = m_blockCompression ? VK_TRUE : VK_FALSE;
	deviceFeatures.features.fragmentStoresAndAtomics = m_paths.costViews.enabled ? VK_TRUE : VK_FALSE;
	deviceFeatures.features.geometryShader = m_paths.costViews.enabled ? VK_TRUE : VK_FALSE;

	// The meshlet path's task and mesh stages, where the path is on (DeviceCapabilities.h).
	std::vector<const char *> extensions;
	if (m_surface != VK_NULL_HANDLE)
		extensions = deviceExtensions;
	VkPhysicalDeviceMeshShaderFeaturesEXT meshShaderFeatures{};
	meshShaderFeatures.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MESH_SHADER_FEATURES_EXT;
	if (m_paths.meshlets.enabled)
	{
		extensions.push_back(VK_EXT_MESH_SHADER_EXTENSION_NAME);
		meshShaderFeatures.meshShader = VK_TRUE;
		meshShaderFeatures.taskShader = VK_TRUE;
		meshShaderFeatures.pNext = deviceFeatures.pNext;
		deviceFeatures.pNext = &meshShaderFeatures;
	}

	// The ray-tracing path's structures and queries, where the path is on. The structures' extension
	// needs deferred host operations enabled beside it, of which the engine makes none.
	VkPhysicalDeviceAccelerationStructureFeaturesKHR structureFeatures{};
	structureFeatures.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_FEATURES_KHR;
	structureFeatures.accelerationStructure = VK_TRUE;
	VkPhysicalDeviceRayQueryFeaturesKHR rayQueryFeatures{};
	rayQueryFeatures.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_QUERY_FEATURES_KHR;
	rayQueryFeatures.rayQuery = VK_TRUE;
	if (m_paths.rayTracing.enabled)
	{
		extensions.push_back(VK_KHR_ACCELERATION_STRUCTURE_EXTENSION_NAME);
		extensions.push_back(VK_KHR_DEFERRED_HOST_OPERATIONS_EXTENSION_NAME);
		extensions.push_back(VK_KHR_RAY_QUERY_EXTENSION_NAME);
		structureFeatures.pNext = &rayQueryFeatures;
		rayQueryFeatures.pNext = deviceFeatures.pNext;
		deviceFeatures.pNext = &structureFeatures;
	}

	VkPhysicalDeviceOpacityMicromapFeaturesEXT micromapFeatures{};
	micromapFeatures.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_OPACITY_MICROMAP_FEATURES_EXT;
	micromapFeatures.micromap = VK_TRUE;
	if (m_paths.opacityMicromaps.enabled)
	{
		extensions.push_back(VK_EXT_OPACITY_MICROMAP_EXTENSION_NAME);
		micromapFeatures.pNext = deviceFeatures.pNext;
		deviceFeatures.pNext = &micromapFeatures;
	}

	// The device's account of a fault when it is lost (ReportDeviceLost), where it can give one.
	VkPhysicalDeviceFaultFeaturesEXT faultFeatures{};
	faultFeatures.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FAULT_FEATURES_EXT;
	faultFeatures.deviceFault = VK_TRUE;
	if (m_capabilities.deviceFault)
	{
		extensions.push_back(VK_EXT_DEVICE_FAULT_EXTENSION_NAME);
		faultFeatures.pNext = deviceFeatures.pNext;
		deviceFeatures.pNext = &faultFeatures;
	}

	VkDeviceCreateInfo createInfo{};
	createInfo.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
	createInfo.pNext = &deviceFeatures;
	createInfo.queueCreateInfoCount = static_cast<uint32_t>(queueCreateInfos.size());
	createInfo.pQueueCreateInfos = queueCreateInfos.data();
	createInfo.enabledExtensionCount = static_cast<uint32_t>(extensions.size());
	createInfo.ppEnabledExtensionNames = extensions.data();

	VkDevice device = VK_NULL_HANDLE;
	if (vkCreateDevice(m_physicalDevice, &createInfo, nullptr, &device) != VK_SUCCESS)
	{
		throw std::runtime_error("failed to create logical m_logicalDevice");
	}
	m_logicalDevice = {nullptr, device};
	if (m_paths.meshlets.enabled)
	{
		m_pfnCmdDrawMeshTasks = reinterpret_cast<PFN_vkCmdDrawMeshTasksEXT>(
		    vkGetDeviceProcAddr(m_logicalDevice, "vkCmdDrawMeshTasksEXT"));
		m_pfnCmdDrawMeshTasksIndirect = reinterpret_cast<PFN_vkCmdDrawMeshTasksIndirectEXT>(
		    vkGetDeviceProcAddr(m_logicalDevice, "vkCmdDrawMeshTasksIndirectEXT"));
		if (m_pfnCmdDrawMeshTasks == nullptr || m_pfnCmdDrawMeshTasksIndirect == nullptr)
			throw std::runtime_error("the device has VK_EXT_mesh_shader but not its draws");
	}

	if (m_paths.rayTracing.enabled)
	{
		const auto load = [&]<typename Function>(Function &function, const char *name)
		{
			function = reinterpret_cast<Function>(vkGetDeviceProcAddr(m_logicalDevice, name));
			if (function == nullptr)
				throw std::runtime_error(std::format("the device traces rays but has no {}", name));
		};
		load(m_structures.create, "vkCreateAccelerationStructureKHR");
		load(m_structures.destroy, "vkDestroyAccelerationStructureKHR");
		load(m_structures.buildSizes, "vkGetAccelerationStructureBuildSizesKHR");
		load(m_structures.address, "vkGetAccelerationStructureDeviceAddressKHR");
		load(m_structures.build, "vkCmdBuildAccelerationStructuresKHR");
		load(m_structures.writeProperties, "vkCmdWriteAccelerationStructuresPropertiesKHR");
		load(m_structures.copy, "vkCmdCopyAccelerationStructureKHR");
		if (m_paths.opacityMicromaps.enabled)
		{
			load(m_micromaps.create, "vkCreateMicromapEXT");
			load(m_micromaps.destroy, "vkDestroyMicromapEXT");
			load(m_micromaps.buildSizes, "vkGetMicromapBuildSizesEXT");
			load(m_micromaps.build, "vkCmdBuildMicromapsEXT");
		}
	}

	if (m_capabilities.deviceFault)
		m_pfnGetDeviceFaultInfo = reinterpret_cast<PFN_vkGetDeviceFaultInfoEXT>(
		    vkGetDeviceProcAddr(m_logicalDevice, "vkGetDeviceFaultInfoEXT"));
	pFaultReporter = this;

	vkGetDeviceQueue(m_logicalDevice, m_queueFamilies.graphicsFamily.value(), 0, &m_graphicsQueue);
	vkGetDeviceQueue(m_logicalDevice, m_queueFamilies.presentFamily.value(), 0, &m_presentQueue);
}


bool DeviceContext::WaitOnWindowResized() const
{
	const Profile::ScopedEvent event{kDeviceWaits, "the window's size"};
	int width{0};
	int height{0};

	GLFWwindow *pWindow = m_pWindow->GetGLFWWindow();
	glfwGetFramebufferSize(pWindow, &width, &height);

	// The size is read after each wait, so the event that restores the window ends it.
	while ((width == 0 || height == 0) && glfwWindowShouldClose(pWindow) == GLFW_FALSE)
	{
		glfwWaitEvents();
		glfwGetFramebufferSize(pWindow, &width, &height);
	}

	// Before the swapchain is recreated: a device that cannot go idle may still be using it.
	RequireSuccess(vkDeviceWaitIdle(m_logicalDevice), "vkDeviceWaitIdle after a resize");
	return width != 0 && height != 0;
}


Owned<VkImageView> DeviceContext::CreateImageView(
    VkImage image, VkFormat format, VkImageAspectFlags aspectFlags, uint32_t mipLevels)
{
	VkImageViewCreateInfo viewInfo{};
	viewInfo.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
	viewInfo.image = image;
	viewInfo.viewType = VK_IMAGE_VIEW_TYPE_2D;
	viewInfo.format = format;
	viewInfo.subresourceRange.aspectMask = aspectFlags;
	viewInfo.subresourceRange.baseMipLevel = 0;
	viewInfo.subresourceRange.levelCount = mipLevels;
	viewInfo.subresourceRange.baseArrayLayer = 0;
	viewInfo.subresourceRange.layerCount = 1;

	VkImageView imageView = VK_NULL_HANDLE;
	if (vkCreateImageView(m_logicalDevice, &viewInfo, nullptr, &imageView) != VK_SUCCESS)
	{
		throw std::runtime_error("failed to create texture image view!");
	}

	return {m_logicalDevice, imageView};
}


Owned<VkImageView> DeviceContext::CreateImageView(
    VkImage image, VkFormat format, VkImageViewType viewType, const VkImageSubresourceRange &range)
{
	VkImageViewCreateInfo viewInfo{};
	viewInfo.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
	viewInfo.image = image;
	viewInfo.viewType = viewType;
	viewInfo.format = format;
	viewInfo.subresourceRange = range;

	VkImageView imageView = VK_NULL_HANDLE;
	if (vkCreateImageView(m_logicalDevice, &viewInfo, nullptr, &imageView) != VK_SUCCESS)
		throw std::runtime_error("failed to create an image view");
	return {m_logicalDevice, imageView};
}


Owned<VkShaderModule> DeviceContext::CreateShaderModule(
    std::span<const std::byte> code, const std::string &name)
{
	// SPIR-V is a stream of 32-bit words, and pCode is read as one: a file whose size is not a
	// whole number of words is not SPIR-V, and the storage it came in has to be aligned for them
	// (the VFS reads into a std::vector, whose storage comes from operator new).
	if (code.size() % sizeof(uint32_t) != 0 ||
	    reinterpret_cast<std::uintptr_t>(code.data()) % alignof(uint32_t) != 0)
		throw std::runtime_error("shader module '" + name + "' is not SPIR-V");
	VkShaderModuleCreateInfo createInfo{};
	createInfo.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
	createInfo.codeSize = code.size();
	createInfo.pCode = reinterpret_cast<const uint32_t *>(code.data());

	VkShaderModule shaderModule = VK_NULL_HANDLE;
	if (vkCreateShaderModule(m_logicalDevice, &createInfo, nullptr, &shaderModule) != VK_SUCCESS)
	{
		throw std::runtime_error("failed to create shader module '" + name + "'");
	}

	return {m_logicalDevice, shaderModule};
}


Owned<VkCommandBuffer> DeviceContext::BeginSingleTimeCommands()
{
	VkCommandBufferAllocateInfo allocInfo{};
	allocInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
	allocInfo.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
	allocInfo.commandPool = m_commandPool;
	allocInfo.commandBufferCount = 1;

	VkCommandBuffer allocated = VK_NULL_HANDLE;
	if (const VkResult result = vkAllocateCommandBuffers(m_logicalDevice, &allocInfo, &allocated);
	    result != VK_SUCCESS)
		throw std::runtime_error(
		    std::format("failed to allocate a one-off command buffer (VkResult {})", int{result}));
	Owned<VkCommandBuffer> commandBuffer{{m_logicalDevice, m_commandPool}, allocated};

	VkCommandBufferBeginInfo beginInfo{};
	beginInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
	beginInfo.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
	if (const VkResult result = vkBeginCommandBuffer(commandBuffer, &beginInfo); result != VK_SUCCESS)
		throw std::runtime_error(
		    std::format("failed to begin a one-off command buffer (VkResult {})", int{result}));
	return commandBuffer;
}


void DeviceContext::EndSingleTimeCommands(Owned<VkCommandBuffer> commandBuffer)
{
	// Until it is submitted, nothing on the device holds the command buffer or what it names, so a
	// failure throws, which frees it, and the caller frees the rest (a refused submission leaves every
	// resource it names untouched, as vkQueueSubmit's specification has it). A device lost is the
	// fault report's, as everywhere.
	const auto refuse = [&](const char *stage, VkResult result)
	{
		if (result == VK_ERROR_DEVICE_LOST)
			check_vk_result(result, std::format("the {} of a one-off command buffer", stage));
		throw std::runtime_error(
		    std::format("failed to {} a one-off command buffer (VkResult {})", stage, int{result}));
	};
	if (const VkResult result = vkEndCommandBuffer(commandBuffer); result != VK_SUCCESS)
		refuse("end", result);

	AheadCommands ahead = TakeAhead();
	std::vector<VkCommandBuffer> commandBuffers{
	    ahead.commandBuffers.begin(), ahead.commandBuffers.end()};
	commandBuffers.push_back(commandBuffer);
	VkSubmitInfo submitInfo{};
	submitInfo.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
	submitInfo.commandBufferCount = static_cast<std::uint32_t>(commandBuffers.size());
	submitInfo.pCommandBuffers = commandBuffers.data();
	if (const VkResult result = vkQueueSubmit(m_graphicsQueue, 1, &submitInfo, VK_NULL_HANDLE);
	    result != VK_SUCCESS)
	{
		// The caller answers for its own alone: what was made before it is drawn from these copies.
		m_ahead = std::move(ahead);
		refuse("submit", result);
	}

	// The wait is a slow frame's by its cause: every caller's own event is round it
	// (Profile::ScopedEvent). Submitted, the work may still be running where the wait fails, so nothing
	// it uses can be freed and the run stops (check_vk_result). Once the queue is idle, the command
	// buffer goes.
	check_vk_result(vkQueueWaitIdle(m_graphicsQueue), "waiting for a one-off command buffer");
}


void DeviceContext::Finish()
{
	EndSingleTimeCommands(BeginSingleTimeCommands());
}


VkCommandBuffer DeviceContext::Ahead()
{
	if (!m_aheadRecording)
		m_ahead.commandBuffers.push_back(BeginSingleTimeCommands());
	m_aheadRecording = true;
	return m_ahead.commandBuffers.back();
}


VkCommandBuffer DeviceContext::Ahead(Buffer kept)
{
	if (!m_ahead.kept.empty() && m_ahead.bytes + kept.size > kMostAhead)
		Finish();
	const VkCommandBuffer commandBuffer = Ahead();
	m_ahead.bytes += kept.size;
	m_ahead.kept.push_back(std::move(kept));
	return commandBuffer;
}


DeviceContext::AheadCommands DeviceContext::TakeAhead()
{
	// Copies that cannot be ended are lost, and what is drawn from them is made: the run stops, which a
	// throw would not see to, as a loader takes one for its own failure.
	if (std::exchange(m_aheadRecording, false))
		check_vk_result(vkEndCommandBuffer(m_ahead.commandBuffers.back()), "ending the commands ahead");
	return std::exchange(m_ahead, {});
}


void DeviceContext::CopyBuffer(
    Buffer staging, VkBuffer dstBuffer, std::span<const VkBufferCopy> regions)
{
	std::vector<std::pair<VkBuffer, VkBufferCopy>> copies;
	copies.reserve(regions.size());
	for (const VkBufferCopy &region : regions)
		copies.emplace_back(dstBuffer, region);
	CopyBuffers(std::move(staging), copies);
}


void DeviceContext::CopyBuffers(
    Buffer staging, std::span<const std::pair<VkBuffer, VkBufferCopy>> copies)
{
	const VkBuffer from = staging.handle;
	const VkCommandBuffer commandBuffer = Ahead(std::move(staging));

	// After whatever was queued before it has read the destination, or written it: a meshlet page
	// placed in a slot another was evicted from, which a frame in flight may still draw, or a group
	// table that frame copied in. A write waits for a write only where the access is named.
	VkMemoryBarrier2 earlier{};
	earlier.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER_2;
	earlier.srcStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
	earlier.dstStageMask = VK_PIPELINE_STAGE_2_COPY_BIT;
	earlier.dstAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
	VkDependencyInfo before{};
	before.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO;
	before.memoryBarrierCount = 1;
	before.pMemoryBarriers = &earlier;
	vkCmdPipelineBarrier2(commandBuffer, &before);
	for (const auto &[dstBuffer, region] : copies)
		vkCmdCopyBuffer(commandBuffer, from, dstBuffer, 1, &region);

	// Visible to what reads the buffer later: a vertex fetch, an index read, a shader through its
	// address.
	VkMemoryBarrier2 written{};
	written.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER_2;
	written.srcStageMask = VK_PIPELINE_STAGE_2_COPY_BIT;
	written.srcAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
	written.dstStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
	written.dstAccessMask = VK_ACCESS_2_MEMORY_READ_BIT;
	VkDependencyInfo dependency{};
	dependency.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO;
	dependency.memoryBarrierCount = 1;
	dependency.pMemoryBarriers = &written;
	vkCmdPipelineBarrier2(commandBuffer, &dependency);
}


void DeviceContext::CreateSurface()
{
	VkSurfaceKHR surface = VK_NULL_HANDLE;
	if (glfwCreateWindowSurface(m_instance, GetWindow()->GetGLFWWindow(), nullptr, &surface) !=
	    VK_SUCCESS)
	{
		throw std::runtime_error("failed to create window surface");
	}
	m_surface = {m_instance, surface};
}


void DeviceContext::CreateCommandPool()
{
	VkCommandPoolCreateInfo poolInfo{};
	poolInfo.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
	poolInfo.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
	poolInfo.queueFamilyIndex = m_queueFamilies.graphicsFamily.value();

	VkCommandPool pool = VK_NULL_HANDLE;
	if (vkCreateCommandPool(m_logicalDevice, &poolInfo, nullptr, &pool) != VK_SUCCESS)
	{
		throw std::runtime_error("failed to create command pool");
	}
	m_commandPool = {m_logicalDevice, pool};
}
} // namespace Jettison::Render
