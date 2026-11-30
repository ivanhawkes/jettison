#pragma once

#include <vulkan/vulkan.h>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>

#include "vulkan/DeviceContext.h"

namespace Jettison::Render
{
// The meshlet pages on the device (docs/rendering.md, "The meshlet page pool"): one buffer of slots of
// kMeshletSlotBytes, each holding one page whole, which a model's page table names by address. Which
// slot holds which page is MeshletResidency's to say.
class MeshletPagePool
{
  public:
	// Makes the buffer. Throws when the device cannot hold it.
	MeshletPagePool(std::shared_ptr<DeviceContext> pDeviceContext, std::uint32_t slotCount);

	MeshletPagePool(const MeshletPagePool &) = delete;

	MeshletPagePool &operator=(const MeshletPagePool &) = delete;

	// Frees the buffer: no frame in flight may read it.
	void Destroy();

	// Each page copied into its slot, through a staging buffer, after the work queued before it and
	// with the queue waited on. A page is at most kMeshletSlotBytes.
	void Write(std::span<const std::uint32_t> slots, std::span<const std::span<const std::byte>> pages);

	VkDeviceAddress Address(std::uint32_t slot) const;

	std::uint32_t SlotCount() const
	{
		return m_slotCount;
	}

	// For the copies a frame records into it.
	VkBuffer Handle() const
	{
		return m_buffer.handle;
	}

  private:
	std::shared_ptr<DeviceContext> m_pDeviceContext;
	std::uint32_t m_slotCount{0};
	Buffer m_buffer{};
	VkDeviceAddress m_address{0};
};
} // namespace Jettison::Render
