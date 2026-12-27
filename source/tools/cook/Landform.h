#pragma once

#include <string>
#include <string_view>

#include <glm/vec3.hpp>

namespace Jettison::Cook
{
// A model set into a terrain's ground, a cave's, a cliff's or a boulder's (docs/terrain.md, "Holes, and
// what is set into the ground"): a file each, defs/landforms/<terrain>/<name>.yaml. It is drawn with
// its cluster, and is solid as its model's collision file has it.
inline constexpr std::string_view kLandformsDirectory = "defs/landforms/";

struct LandformSource
{
	// Its file, for what is said of it.
	std::string path;
	std::string model;

	// Where its origin stands, in metres along the world's axes, and the degrees it is turned about Y.
	glm::dvec3 place{0.0};
	double turn{0.0};

	// What it is to a foot or a wheel, as its model's own parts have it when empty.
	std::string surface;
};

// Throws std::runtime_error naming the path for text that is not one, or a value out of range.
LandformSource ReadLandform(std::string_view text, const std::string &path);
} // namespace Jettison::Cook
