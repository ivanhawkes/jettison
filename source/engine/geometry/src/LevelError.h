#pragma once

#include <cstddef>

namespace Jettison::Geometry
{
class GltfFile;

// How far two of a file's meshes lie apart at rest, in their own units: the furthest any vertex of
// either lies from the other's triangles, over all the primitives of each. The cook measures an
// authored level against the finest this way (docs/rendering.md, "The cooked model"). The same file
// gives the same number. Throws std::runtime_error naming the file for a mesh with no triangles, or a
// primitive that is not triangles or has an index outside its vertices.
float MeshDistance(const GltfFile &file, std::size_t mesh, std::size_t other);
} // namespace Jettison::Geometry
