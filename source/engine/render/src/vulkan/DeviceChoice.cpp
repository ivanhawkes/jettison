#include "vulkan/DeviceChoice.h"

#include <algorithm>
#include <array>
#include <format>
#include <fstream>
#include <string>
#include <system_error>
#include <tuple>
#include <utility>

#include <jettison/core/Text.h>

namespace Jettison::Render
{
namespace
{
int TypeRank(VkPhysicalDeviceType type)
{
	switch (type)
	{
		case VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU: return 0;
		case VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU: return 1;
		case VK_PHYSICAL_DEVICE_TYPE_VIRTUAL_GPU: return 2;
		case VK_PHYSICAL_DEVICE_TYPE_CPU: return 3;
		default: return 4;
	}
}


// A version as the reason names it: its major and minor numbers.
std::string MajorMinor(std::uint32_t version)
{
	return std::format("{}.{}", VK_API_VERSION_MAJOR(version), VK_API_VERSION_MINOR(version));
}


std::string Describe(const DeviceCandidate &candidate)
{
	const std::string_view display = !candidate.drivesDisplay   ? "display unknown"
	                                 : *candidate.drivesDisplay ? "a monitor connected"
	                                                            : "no monitor connected";
	return std::format("{} ({}, {})", candidate.name, DeviceTypeName(candidate.type), display);
}
} // namespace


std::string_view DeviceTypeName(VkPhysicalDeviceType type)
{
	switch (type)
	{
		case VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU: return "discrete";
		case VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU: return "integrated";
		case VK_PHYSICAL_DEVICE_TYPE_VIRTUAL_GPU: return "virtual";
		case VK_PHYSICAL_DEVICE_TYPE_CPU: return "CPU";
		default: return "other";
	}
}


std::string ApiVersionUnsuitable(std::uint32_t reported, std::uint32_t required)
{
	if (reported >= required)
		return {};
	return std::format(
	    "it is Vulkan {}, and the engine needs {}", MajorMinor(reported), MajorMinor(required));
}


std::string DescriptorIndexingUnsuitable(const DescriptorIndexing &indexing, std::uint32_t textures)
{
	const std::array<std::pair<bool, std::string_view>, 6> features{{
	    {indexing.runtimeDescriptorArray, "runtimeDescriptorArray"},
	    {indexing.descriptorBindingPartiallyBound, "descriptorBindingPartiallyBound"},
	    {indexing.descriptorBindingSampledImageUpdateAfterBind,
	     "descriptorBindingSampledImageUpdateAfterBind"},
	    {indexing.descriptorBindingUpdateUnusedWhilePending,
	     "descriptorBindingUpdateUnusedWhilePending"},
	    {indexing.shaderSampledImageArrayDynamicIndexing, "shaderSampledImageArrayDynamicIndexing"},
	    {indexing.shaderSampledImageArrayNonUniformIndexing,
	     "shaderSampledImageArrayNonUniformIndexing"},
	}};
	for (const auto &[offered, name] : features)
		if (!offered)
			return std::format("it lacks descriptor indexing's {}", name);
	if (indexing.maxUpdateAfterBindSampledImages < textures)
		return std::format(
		    "it binds {} sampled images updated after bind, and the texture table needs {}",
		    indexing.maxUpdateAfterBindSampledImages, textures);
	return {};
}


DeviceChoice ChooseDevice(std::span<const DeviceCandidate> candidates, std::string_view requested)
{
	std::optional<std::size_t> best;
	const auto key = [&candidates](std::size_t index)
	{
		const DeviceCandidate &candidate = candidates[index];
		return std::tuple{candidate.drivesDisplay == true ? 0 : 1, TypeRank(candidate.type), index};
	};
	for (std::size_t index = 0; index < candidates.size(); ++index)
	{
		const DeviceCandidate &candidate = candidates[index];
		if (!candidate.unsuitable.empty())
			continue;
		if (!requested.empty())
		{
			if (Core::ContainsIgnoringCase(candidate.name, requested))
				return {index, std::format("{}, as asked for ('{}')", Describe(candidate), requested)};
			continue;
		}
		if (!best || key(index) < key(*best))
			best = index;
	}

	if (!requested.empty())
	{
		std::string listed;
		for (const DeviceCandidate &candidate : candidates)
			listed += std::format(
			    "; {}{}", candidate.name,
			    candidate.unsuitable.empty() ? std::string{} : ": " + candidate.unsuitable);
		return {std::nullopt, std::format("no usable GPU's name has '{}'{}", requested, listed)};
	}
	if (!best)
	{
		std::string listed;
		for (const DeviceCandidate &candidate : candidates)
			listed += std::format("; {}: {}", candidate.name, candidate.unsuitable);
		return {
		    std::nullopt, candidates.empty() ? std::string{"there is no GPU with Vulkan"}
		                                     : std::format("no GPU can be drawn with{}", listed)};
	}
	const DeviceCandidate &chosen = candidates[*best];
	const std::string why =
	    chosen.drivesDisplay == true ? "the monitor is on it"
	    : chosen.type == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU
	        ? "no usable GPU says it has the monitor, and it is the first discrete one"
	        : "it is the best of the usable devices";
	return {best, std::format("{}: {}", Describe(chosen), why)};
}


std::optional<bool> DrivesDisplay(
    std::int64_t major, std::int64_t minor, const std::filesystem::path &sysfs)
{
	std::error_code error;
	const std::filesystem::path node =
	    std::filesystem::canonical(sysfs / "dev" / "char" / std::format("{}:{}", major, minor), error);
	if (error || node.parent_path().filename() != "drm")
		return std::nullopt;

	// A card with no connectors at all, a compute card's, has no monitor either.
	const std::string card = node.filename().string();
	for (const auto &entry : std::filesystem::directory_iterator{node, error})
	{
		const std::string name = entry.path().filename().string();
		if (!name.starts_with(card + "-"))
			continue;
		std::ifstream file{entry.path() / "status"};
		std::string status;
		if (!(file >> status))
			continue;
		if (status == "connected")
			return true;
	}
	if (error)
		return std::nullopt;
	return false;
}
} // namespace Jettison::Render
