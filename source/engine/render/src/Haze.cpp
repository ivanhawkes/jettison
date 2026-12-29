#include <jettison/render/Haze.h>

#include <algorithm>

#include <jettison/scene/Components.h>

namespace Jettison::Render
{
namespace Glsl
{
using namespace glm;
#include "haze.glsl"
} // namespace Glsl

static_assert(sizeof(Glsl::Haze) == sizeof(GpuHaze));


GpuHaze PackHaze(const Scene::HazeComponent &haze, const glm::dmat4 &world, const glm::dvec3 &camera)
{
	GpuHaze packed;
	packed.light = glm::vec4{haze.color, haze.density};
	if (haze.height > 0.0f)
	{
		const glm::dvec3 rise = glm::normalize(glm::dvec3{world[1]}) / double{haze.height};
		packed.rise = glm::vec4{glm::dvec4{rise, glm::dot(rise, camera - glm::dvec3{world[3]})}};
	}
	return packed;
}


HazeSample HazeAlong(const GpuHaze &haze, const glm::vec3 &from, const glm::vec3 &way, float distance)
{
	const Glsl::Veil veil = Glsl::HazeVeil({haze.light, haze.rise, haze.air}, from, way, distance);
	return {veil.light, veil.through};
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
