#pragma once

#include <glm/glm.hpp>

namespace Jettison::Scene
{
struct ForceFieldComponent;

// What pushes light things about (docs/rendering-effects.md, "Fields"): a scene's fields as the shaders
// take them, whose arithmetic is assets/shaders/include/fields.glsl. A field is the same to all that
// read it, whatever frame each keeps its places in: particles in their emitter's, and clothes here.

// A field from one reader's frame, std430: fields.glsl's Field.
struct GpuField
{
	// The reader's frame to the field's own: a turn and a move, its -Z the way its entity points.
	glm::mat4 toOwn{1.0f};

	// x: its ForceFieldKind, y: its reach, z: its strength, w: its largest eddies' size.
	glm::vec4 shape{0.0f};

	// x: how far a turbulence is through its turn, from 0 to 1.
	glm::vec4 moment{0.0f};
};
static_assert(sizeof(GpuField) == 96);

// A field as the frame found it: where it is in the system frame, without scale, and all of it that is
// the same from any frame.
struct FieldInput
{
	glm::dmat4 placed{1.0};
	GpuField field;
};

// A matrix's turn and move, without its scale: each axis at unit length.
glm::dmat4 WithoutScale(const glm::dmat4 &matrix);

// A field at the presentation's time in seconds, by its entity's world transform.
FieldInput FieldAt(const ForceFieldComponent &field, const glm::dmat4 &world, double seconds);

// The field from a reader's frame, which has no scale.
GpuField FieldFrom(const FieldInput &input, const glm::dmat4 &frame);

// How fast a field has the air go at a place of the reader's frame, in metres a second: none for a
// pull.
glm::vec3 AirAt(const GpuField &field, const glm::vec3 &place);
} // namespace Jettison::Scene
