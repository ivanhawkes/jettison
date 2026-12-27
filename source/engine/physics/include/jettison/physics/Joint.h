#pragma once

#include <entt/entt.hpp>
#include <glm/gtc/quaternion.hpp>
#include <glm/vec3.hpp>

#include <cstdint>
#include <optional>

#include <jettison/sim/Controller.h>
#include <jettison/sim/Reason.h>

namespace Jettison::Physics
{
// The furthest a joint may hold an end from its body's origin, or its two ends from each other, in
// metres: a float, as Jolt keeps it, is good to a millimetre there.
inline constexpr float kMaxJointReach = 1.0e4f;

// The most a joint carries, in newtons, or newton metres, whatever it says it breaks at.
inline constexpr float kMaxJointLoad = 1.0e9f;

// The stiffest and the most damped a joint's spring may be.
inline constexpr float kMaxSpringFrequency = 1.0e3f;
inline constexpr float kMaxSpringDamping = 1.0e3f;

// What a joint leaves its ends free to do. Fixed holds them as one. A hinge lets the second turn about
// the joint's X, and a slider lets it slide along it and not turn. A distance joint holds the two
// points within its limits of each other and leaves both free to turn: a rope, a rod, a tow bar.
enum class JointKind : std::uint8_t
{
	Fixed,
	Hinge,
	Slider,
	Distance
};

// Where a joint holds one of its two bodies: at a point, turned so, both in the body's own axes from
// its origin (its Sim::Transform). A first end of no body is held to the world, the point and the turn
// then in the local frame the other body is in, from its origin.
//
// The joint is at rest, its angle or its travel none, where the two ends' points and turns meet. X is
// the axis a hinge turns about and a slider slides along; a distance joint uses no turn.
struct JointEnd
{
	entt::entity body{entt::null};
	glm::vec3 at{0.0f};
	glm::quat turn{1.0f, 0.0f, 0.0f, 0.0f};

	bool operator==(const JointEnd &) const = default;
};

// A spring, by how often what it moves would swing, in hertz, and its damping as a share of what stops
// it swinging at all: of no frequency, it is rigid.
struct JointSpring
{
	float frequency{0.0f};
	float damping{0.0f};

	bool operator==(const JointSpring &) const = default;
};

// How far a joint goes: a hinge's angle in radians, from -π to 0 up to 0 to π, a slider's travel in
// metres, from none or less up to none or more, or the least and the most a distance joint's points are
// apart. With a spring it gives past them.
struct JointLimits
{
	float min{0.0f};
	float max{0.0f};
	JointSpring spring{};

	bool operator==(const JointLimits &) const = default;
};

// What drives a hinge or a slider, as its JointDrive asks: by up to this much, in newton metres or
// newtons, and to a position through a spring, which needs a frequency. A hinge's springs are Jolt's,
// stiff enough to swing its bodies about their middles so often: a door hung by its edge, with four
// times that to swing, swings half as often.
struct JointMotor
{
	float maxLoad{0.0f};
	JointSpring spring{2.0f, 1.0f};

	bool operator==(const JointMotor &) const = default;
};

// A joint between two bodies, or a body and the world, on an entity of its own (docs/physics.md,
// "Joints"). A change to it makes it again at the next step, with no load on it. It lives only while
// both ends are bodies in one local frame: when one is gone, or in another, or the load on it is more
// than it breaks at, physics takes it off its entity and says so (JointBroken). Between two bodies
// neither of which is dynamic it holds nothing until one is.
//
// Registered with Reflect, every field Saved, by RegisterTypes; a world registers it as a component
// with PhysicsWorld::AttachJoints. Physics refuses one that cannot be, throwing std::invalid_argument
// as the step begins.
struct Joint
{
	JointKind kind{JointKind::Fixed};

	// Of two of unlike mass, the heavier first: Jolt solves the turn from it.
	JointEnd first;
	JointEnd second;

	// Not for a fixed joint; a distance joint has to have them.
	std::optional<JointLimits> limits{};

	// For a hinge or a slider alone.
	std::optional<JointMotor> motor{};

	// The force it breaks at, in newtons, and the torque, in newton metres: neither by itself, up to
	// kMaxJointLoad.
	std::optional<float> breakForce{};
	std::optional<float> breakTorque{};

	// Whether the two bodies meet each other, which they do not while they are joined by one that says
	// no.
	bool collide{false};

	bool operator==(const Joint &) const = default;
};

enum class JointAim : std::uint8_t
{
	Off,
	Velocity,
	Position
};

// What a joint's motor is asked for: nothing, a velocity in radians or metres a second, or a position
// in radians or metres, held to its limits. State, set only by DriveJoint, or by the game as it makes
// the joint; a joint with none is not driven. Registered with Reflect, both fields Saved, by
// RegisterTypes; a world registers it as a component with PhysicsWorld::AttachJoints.
struct JointDrive
{
	JointAim aim{JointAim::Off};
	float target{0.0f};

	bool operator==(const JointDrive &) const = default;
};

// The command that sets a joint's JointDrive, taking effect on the step it is applied in. An entity no
// longer a joint is not one to drive, and the command does nothing. Refused, with a DriveJointRefused,
// from a sender who may not command the joint's entity (Sim::MayCommand), for a joint with no motor,
// and for a target that is not one. Registered with Reflect, every field Saved, by RegisterTypes.
struct DriveJoint
{
	Sim::Controller sender;
	entt::entity joint{entt::null};
	JointDrive drive;
};

struct DriveJointRefused
{
	Sim::Controller sender;
	entt::entity joint{entt::null};
	Sim::Reason reason;
};

// Why a joint broke: the load on it, an end no longer a body, or its ends in two frames or local
// frames.
enum class JointBreak : std::uint8_t
{
	Load,
	EndGone,
	Parted
};

// Raised by the step a joint breaks in, with the load of that step, none for one that did not break by
// it. Its Joint and JointDrive are gone from its entity, which is the game's to destroy. Registered
// with Reflect, every field Saved, by RegisterTypes.
struct JointBroken
{
	entt::entity joint{entt::null};
	entt::entity first{entt::null};
	entt::entity second{entt::null};
	JointBreak reason{JointBreak::Load};

	// In newtons and newton metres: the impulse the step's solving gave the joint, over the step.
	float force{0.0f};
	float torque{0.0f};
};
} // namespace Jettison::Physics
