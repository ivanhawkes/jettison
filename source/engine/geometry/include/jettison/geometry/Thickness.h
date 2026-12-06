#pragma once

#include <span>
#include <vector>

#include <glm/vec3.hpp>

namespace Jettison::Geometry
{
// The most thickness the cook bakes: skin lets nothing through past a few millimetres, and a ray
// that leaves no flesh within it counts as this far.
inline constexpr float kMaxThickness = 0.05f;

// How thick a mesh is behind each of the given points (J105; docs/rendering.md, "Skin"), in the
// mesh's units, up to kMaxThickness: the harmonic mean of the distances to the mesh's nearest
// triangle, either face, along rays into the mesh spread evenly over a cone about each point's
// normal turned inwards, so a slab reads close to its depth and a thin edge as thin. triangles holds
// three corners a triangle. The same points, normals and triangles give the same thicknesses.
std::vector<float> BakeThickness(
    std::span<const glm::vec3> points, std::span<const glm::vec3> normals,
    std::span<const glm::vec3> triangles);
} // namespace Jettison::Geometry
