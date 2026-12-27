#include "vulkan/PipelineCacheFile.h"

#include <array>
#include <cstdint>
#include <cstring>
#include <format>
#include <stdexcept>

#include <jettison/core/Hash.h>

namespace Jettison::Render
{
namespace
{
// Raised where the header changes: an older file is then not the engine's, and is thrown away.
constexpr std::array<char, 8> kMagic{'J', 'E', 'T', 'P', 'I', 'P', 'E', '1'};

// Nothing is ever taken out of a driver's cache, so a developer's, who changes shaders, only grows:
// past this it is begun anew.
constexpr std::size_t kMaxBytes = std::size_t{256} << 20;

struct Header
{
	std::array<char, 8> magic{kMagic};
	std::uint64_t bytes{0};
	std::uint64_t checksum{0};
};
} // namespace


std::string PipelineCacheFileName(const VkPhysicalDeviceProperties &device)
{
	return std::format("pipelines-{:04x}-{:04x}.cache", device.vendorID, device.deviceID);
}


std::vector<std::byte> PipelineCacheFile(std::span<const std::byte> data)
{
	const Header header{.bytes = data.size(), .checksum = Core::Fnv1a64(data)};
	std::vector<std::byte> file(sizeof(header) + data.size());
	std::memcpy(file.data(), &header, sizeof(header));
	if (!data.empty())
		std::memcpy(file.data() + sizeof(header), data.data(), data.size());
	return file;
}


std::vector<std::byte> ReadPipelineCacheFile(
    std::span<const std::byte> file, const VkPhysicalDeviceProperties &device)
{
	Header header;
	if (file.size() < sizeof(header))
		throw std::runtime_error("it is cut short");
	std::memcpy(&header, file.data(), sizeof(header));
	const std::span<const std::byte> data = file.subspan(sizeof(header));
	if (header.magic != kMagic)
		throw std::runtime_error("it is not a file of this engine's pipelines");
	if (data.size() > kMaxBytes)
		throw std::runtime_error("it has grown too large");
	if (header.bytes != data.size() || header.checksum != Core::Fnv1a64(data))
		throw std::runtime_error("it is damaged");
	VkPipelineCacheHeaderVersionOne driver{};
	if (data.size() < sizeof(driver))
		throw std::runtime_error("it has no driver's header");
	std::memcpy(&driver, data.data(), sizeof(driver));
	if (driver.headerVersion != VK_PIPELINE_CACHE_HEADER_VERSION_ONE ||
	    driver.headerSize < sizeof(driver) || driver.vendorID != device.vendorID ||
	    driver.deviceID != device.deviceID ||
	    std::memcmp(driver.pipelineCacheUUID, device.pipelineCacheUUID, VK_UUID_SIZE) != 0)
		throw std::runtime_error("it is another device's or driver's");
	return {data.begin(), data.end()};
}
} // namespace Jettison::Render
