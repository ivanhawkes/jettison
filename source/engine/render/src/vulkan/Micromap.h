#pragma once

#include <vulkan/vulkan.h>

#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <vector>

#include "vulkan/DeviceContext.h"
#include "vulkan/Owned.h"

namespace Jettison::Geometry
{
struct OpacityPart;
}

namespace Jettison::Render
{
// A primitive's opacity micromap on the device (docs/rendering.md, "Opacity micromaps"), and how a
// structure's geometry is given it. It outlives every structure built with it, and one refitted is
// given it again.
struct Micromap
{
	std::vector<VkMicromapUsageEXT> usages;
	Buffer buffer;
	Buffer indices;
	Owned<VkMicromapEXT> handle;
	VkAccelerationStructureTrianglesOpacityMicromapEXT attached{};
};

// One for the device to size a structure by, with nothing on it yet.
std::unique_ptr<Micromap> DescribeMicromap(const Geometry::OpacityPart &part);

// What one takes on the device, as it says before it is built, its triangles' indices included.
std::uint64_t MicromapBytes(const DeviceContext &context, const Geometry::OpacityPart &part);

// The parts' own, built together on the queue and waited for, each named for its model.
struct NamedOpacity
{
	const Geometry::OpacityPart *part{nullptr};
	std::string model;
};
std::vector<std::shared_ptr<const Micromap>> BuildMicromaps(
    DeviceContext &context, std::span<const NamedOpacity> parts);
} // namespace Jettison::Render
