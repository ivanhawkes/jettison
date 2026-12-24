#pragma once

#include <Jolt/Jolt.h>
// Jolt.h has to come first.
#include <Jolt/Core/Reference.h>
#include <Jolt/Core/TempAllocator.h>
#include <Jolt/Physics/Body/BodyFilter.h>
#include <Jolt/Physics/Body/BodyID.h>
#include <Jolt/Physics/Character/CharacterVirtual.h>
#include <Jolt/Physics/Collision/CollisionGroup.h>
#include <Jolt/Physics/Collision/ObjectLayer.h>
#include <Jolt/Physics/Collision/Shape/Shape.h>

#include <entt/entt.hpp>

#include <map>
#include <optional>
#include <string>

#include <jettison/physics/Character.h>
#include <jettison/physics/Components.h>

namespace Jettison::Physics::Detail
{
class FrameWorld;

// How far Jolt's character keeps its shape from what it walks on (CharacterVirtualSettings, its
// default), and so how far its shape stands above the place Jolt keeps for it. A character's body is
// placed where its shape is, as every body's, so a cast, a pick and the bodies drawn meet the shape the
// character walks as.
inline constexpr float kCharacterPadding = 0.02f;

// The heaviest a character may be, in kilograms: a hundred tonnes, past any walker or suit. Jolt
// presses a character's weight on its ground as an impulse in float arithmetic, unbounded
// (CharacterVirtual::Update), which a heavier one could overflow.
inline constexpr float kMaxCharacterMass = 1.0e5f;

// The most bodies a character keeps contacts for in a walk (CharacterVirtualSettings::mMaxNumHits,
// Jolt's default). Past it Jolt keeps those its broad phase gave first; the walk says so (Strode).
inline constexpr unsigned kCharacterMaxHits = 256;

// A ground grid's cell's side, in metres: from a centimetre, a hair over what Jolt's sweep rounds a
// landing by, to a metre, past any foot.
inline constexpr float kMinGridSpacing = 0.01f;
inline constexpr float kMaxGridSpacing = 1.0f;

// Why a character cannot walk by these settings, or nothing: a slope that is not from level to a
// right angle, a step or push that is not finite and of none or more, a step past what a shape may
// reach (kMaxCoordinate), which Jolt would sweep its shape along, or a ground grid of more cells a side
// than kMaxGridSide or of cells no foot is measured by.
std::optional<std::string> Unwalkable(const Character &character);

// Why a character cannot be asked to walk at this velocity, or nothing: one not finite or whose
// square a float cannot hold, on which Jolt asserts.
std::optional<std::string> Unwanted(const CharacterControls &controls);

// A character's step, in its world's coordinates (FrameWorld).
struct Stride
{
	// Where its shape is, as its body's place, and how it is turned, as the step begins.
	JPH::RVec3 position;
	JPH::Quat rotation;

	// Its velocity as the last step left it, relative to its frame as that step moved it, and the one
	// its controls ask for, relative to what it stands on, in the world's axes.
	JPH::Vec3 carried;
	JPH::Vec3 wanted;

	// Gravity's acceleration less its frame's own, which is what it feels in the frame, standing or
	// falling.
	JPH::Vec3 gravity;
	float mass{0.0f};

	// The world's speed limit, in metres a second (PhysicsSettings::maxLinearVelocity), to which Jolt
	// holds its bodies but not its characters.
	float maxSpeed{0.0f};
	Character settings;
};

// Where the step left it, and how it stands.
struct Strode
{
	JPH::RVec3 position;
	JPH::Quat rotation;
	JPH::Vec3 linear;
	JPH::Vec3 angular;

	// Its velocity as it walked into what it met, before that slowed it: what its impacts are judged
	// by.
	JPH::Vec3 approach;

	// Whether it met more bodies than kCharacterMaxHits.
	bool crowded{false};
	CharacterState state;

	// The ground about it, for a character with a grid (Character::gridColumns).
	Math::GroundGrid ground;
};

// Jolt's character for one body of kind Character, which walks it, its body following it as Jolt's
// own inner body would. Nothing in it is state: every step sets it again from the body's record
// (Walk), so a character made by a load walks as the one saved, and the contacts it walks by are
// found again where it is. The step it was last updated by is the exception, which Jolt works the
// ground's velocity out over: a new character has Jolt's 60th of a second until its first update,
// so it is given the world's step as it is made.
class Walker
{
  public:
	// Made in the world, walking as the layer and group of its body, whose shape it has and which it
	// never meets.
	Walker(
	    FrameWorld &world, const JPH::Shape &shape, entt::entity entity, const JPH::BodyID &body,
	    const JPH::ObjectLayerPairFilter &pairs, JPH::ObjectLayer layer,
	    const JPH::CollisionGroup &group, float step, JPH::TempAllocator &scratch);

	Walker(const Walker &) = delete;

	Walker &operator=(const Walker &) = delete;

	// One step: the ground found where it stands, its velocity set from the ground's and its
	// controls', or carried on if it is not on the ground, then Jolt's walk, its stairs and its hold on
	// a floor; turned with the ground under it, since a local frame does not turn. Each body it meets
	// is added to met with the velocity it had then, unless already there: before any character
	// pushed it this step.
	Strode Walk(
	    const Stride &stride, float step, std::map<entt::entity, Velocity> &met,
	    JPH::TempAllocator &scratch);

  private:
	// The ground about the character where the step has left it, turned as it began (CharacterGround).
	Math::GroundGrid FindGround(const Character &settings, JPH::QuatArg rotation, float step) const;

	// What it walks against: every body but its own and those of its group.
	class Bodies final : public JPH::BodyFilter
	{
	  public:
		Bodies(const JPH::BodyID &own, const JPH::CollisionGroup &group) : m_own{own}, m_group{group}
		{
		}

		bool ShouldCollide(const JPH::BodyID &body) const override
		{
			return body != m_own;
		}

		bool ShouldCollideLocked(const JPH::Body &body) const override;

	  private:
		JPH::BodyID m_own;
		JPH::CollisionGroup m_group;
	};

	FrameWorld &m_world;
	JPH::DefaultObjectLayerFilter m_layer;
	Bodies m_bodies;
	JPH::Ref<JPH::CharacterVirtual> m_pCharacter;
};
} // namespace Jettison::Physics::Detail
