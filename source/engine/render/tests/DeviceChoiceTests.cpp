#include "vulkan/DeviceChoice.h"

#include <doctest/doctest.h>

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <optional>
#include <string>
#include <system_error>
#include <unistd.h>
#include <vector>

#include <jettison/test/Checks.h>

#include "DeviceFixture.h"

using namespace Jettison::Render;

namespace
{
const DeviceCandidate kSoftware{
    "llvmpipe (LLVM 21.1.8, 256 bits)", VK_PHYSICAL_DEVICE_TYPE_CPU, {}, std::nullopt};


DeviceCandidate Gpu(std::string name, std::optional<bool> monitor, std::string unsuitable = {})
{
	return {std::move(name), VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU, std::move(unsuitable), monitor};
}
} // namespace


TEST_CASE("Device choice: a Vulkan 1.3 device is refused with the version it reports")
{
	constexpr std::uint32_t kVulkan14 = (1u << 22) | (4u << 12);
	constexpr std::uint32_t kVulkan13Driver = (1u << 22) | (3u << 12) | 280u;
	constexpr std::uint32_t kVulkan14Driver = (1u << 22) | (4u << 12) | 363u;

	const std::string reason = ApiVersionUnsuitable(kVulkan13Driver, kVulkan14);
	CHECK(reason == "it is Vulkan 1.3, and the engine needs 1.4");
	CHECK(ApiVersionUnsuitable(kVulkan14Driver, kVulkan14).empty());
	CHECK(ApiVersionUnsuitable(kVulkan14, kVulkan14).empty());

	// The reason travels as the candidate's, so the choice lists it and skips the device.
	const std::vector<DeviceCandidate> only{Gpu("Radeon HD 7970", false, reason)};
	const DeviceChoice choice = ChooseDevice(only);
	CHECK_FALSE(choice.index);
	CHECK(choice.reason.find("it is Vulkan 1.3, and the engine needs 1.4") != std::string::npos);
	const std::vector<DeviceCandidate> withSoftware{Gpu("Radeon HD 7970", false, reason), kSoftware};
	CHECK(ChooseDevice(withSoftware).index == 1u);
}


TEST_CASE("Device choice: a device without a required feature is refused with what it lacks")
{
	// Lavapipe has every one, and a million sampled images updated after bind (vulkaninfo, Mesa 26.2.5,
	// 2026-11-27).
	DeviceFeatures features;
	RequireFeatures(features);
	CHECK(FeaturesUnsuitable(features).empty());
	CHECK(TextureTableUnsuitable(1'015'808, 4096).empty());
	CHECK(
	    TextureTableUnsuitable(1024, 4096) ==
	    "it binds 1024 sampled images updated after bind, and the texture table needs 4096");

	// Intel's hasvk on a Broadwell reports Vulkan 1.3 and none of descriptor indexing: each feature
	// missing is named, wherever Vulkan keeps it.
	features.v12.runtimeDescriptorArray = VK_FALSE;
	features.v12.descriptorBindingUpdateUnusedWhilePending = VK_FALSE;
	const std::string reason = FeaturesUnsuitable(features);
	CHECK(reason == "it lacks runtimeDescriptorArray, descriptorBindingUpdateUnusedWhilePending");
	features.v12.runtimeDescriptorArray = VK_TRUE;
	features.v12.descriptorBindingUpdateUnusedWhilePending = VK_TRUE;
	features.core.features.shaderSampledImageArrayDynamicIndexing = VK_FALSE;
	features.v13.synchronization2 = VK_FALSE;
	CHECK(
	    FeaturesUnsuitable(features) ==
	    "it lacks shaderSampledImageArrayDynamicIndexing, synchronization2");

	// The reason is the candidate's, so the choice skips the device for the CPU one and says why.
	const std::vector<DeviceCandidate> withSoftware{
	    Gpu("Intel HD Graphics 5500", true, reason), kSoftware};
	CHECK(ChooseDevice(withSoftware).index == 1u);
	const std::vector<DeviceCandidate> only{Gpu("Intel HD Graphics 5500", true, reason)};
	const DeviceChoice choice = ChooseDevice(only);
	CHECK_FALSE(choice.index);
	CHECK(
	    choice.reason ==
	    "no GPU can be drawn with; Intel HD Graphics 5500: it lacks runtimeDescriptorArray, "
	    "descriptorBindingUpdateUnusedWhilePending");
}


TEST_CASE("Device choice: the GPU with the monitor, over one kept for compute listed before it")
{
	// Two NVIDIA cards, the second with the monitor: the first is for inference, and Vulkan may list
	// it first.
	const std::vector<DeviceCandidate> candidates{
	    Gpu("NVIDIA GeForce RTX 5070 Ti", false), Gpu("NVIDIA GeForce RTX 5060 Ti", true), kSoftware};
	const DeviceChoice choice = ChooseDevice(candidates);
	REQUIRE(choice.index);
	CHECK(*choice.index == 1);
	CHECK(choice.reason.find("the monitor is on it") != std::string::npos);
}


TEST_CASE("Device choice: under Xvfb the cards cannot present, and the CPU device is drawn with")
{
	const std::vector<DeviceCandidate> candidates{
	    Gpu("NVIDIA GeForce RTX 5060 Ti", true, "it cannot present to the window"),
	    Gpu("NVIDIA GeForce RTX 5070 Ti", false, "it cannot present to the window"), kSoftware};
	const DeviceChoice choice = ChooseDevice(candidates);
	REQUIRE(choice.index);
	CHECK(*choice.index == 2);
}


TEST_CASE(
    "Device choice: with no monitor to go by, a discrete GPU, then an integrated one, then the CPU")
{
	DeviceCandidate integrated{
	    "Intel Graphics", VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU, {}, std::nullopt};
	std::vector<DeviceCandidate> candidates{kSoftware, integrated, Gpu("Radeon", std::nullopt)};
	CHECK(ChooseDevice(candidates).index == 2u);
	candidates.pop_back();
	CHECK(ChooseDevice(candidates).index == 1u);

	// Two of a type keep Vulkan's order, which the device-select layer puts the display's first in.
	candidates = {Gpu("First", std::nullopt), Gpu("Second", std::nullopt)};
	CHECK(ChooseDevice(candidates).index == 0u);

	// A laptop's monitor on its integrated GPU: that one, over the discrete GPU beside it.
	integrated.drivesDisplay = true;
	candidates = {Gpu("GeForce", false), integrated};
	CHECK(ChooseDevice(candidates).index == 1u);
}


TEST_CASE("Device choice: a GPU asked for by name is taken if it can be used, and refused if not")
{
	const std::vector<DeviceCandidate> candidates{
	    Gpu("NVIDIA GeForce RTX 5070 Ti", false), Gpu("NVIDIA GeForce RTX 5060 Ti", true),
	    Gpu("Broken Card", true, "it is not Vulkan 1.3"), kSoftware};
	CHECK(ChooseDevice(candidates, "5070").index == 0u);
	CHECK(ChooseDevice(candidates, "LLVMPIPE").index == 3u);
	const DeviceChoice broken = ChooseDevice(candidates, "broken");
	CHECK_FALSE(broken.index);
	CHECK(broken.reason.find("Broken Card: it is not Vulkan 1.3") != std::string::npos);
	CHECK_FALSE(ChooseDevice(candidates, "Arc").index);

	CHECK_FALSE(ChooseDevice({}).index);
	const std::vector<DeviceCandidate> none{Gpu("Old", true, "it is not Vulkan 1.3")};
	const DeviceChoice nothing = ChooseDevice(none);
	CHECK_FALSE(nothing.index);
	CHECK(nothing.reason == "no GPU can be drawn with; Old: it is not Vulkan 1.3");
}


TEST_CASE("Device choice: a monitor is connected when one of the card's connectors says so")
{
	const auto sysfs =
	    std::filesystem::temp_directory_path() / ("jettison-device-tests-" + std::to_string(getpid()));
	std::error_code error;
	std::filesystem::remove_all(sysfs, error);
	const auto card = [&](const std::string &name, int minor, std::vector<std::string> statuses)
	{
		const auto directory = sysfs / "devices" / "pci0000:00" / "drm" / name;
		for (std::size_t index = 0; index < statuses.size(); ++index)
		{
			const auto connector = directory / (name + "-DP-" + std::to_string(index + 1));
			std::filesystem::create_directories(connector);
			std::ofstream{connector / "status"} << statuses[index] << '\n';
		}
		std::filesystem::create_directories(directory);
		std::filesystem::create_directories(sysfs / "dev" / "char");
		std::filesystem::create_directory_symlink(
		    directory, sysfs / "dev" / "char" / ("226:" + std::to_string(minor)));
	};
	card("card0", 0, {"disconnected", "disconnected"});
	card("card1", 1, {"disconnected", "connected"});
	card("card2", 2, {});

	CHECK(DrivesDisplay(226, 0, sysfs) == false);
	CHECK(DrivesDisplay(226, 1, sysfs) == true);

	// A compute card with no connectors has no monitor.
	CHECK(DrivesDisplay(226, 2, sysfs) == false);

	// A node sysfs does not know, or one that is not a DRM card, says nothing.
	CHECK_FALSE(DrivesDisplay(226, 9, sysfs));
	std::filesystem::create_directories(sysfs / "devices" / "input" / "event3");
	std::filesystem::create_directory_symlink(
	    sysfs / "devices" / "input" / "event3", sysfs / "dev" / "char" / "13:67");
	CHECK_FALSE(DrivesDisplay(13, 67, sysfs));
	std::filesystem::remove_all(sysfs);
}


TEST_CASE("TestDevice: a runner that requires a device fails a test whose device cannot be made")
{
	const char *was = std::getenv(kRequireDevice);
	const std::optional<std::string> kept =
	    was != nullptr ? std::optional<std::string>{was} : std::nullopt;

	// Not required, the test is reported not run, with the reason.
	::unsetenv(kRequireDevice);
	{
		const TestDevice device({"no-such-device"});
		CHECK(device.context == nullptr);
		CHECK_FALSE(device.why.empty());
	}

	// Required, the reason fails the test.
	::setenv(kRequireDevice, "1", 1);
	const std::string refusal =
	    Jettison::Test::Refusal([] { const TestDevice device({"no-such-device"}); });
	if (kept)
		::setenv(kRequireDevice, kept->c_str(), 1);
	else
		::unsetenv(kRequireDevice);
	CHECK(Jettison::Test::Contains(refusal, kRequireDevice));
}
