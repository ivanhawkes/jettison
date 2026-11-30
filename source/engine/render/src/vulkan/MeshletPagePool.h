#pragma once

#include <vulkan/vulkan.h>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <vector>

#include "vulkan/DeviceContext.h"

namespace Jettison::Render
{
// The meshlet pages on the device (docs/rendering.md, "The meshlet page pool"): one buffer of slots of
// kMeshletSlotBytes, each holding one page whole, which a model's page table names by address. Slots
// are handed out lowest first, so the same loads place the same pages in the same slots.
class MeshletPagePool
{
  public:
	// Makes the buffer. Throws when the device cannot hold it.
	MeshletPagePool(std::shared_ptr<DeviceContext> pDeviceContext, std::uint32_t slotCount);

	MeshletPagePool(const MeshletPagePool &) = delete;

	MeshletPagePool &operator=(const MeshletPagePool &) = delete;

	// Frees the buffer: no frame in flight may read it.
	void Destroy();

	// As many free slots as asked for, lowest first, or none when fewer are free.
	std::optional<std::vector<std::uint32_t>> Allocate(std::size_t count);

	// The slots free again: no frame in flight may read them any more.
	void Free(std::span<const std::uint32_t> slots);

	// Each page copied into its slot, through a staging buffer, the queue waited on. A page is at most
	// kMeshletSlotBytes.
	void Write(std::span<const std::uint32_t> slots, std::span<const std::vector<std::byte>> pages);

	VkDeviceAddress Address(std::uint32_t slot) const;

	std::uint32_t SlotCount() const
	{
		return m_slotCount;
	}

	std::uint32_t UsedSlots() const
	{
		return m_slotCount - static_cast<std::uint32_t>(m_free.size());
	}

  private:
	std::shared_ptr<DeviceContext> m_pDeviceContext;
	std::uint32_t m_slotCount{0};
	Buffer m_buffer{};
	VkDeviceAddress m_address{0};

	// Highest first, so the lowest is taken from the back.
	std::vector<std::uint32_t> m_free;
};
} // namespace Jettison::Render
