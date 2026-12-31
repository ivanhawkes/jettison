#pragma once

#include <glm/glm.hpp>

#include <jettison/math/Bounds.h>
#include <jettison/render/FrameData.h>

namespace Jettison::Scene
{
struct FogComponent;
struct HazeComponent;
} // namespace Jettison::Scene

namespace Jettison::Render
{
// The scene's haze as the programs read it (haze.glsl), and that source on the CPU, which the render
// suite checks against sums over many small steps. Lengths are metres in render space, the camera at
// the origin.

// A haze whose base and up are its entity's.
GpuHaze PackHaze(const Scene::HazeComponent &haze, const glm::dmat4 &world, const glm::dvec3 &camera);

// What a way of so many metres from a place adds, in nits, and the share of what is behind it that it
// lets through.
struct HazeSample
{
	glm::vec3 light{0.0f};
	glm::vec3 through{1.0f};
};

HazeSample HazeAlong(const GpuHaze &haze, const glm::vec3 &from, const glm::vec3 &way, float distance);

// The same of the water a camera is in, of the part of the way that lies in it, and how many metres
// that is; by a light that would leave a white matt surface at the water's top so bright, in nits.
struct WaterSample
{
	HazeSample veil;
	float inWater{0.0f};
};

WaterSample WaterAlong(
    const GpuUnderwater &water, const glm::vec3 &from, const glm::vec3 &way, float distance,
    const glm::vec3 &light);

// The ball about a volume of fog, in the world.
Math::DSphere FogBounds(const Scene::FogComponent &fog, const glm::dmat4 &world);

// A volume of fog of a density a metre, its billows where they have drifted to by a presentation time,
// in seconds.
GpuFog PackFog(
    const Scene::FogComponent &fog, const glm::dmat4 &world, const glm::dvec3 &camera, float density,
    double time);

// How thick a volume is along a way of so many metres from a place: e to the less of it is let through.
float FogThickness(const GpuFog &fog, const glm::vec3 &from, const glm::vec3 &way, float distance);

// Whether a thing, in render space, may be seen through a body's air: the way to its far side comes
// under the air's top.
bool SeenThroughAir(const GpuAtmosphere &air, const Math::DSphere &thing);
} // namespace Jettison::Render
