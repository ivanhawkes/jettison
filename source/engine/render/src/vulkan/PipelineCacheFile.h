#pragma once

#include <vulkan/vulkan.h>

#include <cstddef>
#include <span>
#include <string>
#include <vector>

namespace Jettison::Render
{
// The file a driver's pipeline cache is kept in between runs: a header of the engine's own, its size
// and checksum, since a driver may not survive a damaged one, then what the driver gave.

// The device's own file, so two in one machine do not take turns at throwing the other's away.
std::string PipelineCacheFileName(const VkPhysicalDeviceProperties &device);

std::vector<std::byte> PipelineCacheFile(std::span<const std::byte> data);

// What the driver gave, from the whole of a file. Throws std::runtime_error saying why where it is not
// the engine's, is damaged, is too large to be worth keeping, or is another device's or driver's by the
// header the driver put on it (VkPipelineCacheHeaderVersionOne).
std::vector<std::byte> ReadPipelineCacheFile(
    std::span<const std::byte> file, const VkPhysicalDeviceProperties &device);
} // namespace Jettison::Render
