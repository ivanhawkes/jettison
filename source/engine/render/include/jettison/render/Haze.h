#pragma once

#include <glm/glm.hpp>

#include <jettison/math/Bounds.h>
#include <jettison/render/FrameData.h>

namespace Jettison::Scene
{
struct HazeComponent;
}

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

// Whether a thing, in render space, may be seen through a body's air: the way to its far side comes
// under the air's top.
bool SeenThroughAir(const GpuAtmosphere &air, const Math::DSphere &thing);
} // namespace Jettison::Render
