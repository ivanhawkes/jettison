#pragma once

#include <glm/vec3.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include <jettison/ai/Navigation.h>
#include <jettison/physics/Shape.h>

namespace Jettison::Bake
{
// A triangle of what is solid, in the mesh's axes, counter-clockwise seen from outside, and its
// surface: 0, or one past its place among those the walker's costs name. A solid's, by a number from 1
// that no other has, close it, and nobody walks inside; 0 is of no solid.
struct GroundTriangle
{
	std::array<glm::dvec3, 3> corners;
	std::uint8_t surface{0};
	std::uint32_t solid{0};
};

// The surfaces a walker's mesh keeps apart, in order: those its costs name.
std::vector<std::string> SurfacesOf(const Ai::WalkerDefinition &walker);

// Adds a shape's triangles, where it is placed. Throws as Physics::SurfaceTriangles does.
void AddSolid(
    std::string_view name, const Physics::ShapeDefinition &shape, const glm::dvec3 &place,
    std::span<const std::string> surfaces, std::vector<GroundTriangle> &ground);

// The tiles of a mesh to bake: a square of them, from a row and a column, each so many metres a side.
struct TileRange
{
	std::int32_t row{0};
	std::int32_t column{0};
	std::int32_t rows{0};
	std::int32_t columns{0};
	double side{0.0};
};

// A tile's side, in metres, where nothing asks for another.
inline constexpr double kTileSide = 32.0;

// Those that hold all of the ground, kTileSide each.
TileRange TilesOver(std::span<const GroundTriangle> ground);

// Runs a body for each index below a count, on however many threads, and returns once each has run.
using Loop = std::function<void(std::size_t, const std::function<void(std::size_t)> &)>;

// The mesh of those tiles for a walker. Ground past their edges, as far as the walker's breadth, is
// looked at too, so that tiles baked apart meet. The same ground gives the same piece in every build
// and by any loop. Throws std::runtime_error naming the piece where Recast fails.
Ai::NavigationPiece BakePiece(
    std::string_view name, const Ai::WalkerDefinition &walker, std::span<const GroundTriangle> ground,
    const TileRange &tiles, const Loop &loop);

// A mesh file to bake: its path, a hash of all it is made of, and what makes its bytes.
struct NavigationFile
{
	std::string output;
	std::uint64_t key{0};
	std::function<std::vector<std::byte>(const Loop &)> bake;
};

// What defs/navigation of a cooked tree asks for, a file a cluster of a terrain or else one a place,
// for each of its walkers. Throws std::runtime_error naming the definition for one that is wrong, or
// that names a walker, a terrain or a collision file the tree has not.
std::vector<NavigationFile> NavigationFiles(const std::filesystem::path &cooked);
} // namespace Jettison::Bake
