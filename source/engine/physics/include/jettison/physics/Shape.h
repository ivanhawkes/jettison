#pragma once

#include <glm/gtc/quaternion.hpp>
#include <glm/vec3.hpp>

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace Jettison::Physics
{
enum class ShapeKind : std::uint8_t
{
	Box,
	Sphere,
	Capsule,
	Cylinder,
	ConvexHull,
	Mesh,
	Compound,
	HeightField
};

// A square of ground by its heights, evenly spaced, from its corner at the origin: row after row along
// +Z, each along +X. Each square of four samples is two triangles that meet on the line from its corner
// of least X and Z to the one opposite, as Jolt cuts it, so what draws the ground has to cut it so too.
struct HeightField
{
	// Along each side, one more than its squares.
	std::uint32_t samples{0};

	// Between two samples, in metres.
	float spacing{1.0f};

	// What a height of 0 and one of 65535 stand for, in metres (HeightOf).
	float lowest{0.0f};
	float highest{1.0f};
	std::vector<std::uint16_t> heights;

	// What its squares may be of, in the game's own words, and which of those each is, row after row;
	// both empty for ground that is of one thing, its part's surface. A cast names the one it met
	// (CastHit::surface).
	std::vector<std::string> surfaces{};
	std::vector<std::uint8_t> squares{};

	// The samples that have no ground, by their places in heights: a triangle with a corner on one is
	// not there, to anything, and what draws the ground has to leave it out too. Optional, so that
	// ground of none is written as it was before there were any.
	std::optional<std::vector<std::uint32_t>> holes{};
};

// A height in metres, the same to the bit in every build: what draws the ground asks it too.
float HeightOf(const HeightField &field, std::uint16_t height);

// A shape as Jolt built it, in Jolt's own bytes, and which Jolt that was. A kilometre of ground is
// built in some 60 ms and read so in 1 or 2. For content a cook writes, which is cooked again with
// another Jolt, and never for a save.
struct BuiltShape
{
	std::uint64_t jolt{0};
	std::vector<std::uint8_t> bytes;
};

// A collision shape, in the body's own frame, in metres: a definition the game loads with the
// definition registry (Sim::DefinitionRegistry, from a directory of its choosing) and defines in
// the physics world by name, or defines in code. Bodies name it, so a save names it too and never
// holds its geometry. Only the fields its kind reads are used. Registered with Reflect as
// "Physics.Shape", every field Saved, by RegisterTypes.
//
// Floats, as Jolt keeps a shape: a shape is small beside the system it is in, and its body's
// position is what is in double precision.
struct ShapeDefinition
{
	ShapeKind kind{ShapeKind::Box};

	// Where the shape sits in its body, of any kind: its centre moved by the offset and turned by the
	// turn, in the body's axes, so a body's origin need not be its shape's centre (a wheel's axle, a
	// door's hinge). In a compound's part, where the part sits in the compound. A turn of no length
	// or one not finite is refused; any other is normalised.
	glm::vec3 offset{0.0f};
	glm::quat turn{1.0f, 0.0f, 0.0f, 0.0f};

	// Box: half of each side.
	glm::vec3 halfExtents{0.5f};

	// Sphere, Capsule and Cylinder.
	float radius{0.5f};

	// Capsule and Cylinder: half the length of the axis, along Y. A capsule's is its cylinder's,
	// without the caps.
	float halfHeight{0.5f};

	// ConvexHull: the points whose convex envelope it is.
	std::vector<glm::vec3> points;

	// Mesh: triangles, three indices each into vertices, counter-clockwise seen from outside. A
	// mesh has no inside, so it is for static and kinematic bodies only.
	std::vector<glm::vec3> vertices;
	std::vector<std::uint32_t> indices;

	// Compound: the shapes it is made of, each placed by its own offset and turn, at least one. A hit
	// on a compound names the part it hit by its index here (CastHit::part). A compound with a mesh
	// or a height field among its parts is a mesh to whatever refuses one.
	std::vector<ShapeDefinition> parts;

	// HeightField: the ground's heights. It has no inside either, as a mesh has none. Optional, as the
	// surface is.
	std::optional<HeightField> heightField{};

	// What it is of, in the game's own word (gravel), for what sounds of it or grips it (SurfaceOf): of
	// physics, a tyre alone reads it (Wheels.h). A part without one is of its
	// compound's. Optional, so a shape of none is written as one was before there were any.
	std::optional<std::string> surface{};

	// Mesh and HeightField: it as Jolt built it (BuiltParts), in place of its vertices and indices, or
	// its heights, squares and holes, which are then empty. Optional, as the surface is.
	std::optional<BuiltShape> built{};
};

// What a cast met of a shape is of, by the hit's part and surface (CastHit): the height field's
// square's, or the part's, or its compound's; empty for none. It is the shape's for as long as that
// lives.
std::string_view SurfaceOf(const ShapeDefinition &shape, std::uint32_t part, std::uint32_t surface);

// A triangle of what a shape collides as, its corners in the shape's axes and in metres, counter-
// clockwise seen from outside, and what it is of (SurfaceOf), the shape's for as long as that lives.
struct SurfaceTriangle
{
	std::array<glm::vec3, 3> corners;
	std::string_view surface;

	// Which of the shape's solids it closes, from 1; 0 for a mesh's or a height field's, which have no
	// inside.
	std::uint32_t solid{0};
};

// Every triangle of the shape as Jolt has it, holes left out, part after part: what is made of the
// ground, such as a navigation mesh, is then of what is stood on. A round shape's are a coarse cut of
// it. Throws std::invalid_argument naming the shape for one DefineShape would refuse.
std::vector<SurfaceTriangle> SurfaceTriangles(std::string_view name, const ShapeDefinition &shape);

// The heights of a height field's samples as Jolt has them, within a millimetre of those it was given,
// in the field's own axes and order, and none where there is no ground. Throws as SurfaceTriangles
// does, and std::invalid_argument for a shape that is not a height field.
std::vector<std::optional<float>> SampleHeights(std::string_view name, const ShapeDefinition &ground);
} // namespace Jettison::Physics
