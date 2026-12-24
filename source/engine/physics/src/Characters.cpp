#include "Characters.h"

#include <Jolt/Physics/Body/Body.h>
#include <Jolt/Physics/Body/BodyLock.h>
#include <Jolt/Physics/Character/CharacterID.h>
#include <Jolt/Physics/Collision/BroadPhase/BroadPhaseLayer.h>
#include <Jolt/Physics/Collision/NarrowPhaseQuery.h>
#include <Jolt/Physics/Collision/Shape/BoxShape.h>
#include <Jolt/Physics/Collision/ShapeCast.h>
#include <Jolt/Physics/Collision/ShapeFilter.h>

#include <cmath>
#include <format>
#include <numbers>

#include "Convert.h"
#include "FrameWorld.h"
#include "Shapes.h"

namespace Jettison::Physics::Detail
{
namespace
{
// How fast a character on the ground may move up away from it and still be on it, in metres a second:
// faster, it has jumped or been thrown, and carries on as it goes rather than taking the ground's
// velocity. Jolt's own sample's (Samples/Tests/Character/CharacterVirtualTest.cpp).
constexpr float kLeavingSpeed = 0.1f;


// Slower over the ground than this, in metres a second, a character stands still. Carried round a deck
// turning at half a radian a second, 3 m out, a character standing on it moves over it at 1.3e-7 m/s,
// the rounding of its carriage (measured 2026-11-29); no walk is anywhere near as slow.
constexpr float kStillSpeed = 1.0e-3f;


// Half the height of the box swept down for a ground cell, in metres: thin, as only its underside meets
// the ground, and thick enough for Jolt to sweep.
constexpr float kProbeHalfHeight = 0.01f;


// The first thing a ground cell's box comes down on. What it starts within, a wall, holds nothing up,
// and is passed over; so is a sensor.
class Landing final : public JPH::CastShapeCollector
{
  public:
	void OnBody(const JPH::Body &body) override
	{
		m_sensor = body.IsSensor();
	}

	void AddHit(const JPH::ShapeCastResult &hit) override
	{
		if (m_sensor || !(hit.mFraction > 0.0f) || hit.mFraction >= fraction)
			return;
		fraction = hit.mFraction;
		normal = -hit.mPenetrationAxis;
		UpdateEarlyOutFraction(hit.mFraction);
	}

	// Of the sweep, past its end for nothing met; and what it met's normal, of any length.
	float fraction{kInitialFraction};
	JPH::Vec3 normal{JPH::Vec3::sZero()};

  private:
	static constexpr float kInitialFraction =
	    JPH::CollisionCollectorTraitsCastShape::InitialEarlyOutFraction;

	bool m_sensor{false};
};


// What a new character's first update meets: nothing. It is made at its world's origin, wherever the
// body it walks for is, so meeting what is there would push it with Jolt's default strength.
class NoBodies final : public JPH::BodyFilter
{
  public:
	bool ShouldCollide(const JPH::BodyID & /*body*/) const override
	{
		return false;
	}


	bool ShouldCollideLocked(const JPH::Body & /*body*/) const override
	{
		return false;
	}
};


// Records each body a character meets as it was then. Jolt tells of a contact before it pushes the
// body (CharacterVirtual::HandleContact), so the first a step records is from before any push.
class Meetings final : public JPH::CharacterContactListener
{
  public:
	Meetings(const JPH::BodyLockInterface &locks, std::map<entt::entity, Velocity> &met)
	    : m_locks{locks}, m_met{met}
	{
	}

	void OnContactAdded(
	    const JPH::CharacterVirtual * /*character*/, const JPH::CharacterContact &contact,
	    JPH::CharacterContactSettings & /*settings*/) override
	{
		Keep(contact.mBodyB);
	}

	void OnContactPersisted(
	    const JPH::CharacterVirtual * /*character*/, const JPH::CharacterContact &contact,
	    JPH::CharacterContactSettings & /*settings*/) override
	{
		Keep(contact.mBodyB);
	}

  private:
	void Keep(const JPH::BodyID &id)
	{
		const JPH::BodyLockRead lock{m_locks, id};
		if (!lock.Succeeded())
			return;
		const JPH::Body &body = lock.GetBody();
		m_met.try_emplace(
		    static_cast<entt::entity>(static_cast<entt::id_type>(body.GetUserData())),
		    Velocity{ToGlmFloat(body.GetLinearVelocity()), ToGlmFloat(body.GetAngularVelocity())});
	}

	const JPH::BodyLockInterface &m_locks;
	std::map<entt::entity, Velocity> &m_met;
};


// The velocity held to a speed limit, as Jolt holds a body's (MotionProperties::ClampLinearVelocity).
JPH::Vec3 Limited(JPH::Vec3Arg velocity, float limit)
{
	const float squared = velocity.LengthSq();
	return squared > limit * limit ? velocity * (limit / std::sqrt(squared)) : velocity;
}


GroundState FromJolt(JPH::CharacterBase::EGroundState state)
{
	switch (state)
	{
		case JPH::CharacterBase::EGroundState::OnGround: return GroundState::OnGround;
		case JPH::CharacterBase::EGroundState::OnSteepGround: return GroundState::OnSteepGround;
		case JPH::CharacterBase::EGroundState::NotSupported: return GroundState::NotSupported;
		case JPH::CharacterBase::EGroundState::InAir: return GroundState::InAir;
	}
	return GroundState::InAir;
}
} // namespace


std::optional<std::string> Unwalkable(const Character &character)
{
	if (std::isnan(character.maxSlope) || character.maxSlope < 0.0f ||
	    character.maxSlope > std::numbers::pi_v<float> / 2.0f)
		return std::format(
		    "walks up a slope of {} radians, which is not from level to a right angle",
		    character.maxSlope);
	if (std::isnan(character.stepHeight) || character.stepHeight < 0.0f ||
	    character.stepHeight > kMaxCoordinate)
		return std::format(
		    "walks up a step of {} m, which is not a height of none to {} m", character.stepHeight,
		    kMaxCoordinate);
	if (!std::isfinite(character.maxStrength) || character.maxStrength < 0.0f)
		return std::format(
		    "pushes with {} N, which is not a finite force of none or more", character.maxStrength);
	if (character.gridColumns > kMaxGridSide || character.gridRows > kMaxGridSide)
		return std::format(
		    "has a ground grid of {} by {} cells, which is over {} a side", character.gridColumns,
		    character.gridRows, kMaxGridSide);
	if (std::isnan(character.gridSpacing) || character.gridSpacing < kMinGridSpacing ||
	    character.gridSpacing > kMaxGridSpacing)
		return std::format(
		    "has a ground grid of cells {} m a side, which is not from {} to {} m",
		    character.gridSpacing, kMinGridSpacing, kMaxGridSpacing);
	return std::nullopt;
}


std::optional<std::string> Unwanted(const CharacterControls &controls)
{
	if (!std::isfinite(ToJolt(controls.velocity).LengthSq()))
		return std::format(
		    "is asked to walk at ({}, {}, {}) m/s, which is not finite or whose square a float cannot "
		    "hold",
		    controls.velocity.x, controls.velocity.y, controls.velocity.z);
	return std::nullopt;
}


bool Walker::Bodies::ShouldCollideLocked(const JPH::Body &body) const
{
	return m_group.CanCollide(body.GetCollisionGroup());
}


Walker::Walker(
    FrameWorld &world, const JPH::Shape &shape, entt::entity entity, const JPH::BodyID &body,
    const JPH::ObjectLayerPairFilter &pairs, JPH::ObjectLayer layer, const JPH::CollisionGroup &group,
    float step, JPH::TempAllocator &scratch)
    : m_world{world}, m_layer{pairs, layer}, m_bodies{body, group}
{
	JPH::Ref<JPH::CharacterVirtualSettings> settings = new JPH::CharacterVirtualSettings;
	settings->mShape = &shape;
	settings->mCharacterPadding = kCharacterPadding;
	settings->mMaxNumHits = kCharacterMaxHits;

	// Jolt numbers characters from a counter of the process's, which a save does not hold; the entity
	// is the same in a world loaded from it.
	settings->mID = JPH::CharacterID{entt::to_integral(entity)};
	const JPH::Ref<JPH::CharacterVirtual> character = new JPH::CharacterVirtual(
	    settings, JPH::RVec3::sZero(), JPH::Quat::sIdentity(), entt::to_integral(entity),
	    &world.System());
	m_pCharacter = character;

	// An update that meets nothing, for its step alone: where it ends and what it touches are set
	// again by Walk.
	m_pCharacter->SetMass(0.0f);
	m_pCharacter->Update(step, JPH::Vec3::sZero(), {}, m_layer, NoBodies{}, {}, scratch);
}


Strode Walker::Walk(
    const Stride &stride, float step, std::map<entt::entity, Velocity> &met,
    JPH::TempAllocator &scratch)
{
	JPH::CharacterVirtual &character = *m_pCharacter;
	Meetings meetings{m_world.System().GetBodyLockInterfaceNoLock(), met};
	character.SetListener(&meetings);

	// Held to the world's speed limit, each part and their sum, so none walks its shape past what
	// Jolt's broad phase can place.
	const JPH::Vec3 carried = Limited(stride.carried, stride.maxSpeed);
	const JPH::Vec3 wanted = Limited(stride.wanted, stride.maxSpeed);
	const JPH::Vec3 up = stride.rotation * JPH::Vec3::sAxisY();
	character.SetUp(up);
	character.SetMaxSlopeAngle(stride.settings.maxSlope);
	character.SetMass(stride.mass);
	character.SetMaxStrength(stride.settings.maxStrength);
	character.SetPosition(stride.position - JPH::RVec3{kCharacterPadding * up});
	character.SetRotation(stride.rotation);
	character.SetLinearVelocity(carried);
	character.RefreshContacts({}, m_layer, m_bodies, {}, scratch);

	// On the ground it moves with the ground, and walks over it as asked. Otherwise it carries on, but
	// on ground too steep to stand on it may still walk along it, not up it.
	const JPH::Vec3 ground = character.GetGroundVelocity();
	const JPH::CharacterBase::EGroundState before = character.GetGroundState();
	JPH::Vec3 velocity = carried;
	if (before == JPH::CharacterBase::EGroundState::OnGround &&
	    (carried - ground).Dot(up) < kLeavingSpeed)
		velocity = ground + wanted;
	else if (before == JPH::CharacterBase::EGroundState::OnSteepGround)
		velocity = carried.Dot(up) * up + wanted - wanted.Dot(up) * up;
	velocity = Limited(velocity + stride.gravity * step, stride.maxSpeed);

	// The turn of what it stands on, about its up: a local frame translates and does not turn.
	float turn = 0.0f;
	if (before == JPH::CharacterBase::EGroundState::OnGround &&
	    !character.GetGroundBodyID().IsInvalid())
		turn = m_world.System()
		           .GetBodyInterfaceNoLock()
		           .GetAngularVelocity(character.GetGroundBodyID())
		           .Dot(up);

	character.SetLinearVelocity(velocity);
	JPH::CharacterVirtual::ExtendedUpdateSettings update;
	update.mStickToFloorStepDown = -stride.settings.stepHeight * up;
	update.mWalkStairsStepUp = stride.settings.stepHeight * up;
	character.ExtendedUpdate(step, stride.gravity, update, {}, m_layer, m_bodies, {}, scratch);
	character.SetListener(nullptr);

	Strode strode;
	strode.crowded = character.GetMaxHitsExceeded();
	strode.rotation = turn != 0.0f
	                      ? (JPH::Quat::sRotation(up, turn * step) * stride.rotation).Normalized()
	                      : stride.rotation;
	strode.position = character.GetPosition() + JPH::RVec3{kCharacterPadding * up};
	strode.linear = character.GetLinearVelocity();
	strode.angular = turn * up;
	strode.approach = velocity;

	strode.state.ground = FromJolt(character.GetGroundState());
	const JPH::BodyID groundBody = character.GetGroundBodyID();
	if (!groundBody.IsInvalid())
	{
		const JPH::BodyLockRead lock{m_world.System().GetBodyLockInterfaceNoLock(), groundBody};
		if (lock.Succeeded())
			strode.state.groundEntity =
			    static_cast<entt::entity>(static_cast<entt::id_type>(lock.GetBody().GetUserData()));
	}
	strode.state.groundNormal = ToGlmFloat(character.GetGroundNormal());
	strode.state.groundVelocity = ToGlmFloat(character.GetGroundVelocity());

	// How it moved over the ground, not how it was asked to: a character walking into a wall walks
	// nowhere, though the wall leaves its velocity as it was asked.
	JPH::Vec3 along = JPH::Vec3{strode.position - stride.position} / step - ground;
	along -= along.Dot(up) * up;
	if (along.LengthSq() < kStillSpeed * kStillSpeed)
		along = JPH::Vec3::sZero();
	strode.state.locomotion = ToGlmFloat(strode.rotation.Conjugated() * along);
	strode.ground = FindGround(stride.settings, stride.rotation, step);
	return strode;
}


Math::GroundGrid Walker::FindGround(const Character &settings, JPH::QuatArg rotation, float step) const
{
	Math::GroundGrid grid{settings.gridColumns, settings.gridRows, settings.gridSpacing, {}};
	if (grid.columns == 0 || grid.rows == 0 || !(settings.stepHeight > 0.0f))
		return grid;

	// Where the character stands on the ground as Jolt still has it: a moving body is stepped after
	// the character, which has already been carried on with it.
	const JPH::CharacterVirtual &character = *m_pCharacter;
	const JPH::Vec3 up = rotation * JPH::Vec3::sAxisY();
	const JPH::RVec3 place = character.GetPosition() + JPH::RVec3{kCharacterPadding * up} -
	                         JPH::RVec3{character.GetGroundVelocity() * step};

	// Each cell's box from a step above the character's lowest point to a step below it.
	const float half = grid.spacing * 0.5f;
	JPH::BoxShape box{JPH::Vec3{half, kProbeHalfHeight, half}, 0.0f};
	box.SetEmbedded();
	const JPH::Shape &shape = *character.GetShape();
	const float lowest = shape.GetLocalBounds().mMin.GetY() + shape.GetCenterOfMass().GetY();
	const float top = lowest + settings.stepHeight;
	const float sweep = 2.0f * settings.stepHeight;
	const JPH::NarrowPhaseQuery &query = m_world.System().GetNarrowPhaseQueryNoLock();
	grid.cells.reserve(static_cast<std::size_t>(grid.columns) * grid.rows);
	for (std::uint32_t row = 0; row < grid.rows; ++row)
		for (std::uint32_t column = 0; column < grid.columns; ++column)
		{
			const JPH::RVec3 start =
			    place + JPH::RVec3{
			                rotation * JPH::Vec3{
			                               grid.Centre(column, grid.columns), top + kProbeHalfHeight,
			                               grid.Centre(row, grid.rows)}};
			Landing landing;
			query.CastShape(
			    JPH::RShapeCast::sFromWorldTransform(
			        &box, JPH::Vec3::sReplicate(1.0f),
			        JPH::RMat44::sRotationTranslation(rotation, start), -sweep * up),
			    {}, start, landing, {}, m_layer, m_bodies);
			Math::GroundCell &cell = grid.cells.emplace_back();
			if (landing.fraction > 1.0f)
				continue;
			cell.height = top - (landing.fraction * sweep);
			cell.normal = ToGlmFloat(rotation.Conjugated() * landing.normal.NormalizedOr(up));
		}
	return grid;
}
} // namespace Jettison::Physics::Detail
