#pragma once

// GLM's configuration macros are set on the glm target in source/external, not here: they have to
// precede the first GLM include in every translation unit, which a header set them in can only do
// for the files that include it first.
#include <glm/glm.hpp>

#include <cstddef>
#include <cstdint>

namespace Jettison::Render
{
// One vertex of a mesh's fixed layout, as the mesh programs read it (assets/shaders/include/
// mesh_vertex.glsl), the position, normal and tangent, and the deform pass reads all of it by address,
// a word at a time (assets/shaders/deform.comp's kVertex* offsets, which the asserts below hold to
// this); the Vulkan backend describes its attributes to the pipeline. The tangent is the cook's
// (MikkTSpace): xyz along increasing U, w the sign of the bitangent, cross(normal, tangent) * w; zero
// for a mesh that has none, which a normal map then leaves alone. Its texture coordinate and colour
// sets are streams of their own, which the programs fetch by address (render/vulkan/Model.h).
struct Vertex
{
	glm::vec3 pos;
	glm::vec3 normal;
	glm::uvec4 joints{0};
	glm::vec4 weights{0.0f};
	glm::uvec4 joints1{0};
	glm::vec4 weights1{0.0f};
	glm::vec4 tangent{0.0f};

	bool operator==(const Vertex &other) const = default;
};
static_assert(sizeof(Vertex) == 104);
static_assert(offsetof(Vertex, normal) == 12);
static_assert(offsetof(Vertex, joints) == 24);
static_assert(offsetof(Vertex, weights) == 40);
static_assert(offsetof(Vertex, joints1) == 56);
static_assert(offsetof(Vertex, weights1) == 72);
static_assert(offsetof(Vertex, tangent) == 88);

// A level of detail: a run of a model's primitives, its geometric error, by which it is chosen, and how
// far its surface strays from the model's finest at the furthest (Geometry::MeshLevel), both in the
// model's own units. Every level has the primitives
// the first has, in the same order, so a primitive's material is the first level's primitive at the
// same place.
struct ModelLod
{
	std::uint32_t firstPrimitive{};
	std::uint32_t primitiveCount{};
	float error{};
	float stray{};
};

// A sphere around every vertex of the model, in its own space: what culling tests. A skinned model's
// pose moves its vertices out of it, so a skinned draw is never culled.
struct ModelBounds
{
	glm::vec3 center{0.0f};
	float radius{0.0f};
};
} // namespace Jettison::Render
