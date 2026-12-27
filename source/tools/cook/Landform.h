#pragma once

#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include <glm/mat3x3.hpp>
#include <glm/vec3.hpp>

#include <jettison/geometry/GltfBuilder.h>
#include <jettison/geometry/GltfFile.h>
#include <jettison/physics/Shape.h>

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

// Which of the terrain's materials a material of a landform's model is laid of, by its name: "ground"
// is what is painted and laid by rule where it stands, an empty name, and "ground-<material>" that one,
// each with the rules by slope over it. None for a material of the library.
std::optional<std::string> GroundNamed(std::string_view material);

// What a landform's model draws, a part a primitive, each placed by the turn and then the place. Throws
// std::runtime_error naming the model for one that is posed or has a primitive with no normals.
std::vector<Geometry::ModelPart> LandformParts(
    const Geometry::GltfFile &model, const glm::dmat3 &turn, const glm::dvec3 &place);

// Gives each corner of the parts laid of the ground, for its colour, the share of the light from all
// round that reaches it among what is solid of its cluster, the ground and itself included, from where
// the parts' origin is in that: what a tile's far image keeps in its alpha (FarGround.h's SkySeen), and
// besides what is sent on from one surface to another, without which a cave would be black a few steps
// in.
void ShadeBySky(
    std::span<Geometry::ModelPart> parts, const Physics::ShapeDefinition &cluster,
    const glm::dvec3 &origin);
} // namespace Jettison::Cook
