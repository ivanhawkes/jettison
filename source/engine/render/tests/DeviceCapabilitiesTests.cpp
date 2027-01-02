#include "vulkan/DeviceCapabilities.h"

#include <doctest/doctest.h>

#include <stdexcept>
#include <string>

#include <jettison/geometry/Opacity.h>
#include <vector>

#include <jettison/test/Checks.h>

using namespace Jettison::Render;

namespace
{
// A device with every optional path's needs but the cluster extension, as the gate's lavapipe is.
DeviceCapabilities Lavapipe()
{
	DeviceCapabilities capabilities;
	capabilities.apiVersion = (1u << 22) | (4u << 12);
	capabilities.multiDrawIndirect = true;
	capabilities.drawIndirectCount = true;
	capabilities.bufferDeviceAddress = true;
	capabilities.meshShader = true;
	capabilities.taskShader = true;
	capabilities.rayQuery = true;
	capabilities.accelerationStructure = true;
	capabilities.stencilS8 = true;
	capabilities.stencilD24S8 = true;
	capabilities.stencilD32S8 = true;
	return capabilities;
}


} // namespace


TEST_CASE("Device paths: a device with the features has meshlets and ray tracing, and no Mega Geometry")
{
	const DevicePaths paths = ChoosePaths(Lavapipe(), {});
	CHECK(paths.meshlets.enabled);
	CHECK(paths.rayTracing.enabled);
	CHECK(paths.rayShadows.enabled);
	CHECK(paths.rayOcclusion.enabled);
	CHECK(paths.rayReflections.enabled);
	CHECK_FALSE(paths.megaGeometry.enabled);
	CHECK(paths.megaGeometry.why.find("clusterAccelerationStructure") != std::string::npos);
}


TEST_CASE("Device paths: a path says what the device lacks")
{
	DeviceCapabilities capabilities = Lavapipe();
	capabilities.taskShader = false;
	capabilities.drawIndirectCount = false;
	capabilities.rayQuery = false;
	const DevicePaths paths = ChoosePaths(capabilities, {});
	CHECK_FALSE(paths.meshlets.enabled);
	CHECK(paths.meshlets.why == "the device lacks taskShader, drawIndirectCount");
	CHECK_FALSE(paths.rayTracing.enabled);
	CHECK(paths.rayTracing.why == "the device lacks rayQuery");
}


TEST_CASE("Device paths: a setting turns a path off that the device offers, and says so")
{
	DeviceCapabilities capabilities = Lavapipe();
	capabilities.clusterAccelerationStructure = true;
	CHECK(ChoosePaths(capabilities, {}).megaGeometry.enabled);

	const DevicePaths paths = ChoosePaths(capabilities, {.meshlets = false, .rayTracing = false});
	CHECK_FALSE(paths.meshlets.enabled);
	CHECK(paths.meshlets.why.find("--no-meshlets") != std::string::npos);
	CHECK_FALSE(paths.rayTracing.enabled);
	CHECK(paths.rayTracing.why.find("--no-ray-tracing") != std::string::npos);

	// The cluster structures are built over the ray tracing path's.
	CHECK_FALSE(paths.megaGeometry.enabled);
	CHECK(paths.megaGeometry.why.find("the ray tracing path") != std::string::npos);

	const DevicePaths mega = ChoosePaths(capabilities, {.megaGeometry = false});
	CHECK(mega.rayTracing.enabled);
	CHECK_FALSE(mega.megaGeometry.enabled);
	CHECK(mega.megaGeometry.why.find("--no-mega-geometry") != std::string::npos);
}


TEST_CASE(
    "Device paths: opacity micromaps need the ray tracing path and as fine ones as the cook bakes")
{
	DeviceCapabilities capabilities = Lavapipe();
	CHECK(ChoosePaths(capabilities, {}).opacityMicromaps.off == PathOff::Device);
	capabilities.micromap = true;
	capabilities.maxOpacitySubdivision = Jettison::Geometry::kMostOpacitySubdivision - 1;
	const DevicePaths coarse = ChoosePaths(capabilities, {});
	CHECK(coarse.opacityMicromaps.why == "the device lacks maxOpacity4StateSubdivisionLevel");
	++capabilities.maxOpacitySubdivision;
	CHECK(ChoosePaths(capabilities, {}).opacityMicromaps.enabled);
	const DevicePaths off = ChoosePaths(capabilities, {.opacityMicromaps = false});
	CHECK(off.opacityMicromaps.why.find("--no-opacity-micromaps") != std::string::npos);
	CHECK(off.rayTracing.enabled);
	CHECK(ChoosePaths(capabilities, {.rayTracing = false}).opacityMicromaps.off == PathOff::RayTracing);
}


TEST_CASE("Device paths: the sun's shadows are traced on the ray tracing path, on a CPU only if asked")
{
	DeviceCapabilities capabilities = Lavapipe();
	const DevicePaths refused = ChoosePaths(capabilities, {.rayShadows = false});
	CHECK(refused.rayTracing.enabled);
	CHECK_FALSE(refused.rayShadows.enabled);
	CHECK(refused.rayShadows.why.find("--no-ray-shadows") != std::string::npos);
	const DevicePaths without = ChoosePaths(capabilities, {.rayTracing = false, .rayShadows = true});
	CHECK_FALSE(without.rayShadows.enabled);
	CHECK(without.rayShadows.why.find("the ray tracing path") != std::string::npos);

	capabilities.cpu = true;
	const DevicePaths slow = ChoosePaths(capabilities, {});
	CHECK(slow.rayTracing.enabled);
	CHECK_FALSE(slow.rayShadows.enabled);
	CHECK(slow.rayShadows.why.find("a CPU") != std::string::npos);
	for (const PathState &path : {slow.rayShadows, slow.rayOcclusion, slow.rayReflections})
		CHECK(path.off == PathOff::Cpu);
	CHECK(ChoosePaths(capabilities, {.rayShadows = true}).rayShadows.enabled);
}


TEST_CASE(
    "Device paths: a path off says whether the player, the device or the path under it keeps it so")
{
	DeviceCapabilities capabilities = Lavapipe();
	const DevicePaths on = ChoosePaths(capabilities, {});
	CHECK(on.rayReflections.off == PathOff::None);
	const DevicePaths switched = ChoosePaths(capabilities, {.meshlets = false, .rayTracing = false});
	CHECK(switched.meshlets.off == PathOff::Switched);
	CHECK(switched.rayTracing.off == PathOff::Switched);
	CHECK(switched.rayShadows.off == PathOff::RayTracing);
	CHECK(switched.rayOcclusion.off == PathOff::RayTracing);
	CHECK(switched.rayReflections.off == PathOff::RayShadows);
	CHECK(ChoosePaths(capabilities, {.rayShadows = false}).rayShadows.off == PathOff::Switched);

	// What the device lacks, it lacks for all that is drawn on it.
	capabilities.rayQuery = false;
	const DevicePaths lacking = ChoosePaths(capabilities, {});
	for (const PathState &path :
	     {lacking.rayTracing, lacking.rayShadows, lacking.rayOcclusion, lacking.rayReflections})
		CHECK(path.off == PathOff::Device);
	capabilities.cpu = true;
	CHECK(ChoosePaths(capabilities, {}).rayReflections.off == PathOff::Device);
}


TEST_CASE("Device paths: ambient occlusion is traced as the shadows are, by a switch of its own")
{
	DeviceCapabilities capabilities = Lavapipe();
	const DevicePaths refused = ChoosePaths(capabilities, {.rayOcclusion = false});
	CHECK(refused.rayShadows.enabled);
	CHECK_FALSE(refused.rayOcclusion.enabled);
	CHECK(refused.rayOcclusion.why.find("--no-ray-occlusion") != std::string::npos);
	CHECK_FALSE(
	    ChoosePaths(capabilities, {.rayTracing = false, .rayOcclusion = true}).rayOcclusion.enabled);

	capabilities.cpu = true;
	const DevicePaths slow = ChoosePaths(capabilities, {.rayShadows = true});
	CHECK_FALSE(slow.rayOcclusion.enabled);
	CHECK(slow.rayOcclusion.why.find("--ray-occlusion") != std::string::npos);
	const DevicePaths asked = ChoosePaths(capabilities, {.rayOcclusion = true});
	CHECK(asked.rayOcclusion.enabled);
	CHECK_FALSE(asked.rayShadows.enabled);
}


TEST_CASE("Device paths: reflections are traced by the shadows' programs, by a switch of their own")
{
	DeviceCapabilities capabilities = Lavapipe();
	const DevicePaths refused = ChoosePaths(capabilities, {.rayReflections = false});
	CHECK(refused.rayShadows.enabled);
	CHECK_FALSE(refused.rayReflections.enabled);
	CHECK(refused.rayReflections.why.find("--no-ray-reflections") != std::string::npos);
	const DevicePaths without =
	    ChoosePaths(capabilities, {.rayShadows = false, .rayReflections = true});
	CHECK_FALSE(without.rayReflections.enabled);
	CHECK(without.rayReflections.why.find("the ray-traced shadows' path") != std::string::npos);

	capabilities.cpu = true;
	const DevicePaths slow = ChoosePaths(capabilities, {.rayShadows = true});
	CHECK_FALSE(slow.rayReflections.enabled);
	CHECK(slow.rayReflections.why.find("--ray-reflections") != std::string::npos);
	CHECK(
	    ChoosePaths(capabilities, {.rayShadows = true, .rayReflections = true}).rayReflections.enabled);
}


TEST_CASE("Device paths: glossy reflections are asked for, on the traced reflections")
{
	DeviceCapabilities capabilities = Lavapipe();
	CHECK(ChoosePaths(capabilities, {}).glossyReflections.off == PathOff::Switched);
	const PathSettings glossy{.glossyReflections = GlossyReflections::High};
	CHECK(ChoosePaths(capabilities, glossy).glossyReflections.enabled);
	const DevicePaths without = ChoosePaths(
	    capabilities, {.rayReflections = false, .glossyReflections = GlossyReflections::High});
	CHECK(without.glossyReflections.off == PathOff::RayReflections);

	capabilities.cpu = true;
	CHECK(ChoosePaths(capabilities, glossy).glossyReflections.off == PathOff::Cpu);
	const PathSettings asked{
	    .rayShadows = true, .rayReflections = true, .glossyReflections = GlossyReflections::High};
	CHECK(ChoosePaths(capabilities, asked).glossyReflections.enabled);
	capabilities.rayQuery = false;
	CHECK(ChoosePaths(capabilities, asked).glossyReflections.off == PathOff::Device);
}


TEST_CASE("Device paths: soft shadows are asked for, on the traced shadows")
{
	DeviceCapabilities capabilities = Lavapipe();
	CHECK(ChoosePaths(capabilities, {}).softShadows.off == PathOff::Switched);
	CHECK(ChoosePaths(capabilities, {.softShadows = true}).softShadows.enabled);
	const DevicePaths without = ChoosePaths(capabilities, {.rayShadows = false, .softShadows = true});
	CHECK(without.softShadows.off == PathOff::RayShadows);

	capabilities.cpu = true;
	CHECK(ChoosePaths(capabilities, {.softShadows = true}).softShadows.off == PathOff::Cpu);
	CHECK(ChoosePaths(capabilities, {.rayShadows = true, .softShadows = true}).softShadows.enabled);
	capabilities.rayQuery = false;
	CHECK(ChoosePaths(capabilities, {.softShadows = true}).softShadows.off == PathOff::Device);
}


TEST_CASE("Device paths: the views of cost need what a device may lack, and nothing else does")
{
	DeviceCapabilities capabilities = Lavapipe();
	const DevicePaths without = ChoosePaths(capabilities, {});
	CHECK(without.costViews.off == PathOff::Device);
	CHECK(without.costViews.why.find("fragmentStoresAndAtomics") != std::string::npos);
	CHECK(without.meshlets.enabled);
	capabilities.fragmentStoresAndAtomics = true;
	CHECK(ChoosePaths(capabilities, {}).costViews.why.find("geometryShader") != std::string::npos);
	capabilities.geometryShader = true;
	CHECK(ChoosePaths(capabilities, {}).costViews.enabled);
}


TEST_CASE("Device paths: the UI has several samples a pixel, but on a CPU only where it is asked for")
{
	DeviceCapabilities capabilities = Lavapipe();
	CHECK(ChoosePaths(capabilities, {}).uiSamples == VK_SAMPLE_COUNT_4_BIT);
	const DevicePaths off = ChoosePaths(capabilities, {.smoothUi = false});
	CHECK(off.uiSamples == VK_SAMPLE_COUNT_1_BIT);
	CHECK(off.smoothUi.off == PathOff::Switched);
	capabilities.cpu = true;
	CHECK(ChoosePaths(capabilities, {}).uiSamples == VK_SAMPLE_COUNT_1_BIT);
	CHECK(ChoosePaths(capabilities, {}).smoothUi.off == PathOff::Cpu);
	CHECK(ChoosePaths(capabilities, {.smoothUi = true}).uiSamples == VK_SAMPLE_COUNT_4_BIT);
}


TEST_CASE("Device paths: the UI stencil is the stencil alone, else one beside a depth, unless forced")
{
	DeviceCapabilities capabilities = Lavapipe();
	DevicePaths paths = ChoosePaths(capabilities, {});
	CHECK(paths.uiStencil == VK_FORMAT_S8_UINT);
	CHECK(paths.uiStencilWhy.empty());

	capabilities.stencilS8 = false;
	paths = ChoosePaths(capabilities, {});
	CHECK(paths.uiStencil == VK_FORMAT_D24_UNORM_S8_UINT);
	CHECK(paths.uiStencilWhy == "the device lacks S8_UINT");
	capabilities.stencilD24S8 = false;
	CHECK(ChoosePaths(capabilities, {}).uiStencil == VK_FORMAT_D32_SFLOAT_S8_UINT);

	// A fallback forced on a device that would choose the stencil alone, so a run draws it.
	paths = ChoosePaths(Lavapipe(), {.uiStencil = "d24"});
	CHECK(paths.uiStencil == VK_FORMAT_D24_UNORM_S8_UINT);
	CHECK(paths.uiStencilWhy == "forced (--ui-stencil d24)");
	CHECK(ChoosePaths(Lavapipe(), {.uiStencil = "d32"}).uiStencil == VK_FORMAT_D32_SFLOAT_S8_UINT);

	// A format the device lacks, or none, is refused rather than drawn with another.
	CHECK_THROWS_WITH_AS(
	    ChoosePaths(capabilities, {.uiStencil = "d24"}),
	    "--ui-stencil d24: the device lacks D24_UNORM_S8_UINT as an attachment", std::runtime_error);
	CHECK_THROWS_AS(ChoosePaths(Lavapipe(), {.uiStencil = "d16"}), std::runtime_error);
	capabilities.stencilD32S8 = false;
	CHECK_THROWS_AS(ChoosePaths(capabilities, {}), std::runtime_error);
}


TEST_CASE("Device capabilities: the log carries the version, the limits and each path")
{
	DeviceCapabilities capabilities = Lavapipe();
	capabilities.maxMeshOutputVertices = 256;
	capabilities.maxMeshOutputPrimitives = 256;
	const std::vector<std::string> lines =
	    DescribeCapabilities(capabilities, ChoosePaths(capabilities, {.rayTracing = false}));
	CHECK(Jettison::Test::Contains(lines, "Vulkan 1.4.0"));
	CHECK(Jettison::Test::Contains(lines, "at most 256 vertices and 256 primitives"));
	CHECK(Jettison::Test::Contains(lines, "Path meshlets: on"));
	CHECK(Jettison::Test::Contains(lines, "Path ray tracing: off, turned off"));
	CHECK(Jettison::Test::Contains(lines, "Path ray-traced shadows: off, the device lacks"));
	CHECK(Jettison::Test::Contains(lines, "Path mega geometry: off"));
	CHECK(
	    Jettison::Test::Contains(
	        lines, "Stencil formats: S8_UINT yes, D24_UNORM_S8_UINT yes, D32_SFLOAT_S8_UINT yes"));
	CHECK(Jettison::Test::Contains(lines, "UI stencil: S8_UINT"));
	CHECK(
	    Jettison::Test::Contains(
	        DescribeCapabilities(capabilities, ChoosePaths(capabilities, {.uiStencil = "d32"})),
	        "UI stencil: D32_SFLOAT_S8_UINT, forced (--ui-stencil d32)"));
}
