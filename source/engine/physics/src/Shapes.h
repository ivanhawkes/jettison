#pragma once

#include <Jolt/Jolt.h>
// Jolt.h has to come first.
#include <Jolt/Physics/Collision/Shape/Shape.h>
#include <Jolt/Physics/Collision/Shape/SubShapeID.h>

#include <glm/vec3.hpp>

#include <cstdint>
#include <memory>
#include <optional>
#include <string_view>
#include <vector>

#include <jettison/physics/Shape.h>

namespace Jettison::Physics::Detail
{
// The farthest a shape's point or size reaches, in metres. A shape is a model's, about its body, and
// in float a coordinate past this is held to a metre, which no shape a body collides as is; within it
// Jolt's convex builder, which takes a face's area squared, a coordinate to the fourth power, stays
// far inside a float. A point at 1.8e31 m from a fuzzed collision file overflowed it, and Jolt asserted
// (normal_len > 0, ConvexHullBuilder::DetermineMaxError) where it should have refused (2026-11-28).
inline constexpr float kMaxCoordinate = 1.0e7f;

// The most surfaces a height field's squares are of, which a byte a square can tell apart.
inline constexpr std::size_t kMostSurfaces = 256;

// The Jolt shape a definition describes. Throws std::invalid_argument naming the shape for one
// that does not describe a shape: a mesh whose indices are not whole triangles or name vertices it
// does not have, sizes that are not positive and finite, an offset or turn that places nothing, a
// compound of no parts, or anything Jolt itself refuses; a part's problem names the part.
//
// A box's and a cylinder's rounded edges (Jolt's convex radius, which makes contacts cheaper and
// steadier) are Jolt's default 5 cm, less on a shape too small for that, so a small shape is still
// the size it says.
JPH::RefConst<JPH::Shape> BuildShape(std::string_view name, const ShapeDefinition &shape);

// The same about its own centre, before its offset and turn place it.
JPH::RefConst<JPH::Shape> BuildCentred(std::string_view name, const ShapeDefinition &shape);

// A mesh or a height field, or a compound with one among its parts: what has no inside, all through.
bool HasMesh(const ShapeDefinition &shape);

// The smallest sphere about the origin holding the shape as its definition has it, or for one
// offset, the smallest about its centre widened by its offset, which holds it if not always closely.
// Jolt's own bounds are a box, whose corner is a ball's radius times √3 from its centre.
double BoundingRadius(const ShapeDefinition &shape);

struct ShapeEntry
{
	JPH::RefConst<JPH::Shape> shape;
	bool mesh{false};
	double radius{0.0};

	// What it was built from (FindShapeDefinition).
	ShapeDefinition definition;

	// What was read with it, a piece's (PhysicsWorld::ReadWithPieces).
	std::vector<std::shared_ptr<const void>> beside{};
};

// The index in its definition's parts of the part of a compound that a hit's sub-shape is on, for a
// shape BuildShape built; 0 for a shape that is not a compound, or one of a single part, which Jolt
// builds as that part alone.
std::uint32_t PartOf(const JPH::Shape &shape, const JPH::SubShapeID &id);

// The index in its height field's surfaces of what a hit's square is of, 0 for a hit on anything else.
std::uint32_t SurfaceIndexOf(const JPH::Shape &shape, const JPH::SubShapeID &id);

// Two bodies a ray meets no further apart than this, in metres, are level, and the lower entity's hit
// is the nearer: past a float's error over the length of a shape a kilometre across.
inline constexpr double kLevelDistance = 1.0e-4;

// The stretch of a ray that passes a shape, in metres along it.
struct RaySpan
{
	double from{0.0};
	double length{0.0};
};

// Where the ray passes the sphere about the shape, its origin from Jolt's centre of mass and its
// direction of unit length, or nothing. Jolt casts in floats, whose error over kilometres is a small
// shape's size (from 5 km, every ray tried within half a metre of a sphere of 1 m radius hit it), so it
// is given this stretch alone.
std::optional<RaySpan> SpanNear(
    const JPH::Shape &shape, const glm::dvec3 &origin, const glm::dvec3 &along, double maxDistance);

// What a ray met on a shape: how far along it in metres, Jolt's surface normal there in the shape's
// axes, the part (PartOf) and the surface (SurfaceIndexOf).
struct ShapeHit
{
	double distance{0.0};
	glm::vec3 normal{0.0f};
	std::uint32_t part{0};
	std::uint32_t surface{0};
};

// The first point of a shape BuildShape built that a ray meets, the ray in the shape's own axes from
// its origin, not from Jolt's centre of mass, which a compound's is moved to; its direction is of unit
// length. A ray from inside a
// convex part meets it at once; one from inside a mesh passes out through it.
std::optional<ShapeHit> CastRayOnShape(
    const JPH::Shape &shape, const glm::dvec3 &origin, const glm::dvec3 &along, double maxDistance);
} // namespace Jettison::Physics::Detail
