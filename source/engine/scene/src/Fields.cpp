#include <jettison/scene/Fields.h>

#include <cmath>
#include <cstdint>

#include <jettison/scene/Components.h>

namespace Jettison::Scene
{
// The shaders' own source, as C++: it is written in the subset of GLSL that GLM accepts.
namespace Glsl
{
using namespace glm;
#include "fields.glsl"
} // namespace Glsl

static_assert(Glsl::kFieldWind == static_cast<std::uint32_t>(ForceFieldKind::Wind));
static_assert(Glsl::kFieldPull == static_cast<std::uint32_t>(ForceFieldKind::Pull));
static_assert(Glsl::kFieldWhirl == static_cast<std::uint32_t>(ForceFieldKind::Whirl));
static_assert(Glsl::kFieldTurbulence == static_cast<std::uint32_t>(ForceFieldKind::Turbulence));

namespace
{
// A turbulence's largest eddies come round once in the time that this, in metres a second, takes to
// cross one: by their size and not by its strength, so that one which swells does not jump.
constexpr double kEddyPace = 0.25;
} // namespace


glm::dmat4 WithoutScale(const glm::dmat4 &matrix)
{
	glm::dmat4 rigid{1.0};
	for (int axis = 0; axis < 3; ++axis)
	{
		const glm::dvec3 column{matrix[axis]};
		const double length = glm::length(column);
		rigid[axis] = glm::dvec4{length > 0.0 ? column / length : glm::dvec3{0.0}, 0.0};
	}
	rigid[3] = matrix[3];
	return rigid;
}


FieldInput FieldAt(const ForceFieldComponent &field, const glm::dmat4 &world, double seconds)
{
	const double turns = seconds * kEddyPace / (double{field.size} * Glsl::kEddyTurns);
	FieldInput input;
	input.placed = WithoutScale(world);
	input.field.shape = {static_cast<float>(field.kind), field.reach, field.strength, field.size};
	input.field.moment.x = static_cast<float>(turns - std::floor(turns));
	return input;
}


GpuField FieldFrom(const FieldInput &input, const glm::dmat4 &frame)
{
	GpuField field = input.field;
	field.toOwn = glm::mat4{glm::inverse(input.placed) * frame};
	return field;
}


glm::vec3 AirAt(const GpuField &field, const glm::vec3 &place)
{
	return Glsl::PushAt({field.toOwn, field.shape, field.moment}, place).air;
}
} // namespace Jettison::Scene
