#pragma once

#include <entt/entt.hpp>
#include <glm/vec3.hpp>

#include <cstdint>

#include <jettison/math/GroundGrid.h>
#include <jettison/sim/Controller.h>
#include <jettison/sim/Reason.h>

namespace Jettison::Physics
{
// Jolt's defaults for a character (CharacterVirtualSettings): a 50 degree slope, in radians, a step of
// 40 cm and a push of 100 N, which suit a person.
inline constexpr float kDefaultMaxSlope = 0.87266463f;
inline constexpr float kDefaultStepHeight = 0.4f;
inline constexpr float kDefaultMaxStrength = 100.0f;

// A ground grid's cell, in metres: a foot's width, so a foot stands above what it is on by no more than
// the rise across one.
inline constexpr float kDefaultGridSpacing = 0.1f;

// The most cells along each side of a character's ground grid, each a shape swept down every step.
inline constexpr std::uint32_t kMaxGridSide = 32;

// How a character walks (a Body of kind Character, docs/physics.md, "Characters"): read every step,
// so a change takes effect at the next. A character without one walks by the defaults. Registered
// with Reflect, every field Saved, by RegisterTypes; a world registers it as a component with
// PhysicsWorld::AttachCharacters.
struct Character
{
	// The steepest ground it walks up, in radians from level, up to a right angle: on ground steeper
	// it slides, and it cannot walk up into it. Jolt takes one within 0.8 degrees of level as no limit
	// at all (CharacterBase::cNoMaxSlopeAngle), so every slope is walked up.
	float maxSlope{kDefaultMaxSlope};

	// The highest step it walks up, in metres, which is also how far down it is held to a floor it
	// walks off the edge of, so it walks down the step too rather than falling. None walks up nothing.
	float stepHeight{kDefaultStepHeight};

	// The most force it pushes a dynamic body with, in newtons.
	float maxStrength{kDefaultMaxStrength};

	// The grid of ground found about it every step for its feet (CharacterGround): its cells across, on
	// its X, and along, on its Z, each up to kMaxGridSide, none of either for no grid, and a cell's
	// side, in metres. One that takes no step has none either: a step is how far it looks.
	std::uint32_t gridColumns{0};
	std::uint32_t gridRows{0};
	float gridSpacing{kDefaultGridSpacing};

	bool operator==(const Character &) const = default;
};

// What a character is asked to do: walk at this velocity relative to what it stands on, in metres a
// second in its own axes, which its Sim::Transform's orientation gives (+X to its right, +Y up, forward
// along -Z, as a vehicle's). Taken from the ground only: upward is a jump, and in the air the character
// carries on as it left the ground. State, set only by SetCharacterControls, and for a walker by
// Ai::Walking. Registered with Reflect, its field Saved, by RegisterTypes; a world registers it as a
// component with PhysicsWorld::AttachCharacters.
struct CharacterControls
{
	glm::vec3 velocity{0.0f};

	bool operator==(const CharacterControls &) const = default;
};

// The command a walker's input becomes: the character's CharacterControls from the next step. An
// entity that is no longer in the world is not one to walk, and the command does nothing. Refused,
// with a CharacterControlsRefused, from a sender that does not command the character
// (Sim::MayCommand), or for a velocity that is not finite or whose square a float cannot hold.
// Registered with Reflect, every field Saved, by RegisterTypes.
struct SetCharacterControls
{
	Sim::Controller sender;
	entt::entity character{entt::null};
	CharacterControls controls;
};

// Raised as character controls are refused, saying why (Physics::Reason). Registered with Reflect,
// every field Saved, by RegisterTypes.
struct CharacterControlsRefused
{
	Sim::Controller sender;
	entt::entity character{entt::null};
	Sim::Reason reason;
};

// How a character stands, as Jolt's character has it.
enum class GroundState : std::uint8_t
{
	// On ground it can walk on.
	OnGround,

	// On ground steeper than its slope, which it slides down and cannot walk up.
	OnSteepGround,

	// Touching something that does not hold it up, such as a wall beside it in the air.
	NotSupported,

	// Touching nothing.
	InAir
};

// What a character stood on as the last step ended, and how it walked over it, written by physics
// every step. State: a game's rule reads it (only a character on the ground jumps), so it is saved.
// Registered with Reflect, every field Saved, by RegisterTypes; a world registers it as a component
// with PhysicsWorld::AttachCharacters, which shows it in snapshots too, for presentation's blend
// spaces.
struct CharacterState
{
	GroundState ground{GroundState::InAir};

	// The body it stands on or touches, or null for none: as the last step saw it, so one destroyed
	// since is still named until the next.
	entt::entity groundEntity{entt::null};

	// The ground's normal, facing the character, and its velocity under the character, relative to
	// its local frame: a turning deck's is the speed of its surface where the character stands.
	glm::vec3 groundNormal{0.0f};
	glm::vec3 groundVelocity{0.0f};

	// The character's velocity relative to the ground it stood on as the step began, along the ground
	// (its own up taken out), in its own axes: what an animation walks by. A passenger standing still
	// on a turning deck has none, though the deck carries it through its frame.
	glm::vec3 locomotion{0.0f};

	bool operator==(const CharacterState &) const = default;
};

// The ground about a character as the last step left it, in its Transform's axes and from its place,
// for its feet (Animation::PoseTargetsComponent): under each cell the highest thing anywhere below it,
// a strip narrower than the cell included, from a step (Character::stepHeight) above the character's
// lowest point to a step below. What already reaches higher there, a wall, is no ground, and is passed
// over for what is under it. Shown in snapshots, and written every step for a character with a grid
// (Character::gridColumns), taken away without one. Not state: the simulation reads none of it, so it
// is neither saved nor hashed, and a loaded world has it from its next step.
struct CharacterGround
{
	Math::GroundGrid grid;
};
} // namespace Jettison::Physics
