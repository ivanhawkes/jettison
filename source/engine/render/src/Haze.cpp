#include <jettison/render/Haze.h>

#include <algorithm>
#include <cstring>

#include <jettison/scene/Components.h>

namespace Jettison::Render
{
namespace Glsl
{
using namespace glm;
#include "haze.glsl"
} // namespace Glsl


GpuHaze PackHaze(const Scene::HazeComponent &haze, const glm::dmat4 &world, const glm::dvec3 &camera)
{
	GpuHaze packed;
	packed.light = glm::vec4{haze.color, haze.density};
	packed.albedo = glm::vec4{haze.albedo, 0.0f};
	if (haze.boxed)
	{
		const glm::dmat3 halfSides{world};

		// A box of no size has none of it.
		if (glm::determinant(halfSides) == 0.0)
			return {};
		const glm::dmat3 toBox = glm::transpose(glm::inverse(halfSides));
		const glm::dvec3 from = camera - glm::dvec3{world[3]};
		for (glm::length_t axis = 0; axis < 3; ++axis)
			packed.toBox.at(static_cast<std::size_t>(axis)) =
			    glm::vec4{glm::dvec4{toBox[axis], glm::dot(toBox[axis], from)}};
		packed.air.y = 1.0f;
	}
	if (haze.height > 0.0f)
	{
		const glm::dvec3 rise = glm::normalize(glm::dvec3{world[1]}) / double{haze.height};
		packed.rise = glm::vec4{glm::dvec4{rise, glm::dot(rise, camera - glm::dvec3{world[3]})}};
	}
	return packed;
}


HazeSample HazeAlong(const GpuHaze &haze, const glm::vec3 &from, const glm::vec3 &way, float distance)
{
	Glsl::Haze source;
	static_assert(sizeof(source) == sizeof(haze));
	std::memcpy(&source, &haze, sizeof(haze));
	const float through = std::exp(-Glsl::HazeThicknessInBox(source, from, way, distance));
	return {glm::vec3{source.light} * (1.0f - through), glm::vec3{through}};
}


bool SeenThroughAir(const GpuAtmosphere &air, const Math::DSphere &thing)
{
	const glm::dvec3 centre{air.centreRadius};
	const double away = glm::length(thing.centre);
	const glm::dvec3 way = away > 0.0 ? thing.centre / away : glm::dvec3{0.0};
	const double nearest = std::clamp(glm::dot(centre, way), 0.0, away + thing.radius);
	return glm::length(way * nearest - centre) - thing.radius < double{air.shell.x};
}
} // namespace Jettison::Render
