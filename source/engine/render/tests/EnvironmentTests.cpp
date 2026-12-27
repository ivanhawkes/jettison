// When the environment's capture is rebaked for the bodies about the camera (render/vulkan/
// Environment.h), through the backend's private header.

#include "vulkan/Environment.h"

#include <doctest/doctest.h>

#include <glm/glm.hpp>

#include <algorithm>
#include <cmath>
#include <string>
#include <string_view>
#include <vector>

#include <jettison/profile/FrameEvents.h>
#include <jettison/vfs/FileSystem.h>

#include "DeviceFixture.h"

using namespace Jettison;
using namespace Jettison::Render;

namespace
{
CaptureLight PlanetAt(const glm::vec3 &centre, float radius)
{
	CaptureLight light;
	light.sunDirection = {0.0f, 1.0f, 0.0f, 1.0f};
	GpuCaptureBody body;
	body.body.atmosphere.centreRadius = glm::vec4{centre, radius};
	light.bodies.push_back(body);
	return light;
}
} // namespace


TEST_CASE("the capture is rebaked when a body or the sun has moved by more than a texel of it")
{
	// Ostra from Highport, 420 km up: the planet's centre 6,791 km away, 70 degrees across.
	const CaptureLight baked = PlanetAt({0.0f, -6.791e6f, 0.0f}, 6.371e6f);
	CHECK_FALSE(CaptureMoved(baked, baked));

	// Half a degree round the orbit is under the hundredth of a radian a texel allows; a degree is
	// over it.
	const auto turned = [](float angle)
	{ return PlanetAt(6.791e6f * glm::vec3{std::sin(angle), -std::cos(angle), 0.0f}, 6.371e6f); };
	CHECK_FALSE(CaptureMoved(baked, turned(0.0087f)));
	CHECK(CaptureMoved(baked, turned(0.0175f)));

	// Nearer by 1% is no bigger on the sky by 2%; nearer by 3% is.
	CHECK_FALSE(CaptureMoved(baked, PlanetAt({0.0f, -6.791e6f * 0.99f, 0.0f}, 6.371e6f)));
	CHECK(CaptureMoved(baked, PlanetAt({0.0f, -6.791e6f * 0.97f, 0.0f}, 6.371e6f)));

	// The sun turned by a degree, a body come or gone, or the sun gone.
	CaptureLight sunTurned = baked;
	sunTurned.sunDirection = {std::sin(0.0175f), std::cos(0.0175f), 0.0f, 1.0f};
	CHECK(CaptureMoved(baked, sunTurned));
	CaptureLight more = baked;
	more.bodies.push_back(baked.bodies.front());
	CHECK(CaptureMoved(baked, more));
	CaptureLight dark = baked;
	dark.sunDirection = glm::vec4{0.0f};
	CHECK(CaptureMoved(baked, dark));
}


TEST_CASE(
    "Environment: a lookup table's program built again bakes the table again, and a cube's is due")
{
	const TestDevice device;
	if (!device.context)
	{
		MESSAGE("no Vulkan device, not run: " << device.why);
		return;
	}
	Vfs::FileSystem assets;
	assets.AddMount({"base", JETTISON_ENGINE_ASSET_DIR, false});
	PipelineCache pipelines{device.context, assets};
	Environment environment{device.context, pipelines};
	Profile::StartFrame();
	environment.Init();

	// Each pipeline made is an event beside the frame by its program, the wait for them and the bake
	// its own.
	const Profile::Frame frame = Profile::EndFrame();
	const auto has = [&](std::string_view kind, std::string_view name, bool beside = false)
	{
		return std::ranges::any_of(
		    frame.events, [&](const Profile::FrameEvent &event)
		    { return event.kind == kind && event.name == name && event.beside == beside; });
	};
	CHECK(has("pipelines", "brdf_lut", true));
	CHECK(has("pipelines", "sky_capture", true));
	CHECK(has("pipelines", "waited for"));
	CHECK(has("sky light", "baked"));

	const VkImageView brdf = environment.GetBrdfLutView();
	const VkImageView skin = environment.GetSkinLutView();
	const auto rebuilt = [&](std::vector<std::string> programs)
	{ return environment.ProgramsRebuilt(programs); };

	// Another program's changes nothing of it.
	Environment::Rebuilt changed = rebuilt({"mesh"});
	CHECK_FALSE(changed.tables);
	CHECK_FALSE(changed.cubes);
	CHECK(environment.GetBrdfLutView() == brdf);

	// The split sum's table baked again, and the skin's left; the capture's program makes the cubes
	// due.
	changed = rebuilt({"brdf_lut", "sky_capture"});
	CHECK(changed.tables);
	CHECK(changed.cubes);
	CHECK(environment.GetBrdfLutView() != VK_NULL_HANDLE);
	CHECK(environment.GetSkinLutView() == skin);
	for (const char *program : {"prefilter_specular", "prefilter_irradiance"})
		CHECK(rebuilt({program}).cubes);
	CHECK(rebuilt({"skin_lut"}).tables);
}


TEST_CASE("the capture is rebaked when the sun's light or a body's look changes where they stand")
{
	const CaptureLight baked = PlanetAt({0.0f, -6.791e6f, 0.0f}, 6.371e6f);

	// The sun's irradiance doubled, and its size on the sky.
	CaptureLight brighter = baked;
	brighter.sunLight = {2.0f, 2.0f, 2.0f, 0.0f};
	CHECK(CaptureMoved(baked, brighter));
	CaptureLight wider = baked;
	wider.sunLight.w = 0.01f;
	CHECK(CaptureMoved(baked, wider));

	// A body's albedo, its air and its rings, at the same place and size.
	CaptureLight paler = baked;
	paler.bodies.front().albedo = {0.5f, 0.5f, 0.5f, 1.0f};
	CHECK(CaptureMoved(baked, paler));
	CaptureLight hazier = baked;
	hazier.bodies.front().body.atmosphere.rayleigh = {5.8e-6f, 1.35e-5f, 3.31e-5f, 8000.0f};
	CHECK(CaptureMoved(baked, hazier));
	CaptureLight ringed = baked;
	ringed.bodies.front().body.rings.shape = {0.8f, 3.0f, 1.0f, 0.0f};
	CHECK(CaptureMoved(baked, ringed));
}
