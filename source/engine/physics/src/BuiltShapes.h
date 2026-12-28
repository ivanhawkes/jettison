#pragma once

#include <Jolt/Jolt.h>
// Jolt.h has to come first.
#include <Jolt/Physics/Collision/Shape/Shape.h>

#include <string_view>

#include <jettison/physics/Shape.h>

namespace Jettison::Physics::Detail
{
// A height field or a mesh as Jolt has it, to be kept.
BuiltShape Keep(const JPH::Shape &shape);

// The shape of a definition's BuiltShape, about its own centre. Jolt reads its own bytes unchecked, so
// all that it goes by in them is checked here first: they may be a mod's. Throws std::invalid_argument
// naming the shape for another Jolt's, whatever its bytes are, and for bytes that are not a whole shape
// of the definition's kind.
JPH::RefConst<JPH::Shape> Restore(std::string_view name, const ShapeDefinition &shape);

// How far from its centre a mesh kept so reaches, by the corners of its box.
double KeptReach(const BuiltShape &mesh);
} // namespace Jettison::Physics::Detail
