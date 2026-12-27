#pragma once

#include <vulkan/vulkan.h>

#include <cstddef>
#include <cstdint>
#include <utility>

struct VmaAllocator_T;

namespace Jettison::Render
{
// The overloads below tell the handle types apart by type, which a 32-bit target, where Vulkan's
// non-dispatchable handles are all uint64_t, would not.
static_assert(sizeof(void *) == sizeof(std::uint64_t), "Owned needs Vulkan's 64-bit handle types");

// What a handle is freed through: its device, or for a pool's handle the pool and its device, or for
// an instance's the instance. A root handle (the device, the instance, VMA's allocator) needs nothing.
template <typename Pool> struct PoolParent
{
	VkDevice device{VK_NULL_HANDLE};
	Pool pool{VK_NULL_HANDLE};
};

struct MessengerParent
{
	VkInstance instance{VK_NULL_HANDLE};
	PFN_vkDestroyDebugUtilsMessengerEXT destroy{nullptr};
};

// An acceleration structure's: its destruction is an extension's command.
struct StructureParent
{
	VkDevice device{VK_NULL_HANDLE};
	PFN_vkDestroyAccelerationStructureKHR destroy{nullptr};
};

// A micromap's, as a structure's.
struct MicromapParent
{
	VkDevice device{VK_NULL_HANDLE};
	PFN_vkDestroyMicromapEXT destroy{nullptr};
};

template <typename Handle> struct OwnedParent
{
	using Type = VkDevice;
};
template <> struct OwnedParent<VkCommandBuffer>
{
	using Type = PoolParent<VkCommandPool>;
};
template <> struct OwnedParent<VkDescriptorSet>
{
	using Type = PoolParent<VkDescriptorPool>;
};
template <> struct OwnedParent<VkSurfaceKHR>
{
	using Type = VkInstance;
};
template <> struct OwnedParent<VkDebugUtilsMessengerEXT>
{
	using Type = MessengerParent;
};
template <> struct OwnedParent<VkAccelerationStructureKHR>
{
	using Type = StructureParent;
};
template <> struct OwnedParent<VkMicromapEXT>
{
	using Type = MicromapParent;
};
template <> struct OwnedParent<VkDevice>
{
	using Type = std::nullptr_t;
};
template <> struct OwnedParent<VkInstance>
{
	using Type = std::nullptr_t;
};
template <> struct OwnedParent<VmaAllocator_T *>
{
	using Type = std::nullptr_t;
};

// How each handle Owned holds is freed: called by its destructor alone.
namespace OwnedFree
{
inline void Free(VkDevice device, VkSampler handle)
{
	vkDestroySampler(device, handle, nullptr);
}

inline void Free(VkDevice device, VkImageView handle)
{
	vkDestroyImageView(device, handle, nullptr);
}

inline void Free(VkDevice device, VkDescriptorPool handle)
{
	vkDestroyDescriptorPool(device, handle, nullptr);
}

inline void Free(VkDevice device, VkDescriptorSetLayout handle)
{
	vkDestroyDescriptorSetLayout(device, handle, nullptr);
}

inline void Free(VkDevice device, VkPipelineLayout handle)
{
	vkDestroyPipelineLayout(device, handle, nullptr);
}

inline void Free(VkDevice device, VkPipeline handle)
{
	vkDestroyPipeline(device, handle, nullptr);
}

inline void Free(VkDevice device, VkPipelineCache handle)
{
	vkDestroyPipelineCache(device, handle, nullptr);
}

inline void Free(VkDevice device, VkShaderModule handle)
{
	vkDestroyShaderModule(device, handle, nullptr);
}

inline void Free(VkDevice device, VkFence handle)
{
	vkDestroyFence(device, handle, nullptr);
}

inline void Free(VkDevice device, VkSemaphore handle)
{
	vkDestroySemaphore(device, handle, nullptr);
}

inline void Free(VkDevice device, VkQueryPool handle)
{
	vkDestroyQueryPool(device, handle, nullptr);
}

inline void Free(VkDevice device, VkCommandPool handle)
{
	vkDestroyCommandPool(device, handle, nullptr);
}

inline void Free(VkDevice device, VkSwapchainKHR handle)
{
	vkDestroySwapchainKHR(device, handle, nullptr);
}

inline void Free(PoolParent<VkCommandPool> parent, VkCommandBuffer handle)
{
	vkFreeCommandBuffers(parent.device, parent.pool, 1, &handle);
}

// vkFreeDescriptorSets returns VK_SUCCESS whatever it is given (its specification lists no other
// result), so there is nothing to check.
inline void Free(PoolParent<VkDescriptorPool> parent, VkDescriptorSet handle)
{
	(void)vkFreeDescriptorSets(parent.device, parent.pool, 1, &handle);
}

inline void Free(VkInstance instance, VkSurfaceKHR handle)
{
	vkDestroySurfaceKHR(instance, handle, nullptr);
}

inline void Free(MessengerParent parent, VkDebugUtilsMessengerEXT handle)
{
	parent.destroy(parent.instance, handle, nullptr);
}

inline void Free(StructureParent parent, VkAccelerationStructureKHR handle)
{
	parent.destroy(parent.device, handle, nullptr);
}

inline void Free(MicromapParent parent, VkMicromapEXT handle)
{
	parent.destroy(parent.device, handle, nullptr);
}

inline void Free(std::nullptr_t, VkDevice handle)
{
	vkDestroyDevice(handle, nullptr);
}

inline void Free(std::nullptr_t, VkInstance handle)
{
	vkDestroyInstance(handle, nullptr);
}

// Reports what is still allocated, then destroys the allocator (Memory.cpp).
void Free(std::nullptr_t, VmaAllocator_T *handle);
} // namespace OwnedFree

// A Vulkan handle and its freeing: the one place a handle is destroyed, in the destructor, so a
// member's declaration order is its owner's order of teardown. The handle stays Vulkan's own: it is
// read as one wherever a handle is taken, and only an lvalue gives it, so a temporary Owned cannot
// hand out a handle it is about to free. Moving one hands the handle on; assigning to one frees what
// it held first.
template <typename Handle> class Owned
{
  public:
	using Parent = typename OwnedParent<Handle>::Type;

	Owned() = default;

	Owned(Parent parent, Handle handle) noexcept : m_parent{parent}, m_handle{handle}
	{
	}

	Owned(Owned &&other) noexcept
	    : m_parent{other.m_parent}, m_handle{std::exchange(other.m_handle, VK_NULL_HANDLE)}
	{
	}

	Owned &operator=(Owned &&other) noexcept
	{
		if (this != &other)
		{
			FreeHeld();
			m_parent = other.m_parent;
			m_handle = std::exchange(other.m_handle, VK_NULL_HANDLE);
		}
		return *this;
	}

	Owned(const Owned &) = delete;

	Owned &operator=(const Owned &) = delete;

	~Owned()
	{
		FreeHeld();
	}

	operator Handle() const & noexcept
	{
		return m_handle;
	}

	operator Handle() const && = delete;

	// For a call that takes an array of handles, of this one.
	const Handle *Address() const noexcept
	{
		return &m_handle;
	}

  private:
	void FreeHeld() noexcept
	{
		if (m_handle != VK_NULL_HANDLE)
			OwnedFree::Free(m_parent, m_handle);
		m_handle = VK_NULL_HANDLE;
	}

	Parent m_parent{};
	Handle m_handle{VK_NULL_HANDLE};
};
} // namespace Jettison::Render
