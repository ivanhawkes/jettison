#pragma once

#include <entt/entt.hpp>
#include <glm/gtc/quaternion.hpp>
#include <glm/vec3.hpp>

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

#include <jettison/serialise/Migration.h>

namespace Jettison::Physics
{
// How a body moves. A static body stays where its Transform puts it and is moved only by writing
// the Transform again; a kinematic body follows its Transform, which its owner writes before
// physics runs (a body on its orbit), and pushes what it meets with the velocity that implies;
// a dynamic body is moved by physics, which writes its Transform and Velocity after every step; and a
// character is walked by physics at the velocity its controls ask for (Character.h), standing on what
// is under it and carried by it, its Transform and Velocity written after every step.
enum class BodyKind : std::uint8_t
{
	Static,
	Kinematic,
	Dynamic,
	Character
};

// A simulation entity in the physics world (PhysicsWorld.h): with a Sim::Transform and a
// Sim::InFrame, it is a body in that frame's physics, and one in no frame (a vehicle in
// transit between frames) is in none. Read when the body is made; a change to any field remakes the
// body at the next step, keeping its velocity. Registered with Reflect, every field Saved, by
// RegisterTypes; PhysicsWorld::Attach registers it with its chain (Migrations).
//
// Jolt keeps a body's properties in single precision, so these are floats: a double here would
// claim precision the body does not have.
struct Body
{
	BodyKind kind{BodyKind::Dynamic};

	// A shape defined in the physics world, by name (PhysicsWorld::DefineShape).
	std::string shape;

	// In kilograms, for a dynamic body, whose inertia is the shape's scaled to it, and for a
	// character, which presses down on what it stands on with it, none or more. Static and kinematic
	// bodies do not use it.
	float mass{0.0f};
	float friction{0.2f};
	float restitution{0.0f};

	// The fraction of velocity lost a second. Space has no drag, so both are zero unless a design
	// wants them.
	float linearDamping{0.0f};
	float angularDamping{0.0f};

	// A dynamic body swept along its motion each step rather than placed at its end, so it cannot
	// pass through what it meets: a piloted vehicle, which approaches a platform at tens of metres a
	// second and would cross a thin panel between two steps. Jolt sweeps it against each body by
	// their relative motion, so a vehicle and a platform both moving at a planet's orbital speed are
	// swept by the little that separates them. It costs a cast a step, so a load goes without. Each
	// part of its shape needs thickness: a flat convex hull cannot be swept.
	bool continuous{false};

	// A body that meets nothing and reports what enters it (PhysicsWorld::Contacts): a doorway, or
	// a zone a game's rule watches. It detects dynamic bodies, never static or kinematic ones, and
	// pushes none. A sensor never sleeps, so a vehicle come to rest inside it is still reported inside;
	// it is placed rather than swept, so it is not continuous, and a body fast enough to cross it
	// between two steps is not seen.
	bool sensor{false};

	// The layer the body is in (LayerDefinition), which decides what it meets, or none, which meets
	// every body. Optional, as group is, so that a body in none saves no field: a save leaves an empty
	// optional out, and a world whose game names no layers saves and hashes as one without them.
	std::optional<std::string> layer{};

	// Bodies of one group never meet one another, whatever their layers: a vehicle and the parts it
	// carries, which the game gives one number of its choosing. Any but the largest, which Jolt
	// keeps for none.
	std::optional<std::uint32_t> group{};

	bool operator==(const Body &) const = default;

	// Its storage's chain: the current version alone until player testing (docs/decisions.md, "Formats
	// change in place until player testing").
	static const Serialise::Migrations<Serialise::BinaryRecord> &Migrations();
};

// A moving body's velocity relative to its frame (LocalFrame): metres a second, and radians a second
// about each axis. Physics writes it after every step, for a dynamic body, for a kinematic one,
// whose velocity is what moving it to its Transform took, and for a character, what it walks at and
// turns with the ground at; a value written over a dynamic body's or a character's before a step is
// its new velocity (a character's turn aside), and one written over a kinematic body's is replaced.
// Physics adds one, at rest, to a moving body that has none. Floats, as Jolt keeps it, which is
// why it is relative to the frame: a vehicle beside a platform is a few metres a second from still,
// where in the enclosing frame it moves at the planet's 30 km/s, and a float's step there is
// 4 mm/s.
// Velocities in different frames are not comparable. Registered with Reflect, both fields Saved,
// by RegisterTypes.
struct Velocity
{
	glm::vec3 linear{0.0f};
	glm::vec3 angular{0.0f};

	bool operator==(const Velocity &) const = default;
};

// An entity on rails: each step its Transform is put where the body of that name in the frame its
// Sim::InFrame names is at the time the step ends, and turned as that body is (FrameModel::BodyAt):
// in Manifest, a planet, spinning, or a portal, facing as its ring does. A platform's body is kinematic
// and on rails, so it pushes a vehicle it meets as its orbit carries it, and is where presentation
// draws it. The frame has to be defined in the physics world (PhysicsWorld::DefineFrame); an entity in
// no frame is left where it is. Registered with Reflect, every field Saved, by RegisterTypes.
//
// The offset puts it at a place on the body rather than at its centre, in the body's own axes, and
// the turn turns it there, so it turns with the body: a berth on a platform's deck, and a vehicle
// clamped to the berth (Dock), which is held where the berth is at every step.
struct OnRails
{
	std::string body;
	glm::dvec3 offset{0.0};
	glm::dquat turn{1.0, 0.0, 0.0, 0.0};

	bool operator==(const OnRails &) const = default;
};

// The rails of a place by what rides the given ones, in its own axes: over a berth, or on a wheel.
inline OnRails PlaceOn(const OnRails &rails, const glm::dvec3 &place)
{
	return {rails.body, rails.offset + rails.turn * place, rails.turn};
}

// The frame a body's physics runs in (docs/coordinates.md): the
// local frame of that body of its frame's (FrameModel), a platform or a moving deck,
// which moves with the body and does not turn with it. A body without one is in the frame's own,
// at rest at its origin. Each local frame with bodies is a Jolt world of its own, so only bodies in
// one meet, and a body that changes local frame is made again in the other's, its velocity carried
// across. Jolt sweeps a fast body and sorts the broadphase in floats: relative to a platform they are
// metres and metres a second, where relative to a star a platform 150 million kilometres out is
// 8 km between floats and moves 500 m a step, and nothing sweeps against it. The frame has to be
// defined (PhysicsWorld::DefineFrame), and a static body is in the frame's own: one carried by a
// local frame is a kinematic body. Registered with Reflect, its field Saved, by RegisterTypes.
struct LocalFrame
{
	std::string body;

	bool operator==(const LocalFrame &) const = default;
};

// A frame the world defines while it runs (PhysicsWorld::AttachRunTimeFrames), with its places: its
// model is made by the game's FrameMaker from the entity holding this and the game's own components
// there, so the frame is the world's state, saved, hashed and replayed with it, and goes with its
// entity. A frame defined at start-up (PhysicsWorld::DefineFrame) answers with the model made while an
// entity holds it. Physics makes the model from the whole state as its step begins or a save loads,
// so what one step's commands publish, a frame and its places, appears together or not at all.
// Registered with Reflect, every field Saved, by RegisterTypes.
struct RunTimeFrame
{
	std::uint64_t frame{0};

	// Raised by the game when what the model is made from changes, a place added to it, so physics
	// makes it again.
	std::uint32_t revision{0};

	bool operator==(const RunTimeFrame &) const = default;
};

// On the entity of a piece (PhysicsWorld::DefinePiece): whether physics makes its Body, so what is held
// is saved and hashed. Registered with Reflect, its field Saved, by RegisterTypes.
struct Piece
{
	bool held{false};

	bool operator==(const Piece &) const = default;
};

// The body whose local frame the entity is in, empty for the frame's own.
std::string_view LocalFrameOf(const entt::registry &registry, entt::entity entity);

// Registers the module's types with Reflect, and the simulation's (Sim::RegisterTypes).
// Idempotent; PhysicsWorld::Attach calls it.
void RegisterTypes();
} // namespace Jettison::Physics
