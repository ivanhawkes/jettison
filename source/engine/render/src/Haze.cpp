#include <jettison/render/Haze.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <numbers>

#include <jettison/scene/Components.h>

namespace Jettison::Render
{
namespace Glsl
{
using namespace glm;
#include "fog.glsl"
#include "haze.glsl"
} // namespace Glsl

static_assert(Glsl::kMostFogs == kMostFogs);

namespace
{
// How far from square to each other a volume's axes are let be before it is taken to lean.
constexpr double kLeans = 1.0e-6;


// A box's axes as the programs have them: a place's, in half sides from its middle; none for one of no
// size.
bool PackBox(const glm::dmat4 &world, const glm::dvec3 &camera, std::array<glm::vec4, 3> &packed)
{
	const glm::dmat3 halfSides{world};
	if (glm::determinant(halfSides) == 0.0)
		return false;
	const glm::dmat3 toBox = glm::transpose(glm::inverse(halfSides));
	const glm::dvec3 from = camera - glm::dvec3{world[3]};
	for (glm::length_t axis = 0; axis < 3; ++axis)
		packed.at(static_cast<std::size_t>(axis)) =
		    glm::vec4{glm::dvec4{toBox[axis], glm::dot(toBox[axis], from)}};
	return true;
}
} // namespace


GpuHaze PackHaze(const Scene::HazeComponent &haze, const glm::dmat4 &world, const glm::dvec3 &camera)
{
	GpuHaze packed;
	packed.light = glm::vec4{haze.color, haze.density};
	packed.albedo = glm::vec4{haze.albedo, 0.0f};
	if (haze.boxed)
	{
		// A box of no size has none of it.
		if (!PackBox(world, camera, packed.toBox))
			return {};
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


WaterSample WaterAlong(
    const GpuUnderwater &water, const glm::vec3 &from, const glm::vec3 &way, float distance,
    const glm::vec3 &light)
{
	Glsl::Underwater source;
	static_assert(sizeof(source) == sizeof(water));
	std::memcpy(&source, &water, sizeof(water));
	const float inWater = Glsl::WayInWater(source, from, way, distance);
	const Glsl::Veil veil = Glsl::WaterVeil(source, from, way, inWater, light);
	return {{veil.light, veil.through}, inWater};
}


Math::DSphere FogBounds(const Scene::FogComponent &fog, const glm::dmat4 &world)
{
	const glm::dvec3 sides{
	    glm::length(glm::dvec3{world[0]}), glm::length(glm::dvec3{world[1]}),
	    glm::length(glm::dvec3{world[2]})};

	// A ball's farthest is its longest side, and a box's its corner; neither more than that where a
	// parent's uneven scale leans it.
	const bool leans = std::abs(glm::dot(glm::dvec3{world[0]}, glm::dvec3{world[1]})) +
	                       std::abs(glm::dot(glm::dvec3{world[1]}, glm::dvec3{world[2]})) +
	                       std::abs(glm::dot(glm::dvec3{world[2]}, glm::dvec3{world[0]})) >
	                   kLeans * glm::dot(sides, sides);
	const bool ball = fog.shape == Scene::FogShape::Ball;
	const double radius = leans  ? sides.x + sides.y + sides.z
	                      : ball ? std::max({sides.x, sides.y, sides.z})
	                             : glm::length(sides);
	return {glm::dvec3{world[3]}, radius};
}


GpuFog PackFog(
    const Scene::FogComponent &fog, const glm::dmat4 &world, const glm::dvec3 &camera, float density,
    double time)
{
	GpuFog packed;
	if (!PackBox(world, camera, packed.toBox))
		return {};
	packed.light = glm::vec4{fog.color, density};
	packed.albedo = glm::vec4{fog.albedo, fog.shape == Scene::FogShape::Ball ? 1.0f : 0.0f};
	const glm::vec3 edge = fog.edge.value_or(glm::vec3{Scene::kFogEdge});
	packed.edge = glm::vec4{edge, fog.noise};
	packed.edgeOpposite = glm::vec4{fog.edgeOpposite.value_or(edge), 0.0f};

	// In double and within a turn, which every wave has a whole number of, so that billows that have
	// drifted for a day drift as smoothly.
	constexpr double kTurn = 2.0 * std::numbers::pi;
	const double turnsAMetre = 1.0 / double{fog.noiseSize};
	for (glm::length_t axis = 0; axis < 3; ++axis)
	{
		packed.billows[axis] =
		    static_cast<float>(kTurn * turnsAMetre * glm::length(glm::dvec3{world[axis]}));
		const double turns = double{fog.drift[axis]} * time * turnsAMetre;
		packed.drift[axis] = static_cast<float>(kTurn * (turns - std::floor(turns)));
	}
	const Math::DSphere about = FogBounds(fog, world);
	packed.about = glm::vec4{glm::dvec4{about.centre - camera, about.radius}};
	return packed;
}


float FogThickness(const GpuFog &fog, const glm::vec3 &from, const glm::vec3 &way, float distance)
{
	Glsl::Fog source;
	static_assert(sizeof(source) == sizeof(fog));
	std::memcpy(&source, &fog, sizeof(fog));
	return Glsl::FogAlong(source, from, way, distance).thickness;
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
