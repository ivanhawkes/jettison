#include "vulkan/MeshletPagePool.h"

#include <algorithm>
#include <functional>
#include <numeric>
#include <stdexcept>
#include <utility>

#include <jettison/core/Assert.h>

#include "vulkan/Model.h"

namespace Jettison::Render
{
MeshletPagePool::MeshletPagePool(std::shared_ptr<DeviceContext> pDeviceContext, std::uint32_t slotCount)
    : m_pDeviceContext{std::move(pDeviceContext)}, m_slotCount{slotCount}
{
	m_buffer = m_pDeviceContext->CreateBuffer(
	    VkDeviceSize{slotCount} * kMeshletSlotBytes,
	    VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT, MemoryUse::Device,
	    "meshlet-pages", kStreamTableAlignment);
	m_address = m_pDeviceContext->GetBufferAddress(m_buffer);
	JETTISON_VERIFY(IsStreamTableAligned(m_address));
	m_free.resize(slotCount);
	std::iota(m_free.rbegin(), m_free.rend(), 0u);
}


void MeshletPagePool::Destroy()
{
	m_pDeviceContext->DestroyBuffer(m_buffer);
	m_address = 0;
}


std::optional<std::vector<std::uint32_t>> MeshletPagePool::Allocate(std::size_t count)
{
	if (count > m_free.size())
		return std::nullopt;
	std::vector<std::uint32_t> slots(
	    m_free.rbegin(), m_free.rbegin() + static_cast<std::ptrdiff_t>(count));
	m_free.resize(m_free.size() - count);
	return slots;
}


void MeshletPagePool::Free(std::span<const std::uint32_t> slots)
{
	m_free.insert(m_free.end(), slots.begin(), slots.end());
	std::ranges::sort(m_free, std::greater{});
}


void MeshletPagePool::Write(
    std::span<const std::uint32_t> slots, std::span<const std::vector<std::byte>> pages)
{
	JETTISON_VERIFY(slots.size() == pages.size());
	std::vector<VkBufferCopy> regions;
	VkDeviceSize total = 0;
	for (std::size_t index = 0; index < pages.size(); ++index)
	{
		if (pages[index].size() > kMeshletSlotBytes || slots[index] >= m_slotCount)
			throw std::out_of_range("a meshlet page larger than a slot, or a slot past the pool");
		regions.push_back({total, VkDeviceSize{slots[index]} * kMeshletSlotBytes, pages[index].size()});
		total += pages[index].size();
	}
	if (total == 0)
		return;
	Buffer staging = m_pDeviceContext->CreateBuffer(
	    total, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, MemoryUse::Upload, "meshlet-pages-staging");
	try
	{
		for (std::size_t index = 0; index < pages.size(); ++index)
			m_pDeviceContext->WriteBuffer(
			    staging, pages[index].data(), pages[index].size(), regions[index].srcOffset);

		// CopyBuffer waits for the queue, so the staging buffer is free to go when it returns.
		m_pDeviceContext->CopyBuffer(staging.handle, m_buffer.handle, regions);
	}
	catch (...)
	{
		m_pDeviceContext->DestroyBuffer(staging);
		throw;
	}
	m_pDeviceContext->DestroyBuffer(staging);
}


VkDeviceAddress MeshletPagePool::Address(std::uint32_t slot) const
{
	return m_address + (VkDeviceSize{slot} * kMeshletSlotBytes);
}
} // namespace Jettison::Render
