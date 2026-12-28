#pragma once

#include <glm/glm.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace Jettison::Geometry
{
class GltfFile;

// What a level that turns a normal by its whole length strays by, as a share of the size of what is
// simplified together, for every simplifier that makes one. By shape alone a level of flat plates has
// their bevels' light drawn out over them at no error at all. Of the weights tried, from 0.02 to 1, the
// least at which a panel's plates stay flat in the light; more costs rocks and ground triangles
// for normals nobody sees move (docs/rendering.md, "Light on the levels").
inline constexpr float kNormalWeight = 0.1f;

inline constexpr std::array<float, 3> kNormalWeights{kNormalWeight, kNormalWeight, kNormalWeight};

// A mesh's triangles at rest, its primitives' together, and the vertices they use.
struct Surface
{
	std::vector<glm::dvec3> positions;
	std::vector<std::array<std::uint32_t, 3>> triangles;
};

// How far two surfaces, of a triangle or more each, lie apart: the furthest any vertex of either lies
// from the other's triangles. The same two give the same number.
float SurfaceDistance(const Surface &surface, const Surface &other);

// How far two of a file's meshes lie apart at rest (SurfaceDistance), in their own units, over all the
// primitives of each. The cook measures an authored level against the finest this way
// (docs/rendering.md, "The cooked model"). The same file gives the same number. Throws
// std::runtime_error naming the file for a mesh with no triangles, or a primitive that is not triangles
// or has an index outside its vertices.
float MeshDistance(const GltfFile &file, std::size_t mesh, std::size_t other);
} // namespace Jettison::Geometry
