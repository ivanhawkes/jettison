#include <jettison/physics/PhysicsWorld.h>

#include <Jolt/Jolt.h>
// Jolt.h has to come first.
#include <Jolt/Core/JobSystemSingleThreaded.h>
#include <Jolt/Core/JobSystemThreadPool.h>
#include <Jolt/Core/TempAllocator.h>
#include <Jolt/Geometry/AABox.h>
#include <Jolt/Physics/Body/BodyCreationSettings.h>
#include <Jolt/Physics/Body/BodyFilter.h>
#include <Jolt/Physics/Body/BodyLock.h>
#include <Jolt/Physics/Collision/CastResult.h>
#include <Jolt/Physics/Collision/CollideShape.h>
#include <Jolt/Physics/Collision/CollisionCollectorImpl.h>
#include <Jolt/Physics/Collision/CollisionDispatch.h>
#include <Jolt/Physics/Collision/ContactListener.h>
#include <Jolt/Physics/Collision/NarrowPhaseQuery.h>
#include <Jolt/Physics/Collision/ObjectLayer.h>
#include <Jolt/Physics/Collision/RayCast.h>
#include <Jolt/Physics/Collision/Shape/Shape.h>
#include <Jolt/Physics/Collision/Shape/SphereShape.h>
#include <Jolt/Physics/Collision/ShapeCast.h>
#include <Jolt/Physics/Constraints/TwoBodyConstraint.h>
#include <Jolt/Physics/EPhysicsUpdateError.h>

#include <glm/geometric.hpp>

#include <algorithm>
#include <bit>
#include <cmath>
#include <compare>
#include <format>
#include <limits>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <span>
#include <stdexcept>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

#include <jettison/core/Assert.h>
#include <jettison/core/Log.h>
#include <jettison/math/Vector.h>
#include <jettison/physics/Character.h>
#include <jettison/physics/Flight.h>
#include <jettison/physics/Joint.h>
#include <jettison/physics/Keepers.h>
#include <jettison/platform/Crash.h>
#include <jettison/profile/Profile.h>
#include <jettison/serialise/Binary.h>
#include <jettison/sim/Authored.h>
#include <jettison/sim/DefinitionRegistry.h>
#include <jettison/sim/Order.h>
#include <jettison/sim/Snapshot.h>

#include "Characters.h"
#include "Convert.h"
#include "FrameWorld.h"
#include "Joints.h"
#include "JoltRuntime.h"
#include "PhysicsLog.h"
#include "Pieces.h"
#include "Shapes.h"

namespace Jettison::Physics
{
namespace
{
// Jolt's, whose own is declared with no definition, so nothing may take a reference to it.
constexpr JPH::CollisionGroup::GroupID kNoGroup = JPH::CollisionGroup::cInvalidGroup;

// The layout Save writes inside the world's save, which a world's own version does not see. Until
// player testing a change to it changes it in place (docs/decisions.md, "Formats change in place
// until player testing"), and a save of another layout is refused.
constexpr std::uint64_t kLayout = 6;

// Jolt's scratch memory for a step: what a step of a busy frame needs, with the heap behind it
// for one that needs more, rather than Jolt's fixed block failing.
constexpr JPH::uint kTempAllocatorBytes = 8u * 1024u * 1024u;


using Detail::ShapeEntry;

// Which Jolt world a body is in: its frame, and the body whose local frame it is in, or none for the
// frame's own. Ordered, frame first, which is the order worlds step and save in.
struct WorldKey
{
	std::uint64_t frame{Sim::kNoFrame};
	std::string localFrame;


	friend auto operator<=>(const WorldKey &, const WorldKey &) = default;
};

// A body as physics made it. Saved, but for the world, which is its key's and found again.
struct Record
{
	WorldKey key;
	JPH::BodyID id;

	// What the body was made from, so a change to the entity's Body is seen.
	Body body;

	// Where physics last put the body, or last saw the game put it, in its frame: a Transform
	// that differs was written by the game. Exact, and compared with what the game wrote rather than
	// with Jolt's position, which comes back through the body's centre of mass and need not round to
	// it.
	Sim::Transform placed;

	// The same, for a moving body's velocity, relative to its frame.
	Velocity velocity;
	Detail::FrameWorld *world{nullptr};

	// Its shape has been read again since it was made (PhysicsWorld::RereadPiece). Not saved: a load
	// makes every body of the shape there is.
	bool stale{false};

	// What the last step a dynamic body was awake for added to its velocity: gravity less its frame's
	// change of speed. Asleep, it is left so while it is pulled the same (StaysAsleep). Not saved: a
	// load leaves none, so the first step after it wakes a sleeper that is pulled.
	glm::dvec3 pull{0.0};

	// The steps in a row a jointed body has ended still (kStillSpeed). Not saved, as Jolt's own time at
	// rest is not: a load starts both again.
	std::uint32_t still{0};

	// A character's walker, made by the first step that walks it, a load's included: not state
	// (Detail::Walker).
	std::unique_ptr<Detail::Walker> walker;
};

// A joint as physics made it. Saved, but for its world, which is its ends'.
struct JointRecord
{
	// What it was made from, so a change to the entity's Joint is seen, and what its motor was last
	// asked for.
	Joint joint;
	JointDrive drive;
	Detail::FrameWorld *world{nullptr};

	// Null while neither end is dynamic, with nothing to hold.
	JPH::Ref<JPH::TwoBodyConstraint> constraint;
};

// The weakest pull a body may sleep under, in metres a second squared. Under this much, one that
// nothing holds moves further in Jolt's half a second at rest than the 3 cm it calls still, even at the
// top of its flight (a / 32 metres); under less, as beside a platform in orbit, Jolt would put one
// falling freely to sleep where it is, so it is woken again every step.
constexpr double kSleepingPull = 1.0;

// How far the pull on a sleeper may change, as a share of it, before it is woken: half a degree's turn.
constexpr double kSamePull = 0.01;


// How slowly a jointed body moves that is at rest, in metres and in radians a second, and for how many
// steps before Jolt may put it to sleep. By Jolt's own measure, 3 cm in half a second, whatever swings
// slowly would be stopped at the end of a swing, with its weight or its spring still to bring it back.
constexpr float kStillSpeed = 0.0005f;
constexpr std::uint32_t kStillSteps = 30;


bool IsStill(const Velocity &velocity)
{
	return glm::length(velocity.linear) <= kStillSpeed && glm::length(velocity.angular) <= kStillSpeed;
}


// Whether the entity is a piece's that is not held, so has no body.
bool IsLetGo(const entt::registry &registry, entt::entity entity)
{
	const auto *piece = registry.try_get<Piece>(entity);
	return piece != nullptr && !piece->held;
}


// Whether the entity is put by (Stopped), its body a static one.
bool IsPutBy(const entt::registry &registry, entt::entity entity)
{
	const auto *stopped = registry.try_get<Stopped>(entity);
	return stopped != nullptr && !stopped->going;
}


// What the entity's body is made as: its Body, or where it is put by, that as a static one.
Body MadeAs(const entt::registry &registry, entt::entity entity, const Body &body)
{
	Body made = body;
	if (IsPutBy(registry, entity))
		made.kind = BodyKind::Static;
	return made;
}


// Whether a sleeper at rest on another body stays asleep under the velocity a step would add to it,
// where the last step it was awake for added pull.
bool StaysAsleep(const glm::dvec3 &change, const glm::dvec3 &pull, double fixedStep)
{
	return glm::length(pull) >= kSleepingPull * fixedStep &&
	       glm::distance(change, pull) <= kSamePull * glm::length(pull);
}


using Detail::BoundingRadius;
using Detail::FrameMotion;
using Detail::HasMesh;


// The game's layers by name, numbered from 1 in name order (Detail::Layers): definitions, not state.
using LayerNumbers = std::map<std::string, std::uint32_t, std::less<>>;


// The lightest a dynamic body may be in a world characters walk in, in kilograms: a gram. A
// character's weight is pressed on what it stands on as an impulse (Detail::kMaxCharacterMass), which
// moves a body by itself over the body's mass, and a lighter body could be moved past what a float
// holds. A joint's impulse does the same (kMaxJointLoad), so a joint asks it of its ends. Nothing else
// presses a body so, so a world without characters takes any positive mass.
constexpr float kMinDynamicMass = 1.0e-3f;


// Why a body of this description cannot be made, or nothing, in a world that saves characters or
// does not (PhysicsWorld::AttachCharacters).
std::optional<std::string> Unmakeable(
    const Body &body, const ShapeEntry *shape, const WorldKey &key, const LayerNumbers &layers,
    bool characters)
{
	if (!shape)
		return std::format("names shape '{}', which is not defined", body.shape);
	if (body.layer && !layers.contains(*body.layer))
		return std::format("is in layer '{}', which is not defined", *body.layer);
	if (body.group == kNoGroup)
		return std::format("is in group {}, which Jolt keeps for none", *body.group);

	// Also what keeps a body from being made again every step: a NaN is unequal to itself, so a
	// Body holding one would never match the one its body was made from.
	for (const float value : {body.friction, body.restitution, body.linearDamping, body.angularDamping})
	{
		if (!std::isfinite(value) || value < 0.0f)
			return std::format(
			    "has a friction, restitution or damping of {}, which is not a finite amount of none or "
			    "more",
			    value);
	}
	if (body.kind == BodyKind::Dynamic)
	{
		if (shape->mesh)
			return std::format(
			    "is dynamic, and its shape '{}' is a mesh, which has no inside", body.shape);
		if (!std::isfinite(body.mass) || body.mass <= 0.0f)
			return std::format("is dynamic with a mass of {} kg", body.mass);
		if (characters && body.mass < kMinDynamicMass)
			return std::format(
			    "is dynamic with a mass of {} kg, in a world characters walk in, which needs {} kg or "
			    "more",
			    body.mass, kMinDynamicMass);

		// Jolt asserts on sweeping a shape with no sphere inside it, and a compound's is its thinnest
		// part's.
		if (body.continuous && shape->shape->GetInnerRadius() <= 0.0f)
			return std::format(
			    "is continuous, and its shape '{}' has a flat part, which cannot be swept: each of its "
			    "collision hulls needs thickness",
			    body.shape);
	}
	if (body.kind == BodyKind::Character)
	{
		if (!characters)
			return "is a character, which this world does not save: PhysicsWorld::AttachCharacters";
		if (shape->mesh)
			return std::format(
			    "is a character, and its shape '{}' is a mesh, which has no inside", body.shape);
		if (!std::isfinite(body.mass) || body.mass < 0.0f || body.mass > Detail::kMaxCharacterMass)
			return std::format(
			    "is a character with a mass of {} kg, not of none to {:.0f} kg", body.mass,
			    Detail::kMaxCharacterMass);
		if (body.sensor)
			return "is a character and a sensor: a character stands on what it meets";
	}
	if (body.sensor && body.continuous)
		return "is a sensor and continuous: a sensor is placed, not swept";
	if (body.kind == BodyKind::Static && !key.localFrame.empty())
		return std::format(
		    "is static in the frame of '{}', which carries it: what a frame carries is kinematic",
		    key.localFrame);
	return std::nullopt;
}


// Whether Jolt can take the velocity: it asserts on one whose square in a float is not finite as it
// clamps it (Make).
bool FloatSquareHolds(const glm::vec3 &velocity)
{
	return std::isfinite(Detail::ToJolt(velocity).LengthSq());
}


// Why the character cannot walk as the game has it, or nothing: its Character and its controls,
// either of which it may lack (Detail::Unwalkable, Detail::Unwanted).
std::optional<std::string> CannotWalk(const entt::registry &registry, entt::entity entity)
{
	if (const auto *character = registry.try_get<Character>(entity))
		if (std::optional<std::string> problem = Detail::Unwalkable(*character))
			return problem;
	if (const auto *controls = registry.try_get<CharacterControls>(entity))
		return Detail::Unwanted(*controls);
	return std::nullopt;
}


// How far a local frame's saved world may be from where its rails put it at the save's time. The
// step leaves it there to the bit, so this allows only rounding, and is far below any distance that
// would move a body.
constexpr double kSavedOriginTolerance = 1.0e-3;


constexpr std::string_view kBadVelocity =
    "has a velocity that is not finite, or whose square a float cannot hold";


bool VelocityHolds(const Velocity &velocity)
{
	return FloatSquareHolds(velocity.linear) && FloatSquareHolds(velocity.angular);
}


// Why a body cannot be placed as its record has it in a world whose frame's origin is the one
// given, or nothing. Jolt asserts on a body whose bounds are past its broad phase's range, as it
// works them out, or that is not turned by a rotation, which a save can give (the save fuzz target's
// record-bounds.bin), and no world that ran could have saved.
std::optional<std::string> Unplaceable(
    const Sim::Transform &placed, const glm::dvec3 &origin, const ShapeEntry &shape)
{
	const JPH::Quat turn = Detail::ToJolt(placed.orientation).Normalized();
	if (!turn.IsNormalized())
		return std::format(
		    "is turned by ({}, {}, {}, {}), which is not a rotation", placed.orientation.w,
		    placed.orientation.x, placed.orientation.y, placed.orientation.z);
	const JPH::RVec3 at = Detail::ToJolt(placed.position - origin);
	const JPH::AABox bounds = shape.shape->GetWorldSpaceBounds(
	    JPH::RMat44::sRotationTranslation(turn, at + turn * shape.shape->GetCenterOfMass()),
	    JPH::Vec3::sOne());
	if (!JPH::AABox{JPH::Vec3::sReplicate(-JPH::cLargeFloat), JPH::Vec3::sReplicate(JPH::cLargeFloat)}
	         .Contains(bounds))
		return std::format(
		    "is at ({}, {}, {}) in its world, past the {} m from its origin Jolt's broad phase holds",
		    at.GetX(), at.GetY(), at.GetZ(), JPH::cLargeFloat);
	return std::nullopt;
}


JPH::BodyCreationSettings MakeSettings(
    entt::entity entity, const Body &body, const ShapeEntry &shape, const Sim::Transform &transform,
    const glm::dvec3 &origin, const PhysicsSettings &settings, std::uint32_t layer,
    const JPH::CollisionGroup &group)
{
	// A static sensor is kinematic to Jolt, never moved but by placing it: a static sensor sees only
	// bodies that are awake, and a vehicle come to rest in a docking zone would leave it as it slept.
	// A character's body is kinematic, put where its walker leaves it, as Jolt's own inner body is.
	static constexpr JPH::EMotionType kMotion[] = {
	    JPH::EMotionType::Static, JPH::EMotionType::Kinematic, JPH::EMotionType::Dynamic,
	    JPH::EMotionType::Kinematic};
	const bool joltStatic = body.kind == BodyKind::Static && !body.sensor;
	JPH::BodyCreationSettings creation{
	    shape.shape, Detail::ToJolt(transform.position - origin),
	    Detail::ToJolt(transform.orientation).Normalized(),
	    body.sensor && body.kind == BodyKind::Static ? JPH::EMotionType::Kinematic
	                                                 : kMotion[static_cast<std::size_t>(body.kind)],
	    joltStatic ? Detail::Layers::Static(layer) : Detail::Layers::Moving(layer)};
	creation.mCollisionGroup = group;
	creation.mIsSensor = body.sensor;
	creation.mAllowSleeping = !body.sensor && body.kind != BodyKind::Character;
	creation.mFriction = body.friction;
	creation.mRestitution = body.restitution;
	creation.mLinearDamping = body.linearDamping;
	creation.mAngularDamping = body.angularDamping;
	creation.mMaxLinearVelocity = settings.maxLinearVelocity;
	creation.mUserData = entt::to_integral(entity);
	switch (body.sensor && body.kind == BodyKind::Static ? BodyKind::Kinematic : body.kind)
	{
		case BodyKind::Static: break;
		case BodyKind::Kinematic:
		case BodyKind::Character:
			// Nothing pushes a kinematic body, so its mass is never used; a mesh has none Jolt can
			// work out, so one is given rather than computed.
			creation.mOverrideMassProperties = JPH::EOverrideMassProperties::MassAndInertiaProvided;
			creation.mMassPropertiesOverride.SetMassAndInertiaOfSolidBox(JPH::Vec3::sOne(), 1.0f);
			break;
		case BodyKind::Dynamic:
			creation.mOverrideMassProperties = JPH::EOverrideMassProperties::CalculateInertia;
			creation.mMassPropertiesOverride.mMass = body.mass;
			if (body.continuous)
				creation.mMotionQuality = JPH::EMotionQuality::LinearCast;
			break;
	}
	return creation;
}


WorldKey KeyOf(const entt::registry &registry, entt::entity entity)
{
	const auto *frame = registry.try_get<LocalFrame>(entity);
	return {Sim::FrameOf(registry, entity), frame ? frame->body : std::string{}};
}


// Where an entity on rails is: its place on its body, which is where the body is and turned as the
// body is.
Sim::Transform OnBody(const Sim::Transform &body, const OnRails &rails)
{
	return {Sim::ToWorld(body, rails.offset), body.orientation * rails.turn};
}


Sim::Transform RailsTransform(const FrameModel &model, const OnRails &rails, double simSeconds)
{
	return OnBody(model.BodyAt(rails.body, simSeconds), rails);
}


// A body's velocity from one place to the next over a step, in its world's coordinates, as Jolt's
// sweep gives it: the difference over the step, and the turn between as an axis and an angle.
Velocity ImpliedVelocity(
    const glm::dvec3 &from, const glm::dquat &fromTurn, const glm::dvec3 &to, const glm::dquat &toTurn,
    double fixedStep)
{
	glm::dquat turn = glm::normalize(toTurn * glm::conjugate(fromTurn));
	if (turn.w < 0.0)
		turn = -turn;
	const double angle = glm::angle(turn);
	return {
	    glm::vec3{(to - from) / fixedStep},
	    angle > 0.0 ? glm::vec3{glm::axis(turn) * (angle / fixedStep)} : glm::vec3{0.0f}};
}

// The updates a world at rest still has: the step a body joined or left in, the one after, which
// empties the contacts Jolt cached in it, and one that finds nothing.
constexpr std::uint64_t kRestingUpdates = 3;

// Two entities' bodies, first below second, as contacts are kept.
using Pair = std::pair<entt::entity, entt::entity>;


Pair Ordered(entt::entity left, entt::entity right)
{
	return left < right ? Pair{left, right} : Pair{right, left};
}


entt::entity EntityOf(const JPH::Body &body)
{
	return static_cast<entt::entity>(static_cast<entt::id_type>(body.GetUserData()));
}

// Where two bodies met in a step, from a contact Jolt added between them: the hardest, if their
// shapes met in more than one place (a shape across two of a mesh's triangles).
struct Meeting
{
	bool sensor{false};
	glm::dvec3 point{0.0};

	// From the first of the pair towards the second.
	glm::vec3 normal{0.0f};
	float speed{0.0f};
};

// The faster meeting, and of two as fast, the one whose fields' bits come later: a total order, which
// floats compared as numbers are not, -0 and 0 being equal, so no tie is left to which came first.
auto Order(const Meeting &meeting)
{
	return std::tuple{
	    meeting.speed,
	    std::bit_cast<std::uint32_t>(meeting.speed),
	    meeting.sensor,
	    std::bit_cast<std::uint64_t>(meeting.point.x),
	    std::bit_cast<std::uint64_t>(meeting.point.y),
	    std::bit_cast<std::uint64_t>(meeting.point.z),
	    std::bit_cast<std::uint32_t>(meeting.normal.x),
	    std::bit_cast<std::uint32_t>(meeting.normal.y),
	    std::bit_cast<std::uint32_t>(meeting.normal.z)};
}


// Jolt's contact callbacks, which come during a world's step from any of its threads, in no fixed
// order: each contact added, as a meeting of two entities, kept under a lock, and of two meetings of
// one pair the one a total order puts last, so what is kept is the same however the calls fall. Whether
// they still touch once the step is over is Jolt's contact cache's to say
// (PhysicsSystem::WereBodiesInContact), and is asked then.
class ContactRecorder final : public JPH::ContactListener
{
  public:
	// The world about to step, by where its frame's origin is.
	void Begin(const glm::dvec3 &origin)
	{
		m_origin = origin;
	}


	std::map<Pair, Meeting> Take()
	{
		return std::exchange(m_meetings, {});
	}


	// The characters' velocities over the step about to be taken, by entity: a character's body is put
	// where it walks to, so Jolt has it still, and an impact is judged by how it walked into what it
	// met. And what they met, as it was before they pushed it, which a contact with a character is
	// judged by.
	void Walking(std::map<entt::entity, Velocity> walking, std::map<entt::entity, Velocity> met)
	{
		m_walking = std::move(walking);
		m_met = std::move(met);
	}


	void OnContactAdded(
	    const JPH::Body &body1, const JPH::Body &body2, const JPH::ContactManifold &manifold,
	    JPH::ContactSettings & /*unused*/) override
	{
		const entt::entity entity1 = EntityOf(body1);
		const entt::entity entity2 = EntityOf(body2);
		JPH::Vec3 sum = JPH::Vec3::sZero();
		for (const JPH::Vec3 &on1 : manifold.mRelativeContactPointsOn1)
			sum += on1;
		const auto count = static_cast<float>(manifold.mRelativeContactPointsOn1.size());
		const JPH::RVec3 point = manifold.mBaseOffset + (count > 0.0f ? sum / count : sum);

		// Jolt's normal is the way body 2 is pushed out, from body 1; the bodies' velocities are as
		// they were before the contact was solved.
		const float closing = (PointVelocity(body1, entity1, entity2, point) -
		                       PointVelocity(body2, entity2, entity1, point))
		                          .Dot(manifold.mWorldSpaceNormal);
		const JPH::Vec3 normal =
		    entity1 < entity2 ? manifold.mWorldSpaceNormal : -manifold.mWorldSpaceNormal;
		const Meeting meeting{
		    body1.IsSensor() || body2.IsSensor(), m_origin + Detail::ToGlm(point),
		    Detail::ToGlmFloat(normal), std::max(closing, 0.0f)};
		const std::scoped_lock lock{m_mutex};
		auto [found, added] = m_meetings.try_emplace(Ordered(entity1, entity2), meeting);
		if (!added && Order(found->second) < Order(meeting))
			found->second = meeting;
	}

  private:
	JPH::Vec3 PointVelocity(
	    const JPH::Body &body, entt::entity entity, entt::entity other, JPH::RVec3Arg point) const
	{
		const Velocity *known = Known(entity, other);
		if (known == nullptr)
			return body.GetPointVelocity(point);
		return Detail::ToJolt(known->linear) +
		       Detail::ToJolt(known->angular).Cross(JPH::Vec3{point - body.GetCenterOfMassPosition()});
	}


	// A character's walk, or what a character met as it was before the push, if the other is one.
	const Velocity *Known(entt::entity entity, entt::entity other) const
	{
		if (const auto walking = m_walking.find(entity); walking != m_walking.end())
			return &walking->second;
		if (!m_walking.contains(other))
			return nullptr;
		const auto met = m_met.find(entity);
		return met != m_met.end() ? &met->second : nullptr;
	}

	glm::dvec3 m_origin{0.0};
	std::mutex m_mutex;
	std::map<Pair, Meeting> m_meetings;
	std::map<entt::entity, Velocity> m_walking;
	std::map<entt::entity, Velocity> m_met;
};

class CastBodies final : public JPH::BodyFilter
{
  public:
	explicit CastBodies(const CastOptions &options) : m_options{options}
	{
	}


	bool ShouldCollideLocked(const JPH::Body &body) const override
	{
		// An ungrouped body is in Jolt's group for none, which no group asked for matches.
		const JPH::CollisionGroup::GroupID group = body.GetCollisionGroup().GetGroupID();
		return (m_options.sensors || !body.IsSensor()) && EntityOf(body) != m_options.ignore &&
		       (group == kNoGroup || m_options.group != group);
	}

  private:
	const CastOptions &m_options;
};


// The cast's direction, of unit length; or why it is no cast.
glm::dvec3 CastDirection(const glm::dvec3 &origin, const glm::dvec3 &direction, double maxDistance)
{
	const double length = glm::length(direction);
	if (!Math::IsFinite(origin) || !std::isfinite(length) || length <= 0.0 ||
	    !std::isfinite(maxDistance) || maxDistance <= 0.0)
		throw std::invalid_argument{std::format(
		    "Physics: a cast of {} m along a direction of length {} from ({}, {}, {}) is not a cast",
		    maxDistance, length, origin.x, origin.y, origin.z)};
	return direction / length;
}


// The hit of a swept shape, started at a point of a frame's world, on a body there.
CastHit ShapeHit(
    const Detail::FrameWorld &world, const JPH::ShapeCastResult &hit, const JPH::RVec3 &at,
    const glm::dvec3 &frameOrigin, const glm::dvec3 &along, double maxDistance)
{
	const JPH::BodyLockRead lock{world.System().GetBodyLockInterfaceNoLock(), hit.mBodyID2};
	JETTISON_VERIFY(lock.Succeeded());

	// Jolt's axis is the way the body hit would be pushed out of the shape: the surface faces
	// back against it.
	const JPH::Vec3 axis = hit.mPenetrationAxis;
	const glm::vec3 normal =
	    axis.LengthSq() > 0.0f ? Detail::ToGlmFloat(-axis.Normalized()) : glm::vec3{-along};
	return {
	    EntityOf(lock.GetBody()),
	    static_cast<double>(hit.mFraction) * maxDistance,
	    frameOrigin + Detail::ToGlm(at + hit.mContactPointOn2),
	    normal,
	    Detail::PartOf(*lock.GetBody().GetShape(), hit.mSubShapeID2),
	    Detail::SurfaceIndexOf(*lock.GetBody().GetShape(), hit.mSubShapeID2)};
}


// Each body once, at its nearest hit, nearest first and a tie by entity; of two parts of a body as
// near, the lower part.
void NearestPerBody(std::vector<CastHit> &hits)
{
	std::ranges::sort(
	    hits, [](const CastHit &a, const CastHit &b)
	    { return std::tie(a.entity, a.distance, a.part) < std::tie(b.entity, b.distance, b.part); });
	const auto [tail, end] = std::ranges::unique(
	    hits, [](const CastHit &a, const CastHit &b) { return a.entity == b.entity; });
	hits.erase(tail, end);
	std::ranges::sort(
	    hits, [](const CastHit &a, const CastHit &b)
	    { return std::tie(a.distance, a.entity) < std::tie(b.distance, b.entity); });
}


// Of a ray's hits, nearest first, those level with one another at one distance and in entity order:
// each is cast from where the ray nears its own body, so their distances differ by that much rounding.
void LevelHits(std::vector<CastHit> &hits)
{
	for (auto first = hits.begin(); first != hits.end();)
	{
		const double distance = first->distance;
		auto last = first;
		for (; last != hits.end() && last->distance <= distance + Detail::kLevelDistance; ++last)
			last->distance = distance;
		std::ranges::sort(first, last, {}, &CastHit::entity);
		first = last;
	}
}

// How much further along a cast than its nearest hit another is still met, a share of its length.
constexpr float kLevelFraction = 1.0e-5f;


// Every hit as near as the nearest: Jolt's closest-hit collector keeps the first of two as near that
// it meets, whichever body it searched first, where the tie is the lower entity's (NearestPerBody).
// Its hits are named as Jolt's own collectors name theirs.
template <class Collector> class NearestHits final : public Collector
{
  public:
	using ResultType = typename Collector::ResultType;


	void AddHit(const ResultType &hit) override
	{
		mHits.push_back(hit);

		// Searched on a hair past it, for a body level with it that Jolt's bounds, rounded otherwise,
		// put a little further: it passes on only hits nearer than this. NearestPerBody orders them.
		this->UpdateEarlyOutFraction(
		    std::min(this->GetEarlyOutFraction(), hit.mFraction + kLevelFraction));
	}

	std::vector<ResultType> mHits;
};


// What a ray meets of the bodies the broad phase finds along it, each cast against over the stretch
// that passes it (Detail::SpanNear) as Jolt's own narrow phase would cast the whole ray.
class RayBodies final : public JPH::RayCastBodyCollector
{
  public:
	// The ray from a point of the world's, its direction of unit length, for the nearest hits alone or
	// for every body's.
	RayBodies(
	    const Detail::FrameWorld &world, const CastBodies &filter, const glm::dvec3 &frameOrigin,
	    const glm::dvec3 &origin, const glm::dvec3 &along, double maxDistance, bool nearestOnly,
	    std::vector<CastHit> &hits)
	    : m_world{world}, m_filter{filter}, m_frameOrigin{frameOrigin}, m_origin{origin},
	      m_along{along}, m_maxDistance{maxDistance}, m_nearestOnly{nearestOnly}, m_hits{hits}
	{
	}


	void AddHit(const ResultType &found) override
	{
		const JPH::BodyLockRead lock{m_world.System().GetBodyLockInterfaceNoLock(), found.mBodyID};
		JETTISON_VERIFY(lock.Succeeded());
		const JPH::Body &body = lock.GetBody();
		if (!m_filter.ShouldCollideLocked(body))
			return;
		const std::optional<Detail::RaySpan> span = Detail::SpanNear(
		    *body.GetShape(), m_origin - Detail::ToGlm(body.GetCenterOfMassPosition()), m_along,
		    m_maxDistance);
		if (!span)
			return;
		const JPH::RRayCast ray{
		    Detail::ToJolt(m_origin + m_along * span->from),
		    Detail::ToJolt(glm::vec3{m_along * span->length})};
		NearestHits<JPH::CastRayCollector> collector;
		body.GetTransformedShape().CastRay(ray, JPH::RayCastSettings{}, collector);
		for (const JPH::RayCastResult &hit : collector.mHits)
		{
			const double distance = span->from + static_cast<double>(hit.mFraction) * span->length;
			const JPH::RVec3 point = ray.GetPointOnRay(hit.mFraction);
			m_hits.push_back(
			    {EntityOf(body), distance, m_frameOrigin + Detail::ToGlm(point),
			     Detail::ToGlmFloat(body.GetWorldSpaceSurfaceNormal(hit.mSubShapeID2, point)),
			     Detail::PartOf(*body.GetShape(), hit.mSubShapeID2),
			     Detail::SurfaceIndexOf(*body.GetShape(), hit.mSubShapeID2)});

			// Searched on past it for a body level with it, as NearestHits does.
			if (m_nearestOnly)
				UpdateEarlyOutFraction(
				    std::min(
				        GetEarlyOutFraction(),
				        static_cast<float>((distance + Detail::kLevelDistance) / m_maxDistance) +
				            kLevelFraction));
		}
	}

  private:
	const Detail::FrameWorld &m_world;
	const CastBodies &m_filter;
	glm::dvec3 m_frameOrigin;
	glm::dvec3 m_origin;
	glm::dvec3 m_along;
	double m_maxDistance;
	bool m_nearestOnly;
	std::vector<CastHit> &m_hits;
};

// Jolt's pool threads' stacks for the crash handler, made as each starts and given up as it ends, so
// an overflow on one is reported as on the engine's own threads.
thread_local std::optional<Platform::ThreadCrashStack> joltCrashStack;


std::unique_ptr<JPH::JobSystem> MakeJobs(std::uint32_t threads)
{
	if (threads == 0)
		return std::make_unique<JPH::JobSystemSingleThreaded>(JPH::cMaxPhysicsJobs);
	auto pool = std::make_unique<JPH::JobSystemThreadPool>();
	pool->SetThreadInitFunction([](int /*thread*/) { joltCrashStack.emplace(); });
	pool->SetThreadExitFunction([](int /*thread*/) { joltCrashStack.reset(); });
	pool->Init(JPH::cMaxPhysicsJobs, JPH::cMaxPhysicsBarriers, static_cast<int>(threads));
	return pool;
}


// A save's state as Prepare reads it. Shared, since std::any holds only what it can copy.
// A frame's model made from the world's state (RunTimeFrame): from that entity at that revision.
struct MadeFrame
{
	entt::entity holder{entt::null};
	std::uint32_t revision{0};
	std::unique_ptr<const FrameModel> model;
};

using MadeFrames = std::map<std::uint64_t, MadeFrame>;

// A body of a frame's model that rails are on, placed once a step for everything on it: a platform's
// berths, decks and buggies are dozens, and its body's orbit is the most of a step's cost. Not state.
struct RailsSite
{
	const FrameModel *model{nullptr};
	std::string body;

	// Where the body is as the step that last placed it ends, and that step's number
	// (PhysicsWorld::Impl::steps).
	Sim::Transform at;
	std::uint64_t placedIn{0};
};

// What an entity's rails were checked to be on, kept by its index, so they are checked and their
// body found by name only as they change, not every step. Not state.
struct RailsEntry
{
	entt::entity entity{entt::null};
	std::uint64_t frame{Sim::kNoFrame};

	// The frames' models as the rails were checked (PhysicsWorld::Impl::framesRevision).
	std::uint64_t revision{0};
	std::uint32_t site{0};

	// Its place in the step that last placed it, and that step's number.
	std::uint32_t placement{0};
	std::uint64_t placedIn{0};
};

// Where the rails put an entity as the step ends.
struct Placement
{
	entt::entity entity;
	const OnRails *rails;
	std::uint32_t site;
	Sim::Transform to;
};

struct Pending
{
	MadeFrames made;
	std::map<WorldKey, std::unique_ptr<Detail::FrameWorld>> worlds;
	std::map<entt::entity, Record> records;
	std::map<Pair, bool> touching;
	std::vector<ContactEvent> contacts;
	std::map<entt::entity, JointRecord> joints;
};
} // namespace

struct PhysicsWorld::Impl
{
	explicit Impl(const PhysicsSettings &physicsSettings)
	    : settings{physicsSettings}, jobs{MakeJobs(settings.threads)}
	{
	}


	// A piece is read if it is not here, and throws as Detail::Pieces::Need does.
	const ShapeEntry *FindShape(std::string_view name) const
	{
		if (const auto found = shapes.find(name); found != shapes.end())
			return found->second.get();
		Detail::Pieces::Piece *piece = pieces ? pieces->Find(name) : nullptr;
		return piece != nullptr ? &pieces->Need(*piece) : nullptr;
	}


	const Detail::Pieces::Piece *FindPiece(std::string_view name) const
	{
		return pieces ? pieces->Find(name) : nullptr;
	}


	// The models made from the state: the save's own while one is loaded, until it is taken or
	// refused, so what checks it finds the frames the world will have.
	const MadeFrames &Made() const
	{
		const std::shared_ptr<const Pending> pending = loading.lock();
		return pending ? pending->made : madeFrames;
	}


	const FrameModel *FindFrame(std::uint64_t frame) const
	{
		return FindFrame(frame, Made());
	}


	// The model made from the state, of those given, ahead of the one defined.
	const FrameModel *FindFrame(std::uint64_t frame, const MadeFrames &from) const
	{
		if (const auto found = from.find(frame); found != from.end())
			return found->second.model.get();
		const auto found = frames.find(frame);
		return found == frames.end() ? nullptr : found->second.get();
	}


	// The models the registry's RunTimeFrames have, by frame: each made by the maker in entity order,
	// but for one the current models hold from that entity at that revision, left null to be kept
	// (Adopt). Throws std::invalid_argument as MakeFrames does.
	MadeFrames Remake(const entt::registry &registry, const MadeFrames &current) const
	{
		MadeFrames next;
		if (!maker || !registry.storage<RunTimeFrame>())
			return next;
		for (const entt::entity holder : Sim::InEntityOrder<RunTimeFrame>(registry))
		{
			const RunTimeFrame &frame = registry.get<RunTimeFrame>(holder);
			if (frame.frame == Sim::kNoFrame)
				throw std::invalid_argument{
				    std::format("Physics: {} defines a frame of none", Sim::Describe(holder))};
			MadeFrame &entry = next[frame.frame];
			if (entry.holder != entt::null)
				throw std::invalid_argument{std::format(
				    "Physics: {} defines frame {:#x}, which {} does", Sim::Describe(holder),
				    frame.frame, Sim::Describe(entry.holder))};
			entry.holder = holder;
			entry.revision = frame.revision;
			const auto was = current.find(frame.frame);
			if (was != current.end() && was->second.holder == holder &&
			    was->second.revision == frame.revision)
				continue;
			entry.model = maker(registry, holder);
			if (!entry.model)
				throw std::invalid_argument{std::format(
				    "Physics: frame {:#x} of {} is made as nothing", frame.frame,
				    Sim::Describe(holder))};
		}
		return next;
	}


	// Puts the models Remake gave in use, keeping those it left null.
	void Adopt(MadeFrames &next) noexcept
	{
		bool remade = next.size() != madeFrames.size();
		for (auto &[frame, entry] : next)
		{
			if (!entry.model)
				entry.model = std::move(madeFrames.at(frame).model);
			else
				remade = true;
		}
		madeFrames = std::move(next);
		if (remade)
			++framesRevision;
	}


	// Whether the models made from the state are those the registry's RunTimeFrames have now.
	bool FramesMade(const entt::registry &registry) const
	{
		std::size_t held = 0;
		if (const auto *storage = maker ? registry.storage<RunTimeFrame>() : nullptr)
			for (const auto [holder, frame] : storage->each())
			{
				const auto found = madeFrames.find(frame.frame);
				if (found == madeFrames.end() || found->second.holder != holder ||
				    found->second.revision != frame.revision)
					return false;
				++held;
			}
		return held == madeFrames.size();
	}


	// Why a body cannot be in the local frame its key names, or nothing: the frame's own always
	// takes one, and a local frame has to be a body of a defined frame.
	std::optional<std::string> UnknownFrame(const WorldKey &key) const
	{
		return UnknownFrame(key, Made());
	}


	std::optional<std::string> UnknownFrame(const WorldKey &key, const MadeFrames &from) const
	{
		if (key.localFrame.empty())
			return std::nullopt;
		const FrameModel *model = FindFrame(key.frame, from);
		if (!model)
			return std::format(
			    "is in the local frame of '{}' in frame {:#x}, which is not defined", key.localFrame,
			    key.frame);
		if (!model->HasBody(key.localFrame))
			return std::format(
			    "is in the local frame of '{}', which frame {:#x} has no body of", key.localFrame,
			    key.frame);
		return std::nullopt;
	}


	// The local frame's origin at a time, in its frame: none for the frame's own. The key has been
	// checked (UnknownFrame).
	glm::dvec3 Origin(const WorldKey &key, double simSeconds) const
	{
		return Origin(key, simSeconds, Made());
	}


	glm::dvec3 Origin(const WorldKey &key, double simSeconds, const MadeFrames &from) const
	{
		if (key.localFrame.empty())
			return glm::dvec3{0.0};
		return FindFrame(key.frame, from)->BodyAt(key.localFrame, simSeconds).position;
	}


	// Why an entity cannot be on those rails in the frame, or nothing.
	std::optional<std::string> UnknownRails(std::uint64_t frame, const OnRails &rails) const
	{
		const FrameModel *model = FindFrame(frame);
		if (!model)
			return std::format("frame {:#x} is not defined", frame);
		if (!model->HasBody(rails.body))
			return std::format("frame {:#x} has no body '{}'", frame, rails.body);
		return std::nullopt;
	}


	// A world made for a key on this step, its frame where it is as the step begins and moving as it
	// did over the step before: a body made still in a platform's frame is moving with the platform,
	// and falls with it, gaining the step's gravity as the frame gains its change of speed.
	Detail::FrameWorld &World(const WorldKey &key, const FrameMotion &motion)
	{
		std::unique_ptr<Detail::FrameWorld> &world = worlds[key];
		if (!world)
		{
			world = NewWorld();
			world->frameOrigin = motion.start;
			world->frameVelocity = motion.before;
			world->motion = motion;
		}
		return *world;
	}


	// The entry the entity's rails are kept in.
	RailsEntry &RailsOf(entt::entity entity)
	{
		const auto index = static_cast<std::size_t>(entt::to_entity(entity));
		if (index >= railsEntries.size())
			railsEntries.resize(index + 1);
		return railsEntries[index];
	}


	// The entity's rails, if this step has placed it.
	const RailsEntry *PlacedRails(entt::entity entity) const
	{
		const auto index = static_cast<std::size_t>(entt::to_entity(entity));
		if (index >= railsEntries.size() || railsEntries[index].entity != entity ||
		    railsEntries[index].placedIn != steps)
			return nullptr;
		return &railsEntries[index];
	}


	// Whether the entry holds those rails in that frame, checked against the frames' models as they
	// are.
	bool RailsChecked(
	    const RailsEntry &entry, entt::entity entity, std::uint64_t frame, const OnRails &onRails) const
	{
		return entry.entity == entity && entry.frame == frame && entry.revision == framesRevision &&
		       sites[entry.site].body == onRails.body;
	}


	// Keeps the rails, which UnknownRails has passed, in the entry.
	void KeepRails(RailsEntry &entry, entt::entity entity, std::uint64_t frame, const OnRails &onRails)
	{
		if (sitesRevision != framesRevision)
		{
			sites.clear();
			siteNumbers.clear();
			sitesRevision = framesRevision;
		}
		const auto [found, made] =
		    siteNumbers.try_emplace({frame, onRails.body}, static_cast<std::uint32_t>(sites.size()));
		if (made)
			sites.push_back({FindFrame(frame), onRails.body, {}, 0});
		entry = {entity, frame, framesRevision, found->second, 0, 0};
	}


	std::unique_ptr<Detail::FrameWorld> NewWorld() const
	{
		auto world = std::make_unique<Detail::FrameWorld>(*layers, settings);
		world->System().SetContactListener(&recorder);
		return world;
	}


	// Every local frame of the frame that the options search, with its origin as a cast sees it, in the
	// order worlds step in.
	template <typename Visit>
	void ForEachFrame(std::uint64_t frame, const CastOptions &options, Visit visit) const
	{
		for (auto found = worlds.lower_bound(WorldKey{frame, {}});
		     found != worlds.end() && found->first.frame == frame; ++found)
			if (!options.localFrame || *options.localFrame == found->first.localFrame)
				visit(
				    *found->second, options.framesAt && !UnknownFrame(found->first)
				                        ? Origin(found->first, *options.framesAt)
				                        : found->second->frameOrigin);
	}


	// The bodies the shape, placed at a point of the frame, overlaps across every local frame, in
	// entity order and each once.
	std::vector<entt::entity> Overlapping(
	    std::uint64_t frame, const JPH::Shape &shape, const Sim::Transform &at,
	    const CastOptions &options) const
	{
		const JPH::DefaultObjectLayerFilter layer = CastLayer(options);
		const CastBodies filter{options};
		std::vector<entt::entity> overlapped;
		ForEachFrame(
		    frame, options,
		    [&](const Detail::FrameWorld &world, const glm::dvec3 &frameOrigin)
		    {
			    const JPH::RVec3 base = Detail::ToJolt(at.position - frameOrigin);
			    JPH::AllHitCollisionCollector<JPH::CollideShapeCollector> collector;
			    world.System().GetNarrowPhaseQueryNoLock().CollideShape(
			        &shape, JPH::Vec3::sOne(),
			        JPH::RMat44::sRotationTranslation(Detail::ToJolt(at.orientation).Normalized(), base)
			            .PreTranslated(shape.GetCenterOfMass()),
			        JPH::CollideShapeSettings{}, base, collector, {}, layer, filter);
			    for (const JPH::CollideShapeResult &hit : collector.mHits)
			    {
				    const JPH::BodyLockRead lock{
				        world.System().GetBodyLockInterfaceNoLock(), hit.mBodyID2};
				    JETTISON_VERIFY(lock.Succeeded());
				    overlapped.push_back(EntityOf(lock.GetBody()));
			    }
		    });
		std::ranges::sort(overlapped);
		overlapped.erase(std::ranges::unique(overlapped).begin(), overlapped.end());
		return overlapped;
	}


	// Wakes the dynamic bodies resting against those given, which are in entity order, as they are
	// moved or removed: Jolt looks for the contacts of what is awake, so a sleeper would not miss them.
	void WakeAgainst(const std::vector<entt::entity> &disturbed)
	{
		if (disturbed.empty())
			return;
		const auto wake = [&](entt::entity from, entt::entity entity)
		{
			if (!std::ranges::binary_search(disturbed, from))
				return;
			const Record &record = records.at(entity);
			if (record.body.kind == BodyKind::Dynamic &&
			    !record.world->System().GetBodyInterfaceNoLock().IsActive(record.id))
				record.world->System().GetBodyInterfaceNoLock().ActivateBody(record.id);
		};
		for (const auto &[pair, sensor] : touching)
		{
			if (sensor)
				continue;
			wake(pair.first, pair.second);
			wake(pair.second, pair.first);
		}
	}


	// Wakes the dynamic bodies a static one, just put where it is, may meet there: neither being awake,
	// Jolt would not look. In identifier order, where the broad phase's is its history.
	static void WakeAround(Detail::FrameWorld &world, const JPH::BodyID &id)
	{
		JPH::AABox bounds =
		    world.System().GetBodyInterfaceNoLock().GetTransformedShape(id).GetWorldSpaceBounds();
		bounds.ExpandBy(
		    JPH::Vec3::sReplicate(world.System().GetPhysicsSettings().mSpeculativeContactDistance));
		JPH::AllHitCollisionCollector<JPH::CollideShapeBodyCollector> near;
		world.System().GetBroadPhaseQuery().CollideAABox(bounds, near);
		std::ranges::sort(near.mHits, std::less{});
		for (const JPH::BodyID &body : near.mHits)
			if (world.System().GetBodyInterfaceNoLock().GetMotionType(body) ==
			        JPH::EMotionType::Dynamic &&
			    !world.System().GetBodyInterfaceNoLock().IsActive(body))
				world.System().GetBodyInterfaceNoLock().ActivateBody(body);
	}


	// Puts the body, just made, to sleep on what it lies against, which Jolt finds only for what is
	// awake.
	void Rest(entt::entity entity)
	{
		const Record &record = records.at(entity);
		const JPH::PhysicsSystem &system = record.world->System();
		record.world->System().GetBodyInterfaceNoLock().DeactivateBody(record.id);
		const JPH::Body &body = BodyOf(record);
		const JPH::RVec3 base = body.GetCenterOfMassPosition();
		JPH::CollideShapeSettings touch;
		touch.mMaxSeparationDistance = system.GetPhysicsSettings().mSpeculativeContactDistance;
		JPH::AABox bounds = body.GetWorldSpaceBounds();
		bounds.ExpandBy(JPH::Vec3::sReplicate(touch.mMaxSeparationDistance));
		JPH::AllHitCollisionCollector<JPH::CollideShapeBodyCollector> near;
		system.GetBroadPhaseQuery().CollideAABox(
		    bounds, near, {}, system.GetDefaultLayerFilter(body.GetObjectLayer()));
		std::ranges::sort(near.mHits, std::less{});
		for (const JPH::BodyID &id : near.mHits)
		{
			const JPH::BodyLockRead lock{system.GetBodyLockInterfaceNoLock(), id};
			JETTISON_VERIFY(lock.Succeeded());
			const JPH::Body &other = lock.GetBody();
			if (id == record.id || other.IsSensor() ||
			    !body.GetCollisionGroup().CanCollide(other.GetCollisionGroup()))
				continue;
			JPH::AnyHitCollisionCollector<JPH::CollideShapeCollector> met;
			JPH::CollisionDispatch::sCollideShapeVsShape(
			    body.GetShape(), other.GetShape(), JPH::Vec3::sOne(), JPH::Vec3::sOne(),
			    body.GetCenterOfMassTransform().PostTranslated(-base).ToMat44(),
			    other.GetCenterOfMassTransform().PostTranslated(-base).ToMat44(), {}, {}, touch, met);
			const Pair pair = Ordered(entity, EntityOf(other));
			if (met.HadHit() && touching.emplace(pair, false).second)
				contacts.push_back({ContactPhase::Began, pair.first, pair.second, false});
		}
	}


	// Ends every contact the entity's body had, as it is removed.
	void EndContacts(entt::entity entity)
	{
		for (auto found = touching.begin(); found != touching.end();)
		{
			if (found->first.first != entity && found->first.second != entity)
			{
				++found;
				continue;
			}
			contacts.push_back(
			    {ContactPhase::Ended, found->first.first, found->first.second, found->second});
			found = touching.erase(found);
		}
	}


	// Makes the body in its world, with the identifier the world gives it or, from a save, the one
	// it had, at its place in the world's frame, and awake unless it is static or made asleep. Its
	// record is the caller's to keep.
	void Make(
	    Detail::FrameWorld &world, const JPH::BodyID &id, entt::entity entity, const Record &record,
	    const ShapeEntry &shape, bool asleep = false) const
	{
		const JPH::BodyCreationSettings creation = MakeSettings(
		    entity, record.body, shape, record.placed, world.frameOrigin, settings,
		    LayerNumber(record.body.layer), GroupOf(entity, record.body));
		JPH::Body *made = world.System().GetBodyInterfaceNoLock().CreateBodyWithID(id, creation);

		// Capacity was checked, and the identifier is one the world holds free for it.
		JETTISON_VERIFY(made != nullptr);

		// Jolt asserts on a velocity it is made with past its limits, which a game or a save can give
		// (the save fuzz target's save-crash-angular.bin), and clamps one to them as it steps, so
		// the body is given its velocity clamped so. Not yet in the world, it needs no lock.
		if (creation.mMotionType == JPH::EMotionType::Dynamic)
		{
			made->SetLinearVelocityClamped(Detail::ToJolt(record.velocity.linear));
			made->SetAngularVelocityClamped(Detail::ToJolt(record.velocity.angular));
		}
		world.System().GetBodyInterfaceNoLock().AddBody(
		    id, asleep || (record.body.kind == BodyKind::Static && !record.body.sensor)
		            ? JPH::EActivation::DontActivate
		            : JPH::EActivation::Activate);
	}


	// What the body is kept apart from others by (Detail::Apart), where anything can keep it so.
	JPH::CollisionGroup GroupOf(entt::entity entity, const Body &body) const
	{
		if (!body.group && !jointed)
			return {};
		return {apart.GetPtr(), body.group.value_or(kNoGroup), entt::to_integral(entity)};
	}


	static JPH::Body &BodyOf(const Record &record)
	{
		const JPH::BodyLockWrite lock{record.world->System().GetBodyLockInterfaceNoLock(), record.id};
		JETTISON_VERIFY(lock.Succeeded());
		return lock.GetBody();
	}


	// Makes the joint between its ends' bodies, those given, in the world they are in, driven as its
	// record says; its record is the caller's to keep. A joint neither of whose ends is dynamic is made
	// without a constraint.
	static void MakeJoint(
	    entt::entity entity, JointRecord &joint, const std::map<entt::entity, Record> &bodies)
	{
		const auto first = bodies.find(joint.joint.first.body);
		const Record &second = bodies.at(joint.joint.second.body);
		joint.world = second.world;
		if (second.body.kind != BodyKind::Dynamic &&
		    (first == bodies.end() || first->second.body.kind != BodyKind::Dynamic))
			return;
		joint.constraint = Detail::MakeConstraint(
		    joint.joint, first == bodies.end() ? JPH::Body::sFixedToWorld : BodyOf(first->second),
		    BodyOf(second), entt::to_integral(entity));
		Detail::Drive(*joint.constraint, joint.joint, joint.drive);
		joint.world->System().AddConstraint(joint.constraint);
	}


	// Wakes the joint's dynamic ends that still have bodies: Jolt solves a joint only as one of them is
	// awake.
	void WakeEnds(const Joint &joint) const
	{
		for (const entt::entity end : {joint.first.body, joint.second.body})
			if (const auto found = records.find(end);
			    found != records.end() && found->second.body.kind == BodyKind::Dynamic)
				found->second.world->System().GetBodyInterfaceNoLock().ActivateBody(found->second.id);
	}


	// Takes the joint from Jolt, before either of its ends' bodies is, and forgets it.
	void Unmake(entt::entity entity)
	{
		const auto found = joints.find(entity);
		if (found == joints.end())
			return;
		if (found->second.constraint)
			found->second.world->System().RemoveConstraint(found->second.constraint);
		WakeEnds(found->second.joint);
		for (const entt::entity end : {found->second.joint.first.body, found->second.joint.second.body})
			if (const auto record = records.find(end); record != records.end())
				LetSleep(record->second, true);
		joints.erase(found);
	}


	// Whether Jolt may put the body to sleep, which it decides for one that is not jointed.
	static void LetSleep(Record &record, bool may)
	{
		if (record.body.kind != BodyKind::Dynamic || record.body.sensor)
			return;
		JPH::Body &body = BodyOf(record);
		if (body.GetAllowSleeping() != may)
			body.SetAllowSleeping(may);
	}


	// Which bodies the joints keep apart, once any is made or gone.
	void KeepApart() const
	{
		std::vector<std::pair<entt::entity, entt::entity>> pairs;
		for (const auto &[entity, joint] : joints)
			if (!joint.joint.collide && joint.joint.first.body != entt::null)
				pairs.emplace_back(joint.joint.first.body, joint.joint.second.body);
		apart->Keep(std::move(pairs));
	}


	// Breaks a joint made or not: off its entity, and told as the step ends.
	void Break(
	    entt::registry &registry, entt::entity entity, JointBreak reason,
	    const Detail::JointLoad &load = {})
	{
		const Joint &joint = registry.get<Joint>(entity);
		broken.push_back(
		    {entity, joint.first.body, joint.second.body, reason, load.force, load.torque});
		Unmake(entity);
		registry.remove<Joint, JointDrive>(entity);
	}


	// The number of a layer the body or cast is in, checked to be defined (Unmakeable, CastLayer).
	std::uint32_t LayerNumber(const std::optional<std::string> &layer) const
	{
		return layer ? layerNumbers.find(*layer)->second : Detail::Layers::kNone;
	}


	// What a cast as the options' layer may hit: what a moving body of that layer meets, which for
	// none is every body. Throws std::invalid_argument for a layer not defined.
	JPH::DefaultObjectLayerFilter CastLayer(const CastOptions &options) const
	{
		if (options.layer && !layerNumbers.contains(*options.layer))
			throw std::invalid_argument{
			    std::format("Physics: a cast as layer '{}', which is not defined", *options.layer)};
		return JPH::DefaultObjectLayerFilter{
		    layers->pairs, Detail::Layers::Moving(LayerNumber(options.layer))};
	}

	PhysicsSettings settings;

	// Replaced by DefineLayers only while no Jolt world is made: each world keeps references to it.
	std::unique_ptr<Detail::Layers> layers = std::make_unique<Detail::Layers>();
	LayerNumbers layerNumbers;

	// What the layers were defined by, for what decides by them without Jolt's tables
	// (LayersMeet): definitions, not state.
	LayerDefinitions layerDefinitions;

	// What keeps a group's bodies apart (Body::group), and a joint's (Joint::collide).
	JPH::Ref<Detail::Apart> apart{new Detail::Apart};

	JPH::TempAllocatorImplWithMallocFallback scratch{kTempAllocatorBytes};

	// The thread that steps the world alone, or Jolt's pool beside it (PhysicsSettings::threads).
	std::unique_ptr<JPH::JobSystem> jobs;

	// Before the worlds, whose bodies hold the shapes, so it goes after them.
	std::map<std::string, std::shared_ptr<const ShapeEntry>, std::less<>> shapes;

	// None until AttachPieces.
	std::unique_ptr<Detail::Pieces> pieces;

	// Every world's listener, which Jolt's callbacks write to as a world steps: mutable, since a
	// world read from a save is given it before the load is committed. Before the worlds, which
	// point to it.
	mutable ContactRecorder recorder;
	std::map<WorldKey, std::unique_ptr<Detail::FrameWorld>> worlds;

	// Ordered by entity, which is the order every step visits bodies in.
	std::map<entt::entity, Record> records;

	// The joints made, in entity order, which is the order they are made, solved and broken in.
	// State, saved.
	std::map<entt::entity, JointRecord> joints;

	// Those the last step broke, for the system to tell.
	std::vector<JointBroken> broken;

	// The steps in a row that ended with nothing dynamic or awake and no body made or removed. Not
	// state: it only says when a step may be passed over, to the same state, and a load starts it
	// again.
	std::uint64_t restingSteps{0};

	// What touches what, and whether one of each pair is a sensor; and the contacts the last step
	// began and ended. State, saved.
	std::map<Pair, bool> touching;
	std::vector<ContactEvent> contacts;

	// The end of the last step or skip, which every entity on rails and every body is placed for.
	std::optional<double> placedAt;

	// By frame: definitions, not state, so neither saved nor hashed.
	std::map<std::uint64_t, std::unique_ptr<const FrameModel>> frames;

	// What makes the frames defined while the world runs, none until AttachRunTimeFrames, and the
	// models it made, by frame: definitions made from the state, so neither saved nor hashed.
	FrameMaker maker;
	MadeFrames madeFrames;

	// What Prepare read of the save being loaded, which the load holds: gone once it is refused.
	std::weak_ptr<const Pending> loading;

	// Moved on whenever a frame's model may have become another (DefineFrame, MakeFrames, a load), so
	// what was checked against the models is checked again.
	std::uint64_t framesRevision{0};

	// The models every body's local frame was last found in: not state.
	std::uint64_t worldsRevision{0};

	// The steps taken, by which a step tells what it has found itself (RailsSite, RailsEntry): not
	// state.
	std::uint64_t steps{0};

	// The bodies rails are on, by frame and body, made again as the models change; each entity's
	// rails, by its index; and the step's placements, kept for their capacity. Not state.
	std::vector<RailsSite> sites;
	std::map<std::pair<std::uint64_t, std::string>, std::uint32_t> siteNumbers;
	std::uint64_t sitesRevision{0};
	std::vector<RailsEntry> railsEntries;
	std::vector<Placement> placements;
	bool reportedUpdateError{false};

	// Whether a character's walk meeting more bodies than it keeps contacts for has been logged.
	bool reportedCrowd{false};

	// Whether the world saves characters (AttachCharacters), so a character can be made.
	bool characters{false};

	// Whether it saves joints (AttachJoints).
	bool jointed{false};


	// The ray's hits, the nearest and those as near or every one, from every local frame searched: each
	// body once, at its nearest, nearest first and a tie by entity.
	std::vector<CastHit> RayHits(
	    std::uint64_t frame, const glm::dvec3 &origin, const glm::dvec3 &direction, double maxDistance,
	    const CastOptions &options, bool nearestOnly) const
	{
		const glm::dvec3 along = CastDirection(origin, direction, maxDistance);
		const JPH::DefaultObjectLayerFilter layer = CastLayer(options);
		const CastBodies filter{options};
		std::vector<CastHit> hits;
		ForEachFrame(
		    frame, options,
		    [&](const Detail::FrameWorld &world, const glm::dvec3 &frameOrigin)
		    {
			    const glm::dvec3 from = origin - frameOrigin;
			    RayBodies bodies{world, filter,      frameOrigin, from,
			                     along, maxDistance, nearestOnly, hits};
			    world.System().GetBroadPhaseQuery().CastRay(
			        {JPH::Vec3{Detail::ToJolt(from)}, Detail::ToJolt(glm::vec3{along * maxDistance})},
			        bodies, {}, layer);
		    });
		NearestPerBody(hits);
		LevelHits(hits);
		return hits;
	}


	// The swept shape's hits that the collector keeps, from every local frame searched and in order, as
	// RayHits's are.
	template <class Collector>
	std::vector<CastHit> ShapeHits(
	    std::uint64_t frame, std::string_view shape, const Sim::Transform &start,
	    const glm::dvec3 &direction, double maxDistance, const CastOptions &options) const
	{
		const glm::dvec3 along = CastDirection(start.position, direction, maxDistance);
		const ShapeEntry *entry = FindShape(shape);
		if (!entry)
			throw std::invalid_argument{std::format("Physics: shape '{}' is not defined", shape)};

		// Jolt sweeps convex shapes alone.
		if (entry->mesh)
			throw std::invalid_argument{
			    std::format("Physics: shape '{}' is a mesh, which has no inside to sweep", shape)};
		const JPH::DefaultObjectLayerFilter layer = CastLayer(options);
		const CastBodies filter{options};
		std::vector<CastHit> hits;
		ForEachFrame(
		    frame, options,
		    [&](const Detail::FrameWorld &world, const glm::dvec3 &frameOrigin)
		    {
			    const JPH::RVec3 at = Detail::ToJolt(start.position - frameOrigin);
			    const JPH::RShapeCast cast = JPH::RShapeCast::sFromWorldTransform(
			        entry->shape, JPH::Vec3::sOne(),
			        JPH::RMat44::sRotationTranslation(
			            Detail::ToJolt(start.orientation).Normalized(), at),
			        Detail::ToJolt(glm::vec3{along * maxDistance}));
			    Collector collector;
			    world.System().GetNarrowPhaseQueryNoLock().CastShape(
			        cast, JPH::ShapeCastSettings{}, at, collector, {}, layer, filter);
			    for (const JPH::ShapeCastResult &hit : collector.mHits)
				    hits.push_back(ShapeHit(world, hit, at, frameOrigin, along, maxDistance));
		    });
		NearestPerBody(hits);
		return hits;
	}
};


PhysicsWorld::PhysicsWorld(const PhysicsSettings &settings)
{
	if (settings.maxBodies == 0 || settings.maxBodies > JPH::BodyID::cMaxBodyIndex + 1 ||
	    settings.maxBodyPairs == 0 || settings.maxContactConstraints == 0)
		throw std::invalid_argument{std::format(
		    "Physics: capacities of {} bodies, {} pairs and {} contacts are not capacities",
		    settings.maxBodies, settings.maxBodyPairs, settings.maxContactConstraints)};
	if (!std::isfinite(settings.maxLinearVelocity) || settings.maxLinearVelocity <= 0.0f ||
	    settings.maxLinearVelocity > kSpeedOfLight)
		throw std::invalid_argument{std::format(
		    "Physics: a speed limit of {} m/s is not a limit of more than none and at most light's {} "
		    "m/s",
		    settings.maxLinearVelocity, kSpeedOfLight)};
	if (settings.threads > kMaxPhysicsThreads)
		throw std::invalid_argument{std::format(
		    "Physics: {} threads is more than the {} a world steps on", settings.threads,
		    kMaxPhysicsThreads)};
	Detail::EnsureJolt();
	m_pImpl = std::make_unique<Impl>(settings);
}


PhysicsWorld::~PhysicsWorld() = default;


PhysicsWorld &PhysicsWorld::Attach(Sim::SimWorld &world, const PhysicsSettings &settings)
{
	RegisterTypes();

	// Held before it is handed over, so the world's WorldService need not be cast back down.
	std::unique_ptr<PhysicsWorld> owned{new PhysicsWorld{settings}};
	PhysicsWorld &physics = *owned;
	world.AddService(std::string{kServiceName}, std::move(owned));
	world.RegisterComponent<Body>();
	world.RegisterComponent<Velocity>();
	world.RegisterComponent<OnRails>();
	world.RegisterComponent<LocalFrame>();
	world.RegisterComponent<Handling>();
	world.RegisterComponent<FlightControls>();
	world.ShowInSnapshots<Thrust>();
	world.RegisterCommand<SetFlightControls>(
	    [](Sim::SimWorld &target, const SetFlightControls &command)
	    {
		    entt::registry &registry = target.Registry();
		    if (!registry.valid(command.vehicle))
			    return;
		    if (!Sim::MayFly(registry, command.vehicle, command.sender))
		    {
			    target.Events().Emit(
			        FlightControlsRefused{
			            command.sender, command.vehicle, Sim::MakeReason(Reason::NotAtHelm)});
			    return;
		    }
		    registry.emplace_or_replace<FlightControls>(command.vehicle, command.controls);
	    });
	world.RegisterCommand<Pick>(
	    [&physics](Sim::SimWorld &target, const Pick &pick)
	    {
		    Picked answer{pick.sender, pick.request};

		    // A ray presentation drew of nothing, a degenerate camera's, is answered with nothing
		    // rather than stopping the step.
		    const double length = glm::length(pick.direction);
		    if (Math::IsFinite(pick.origin) && std::isfinite(length) && length > 0.0 &&
		        std::isfinite(pick.maxDistance) && pick.maxDistance > 0.0 && std::isfinite(pick.time))
			    if (const std::optional<CastHit> hit = physics.CastRay(
			            pick.frame, pick.origin, pick.direction, pick.maxDistance,
			            {pick.ignore, false, pick.time}))
				    answer = {pick.sender,   pick.request, hit->entity,
				              hit->distance, hit->point,   hit->normal};
		    target.Events().Emit(answer);
	    });
	world.RegisterSystem(
	    {std::string{kFlightSystemName},
	     Ecs::TickPhase::Simulation,
	     Ecs::Access::Of<Handling, FlightControls, Sim::Transform, Stopped>()
	         .Writing<Velocity, Thrust>(),
	     {},
	     [](entt::registry &registry, double fixedStep) { StepFlight(registry, fixedStep); }},
	    {.next = [](const Sim::SimWorld &target)
	     {
		     return FlightAtRest(target.Registry(), target.FixedStep())
		                ? std::numeric_limits<std::uint64_t>::max()
		                : target.Clock().Step();
	     }});
	world.RegisterSystem(
	    {std::string{kSystemName},
	     Ecs::TickPhase::Simulation,
	     Ecs::Access::Of<
	         Body, Sim::InFrame, OnRails, LocalFrame, Piece, Character, CharacterControls,
	         RunTimeFrame>()
	         .Writing<
	             Sim::Transform, Velocity, CharacterState, CharacterGround, Joint, JointDrive,
	             Stopped>(),
	     {std::string{kFlightSystemName}},
	     [&physics, &world](entt::registry &registry, double fixedStep)
	     {
		     const Time::SimClock &clock = world.Clock();
		     physics.Step(registry, clock.Now(), clock.TimeAt(clock.Step() + 1), fixedStep);
		     for (const JointBroken &broken : physics.m_pImpl->broken)
			     world.Events().Emit(broken);
	     }},
	    {.next = [&physics](const Sim::SimWorld &target)
	     { return physics.QuietFrom(target.Registry(), target.Clock().Step(), target.Clock().Now()); },
	     .skip = [&physics](Sim::SimWorld &target, std::uint64_t /*passed*/, double lastBegan)
	     { physics.Skip(target.Registry(), lastBegan, target.Clock().Now(), target.FixedStep()); }});
	return physics;
}


void PhysicsWorld::AttachCharacters(Sim::SimWorld &world)
{
	if (m_pImpl->characters)
		throw std::logic_error{"Physics: characters are already attached"};
	world.RegisterComponent<Character>();
	world.RegisterComponent<CharacterControls>();
	world.RegisterComponent<CharacterState>();
	world.ShowInSnapshots<CharacterState>();
	world.ShowInSnapshots<CharacterGround>();
	world.RegisterCommand<SetCharacterControls>(
	    [](Sim::SimWorld &target, const SetCharacterControls &command)
	    {
		    entt::registry &registry = target.Registry();
		    if (!registry.valid(command.character))
			    return;
		    const auto refuse = [&](Reason reason)
		    {
			    target.Events().Emit(
			        CharacterControlsRefused{
			            command.sender, command.character, Sim::MakeReason(reason)});
		    };
		    if (!Sim::MayCommand(registry, command.character, command.sender))
			    refuse(Reason::NotController);
		    else if (Detail::Unwanted(command.controls))
			    refuse(Reason::NotAVelocity);
		    else
			    registry.emplace_or_replace<CharacterControls>(command.character, command.controls);
	    });
	m_pImpl->characters = true;
}


void PhysicsWorld::AttachJoints(Sim::SimWorld &world)
{
	if (m_pImpl->jointed)
		throw std::logic_error{"Physics: joints are already attached"};
	if (!m_pImpl->worlds.empty())
		throw std::logic_error{"Physics: joints are attached before any body is made"};
	world.RegisterComponent<Joint>();
	world.RegisterComponent<JointDrive>();
	world.RegisterCommand<DriveJoint>(
	    [](Sim::SimWorld &target, const DriveJoint &command)
	    {
		    entt::registry &registry = target.Registry();
		    const Joint *joint =
		        registry.valid(command.joint) ? registry.try_get<Joint>(command.joint) : nullptr;
		    if (joint == nullptr)
			    return;
		    const auto refuse = [&](Reason reason)
		    {
			    target.Events().Emit(
			        DriveJointRefused{command.sender, command.joint, Sim::MakeReason(reason)});
		    };
		    if (!Sim::MayCommand(registry, command.joint, command.sender))
			    refuse(Reason::NotController);
		    else if (!joint->motor)
			    refuse(Reason::NoMotor);
		    else if (!Detail::IsAim(command.drive))
			    refuse(Reason::NotAnAim);
		    else
			    registry.emplace_or_replace<JointDrive>(command.joint, command.drive);
	    });
	m_pImpl->jointed = true;
}


void PhysicsWorld::DefineShape(std::string name, const ShapeDefinition &shape)
{
	Detail::CheckNewShape(name, HasShape(name));
	auto entry = std::make_shared<const ShapeEntry>(
	    Detail::BuildShape(name, shape), HasMesh(shape), BoundingRadius(shape), shape);
	m_pImpl->shapes.emplace(std::move(name), std::move(entry));
}


void PhysicsWorld::AttachPieces(Sim::SimWorld &world, PieceReader read)
{
	if (!read)
		throw std::invalid_argument{"Physics: pieces need a reader"};
	if (m_pImpl->pieces)
		throw std::logic_error{"Physics: pieces are already attached"};
	world.RegisterComponent<Piece>();
	m_pImpl->pieces = std::make_unique<Detail::Pieces>(std::move(read));
}


void PhysicsWorld::DefinePiece(std::string name, const glm::vec3 &least, const glm::vec3 &greatest)
{
	if (!m_pImpl->pieces)
		throw std::logic_error{"Physics: pieces are attached before one is defined"};
	Detail::CheckNewShape(name, HasShape(name));
	m_pImpl->pieces->Define(std::move(name), least, greatest);
}


void PhysicsWorld::DefineShapes(const Sim::DefinitionRegistry &definitions)
{
	for (const std::string &name : definitions.Names<ShapeDefinition>())
		DefineShape(name, *definitions.Find<ShapeDefinition>(name));
}


void PhysicsWorld::DefineLayers(const LayerDefinitions &layers)
{
	Impl &impl = *m_pImpl;
	if (!impl.layerNumbers.empty())
		throw std::logic_error{"Physics: the layers are already defined"};
	if (!impl.worlds.empty())
		throw std::logic_error{"Physics: layers are defined before any body is made"};
	Detail::CheckLayers(layers);
	LayerNumbers numbers;
	for (const auto &[name, layer] : layers)
		numbers.emplace(name, static_cast<std::uint32_t>(numbers.size() + 1));
	std::vector<std::pair<std::uint32_t, std::uint32_t>> meetings;
	for (const auto &[name, layer] : layers)
		for (const std::string &other : layer.meets)
			meetings.emplace_back(numbers.at(name), numbers.at(other));
	impl.layers =
	    std::make_unique<Detail::Layers>(static_cast<std::uint32_t>(numbers.size() + 1), meetings);
	impl.layerNumbers = std::move(numbers);
	impl.layerDefinitions = layers;
}


void PhysicsWorld::DefineLayers(const Sim::DefinitionRegistry &definitions)
{
	DefineLayers(Detail::LayersIn(definitions));
}


bool PhysicsWorld::HasShape(std::string_view name) const
{
	return m_pImpl->shapes.contains(name) || IsPiece(name);
}


std::size_t PhysicsWorld::ReadWithPieces(PieceCompanion companion)
{
	if (!companion)
		throw std::invalid_argument{"Physics: nothing to read with the pieces"};
	if (!m_pImpl->pieces)
		throw std::logic_error{"Physics: pieces are attached before what is read with them"};
	return m_pImpl->pieces->Accompany(std::move(companion));
}


std::shared_ptr<const void> PhysicsWorld::ReadWith(std::string_view piece, std::size_t companion) const
{
	Detail::Pieces::Piece *found = m_pImpl->pieces ? m_pImpl->pieces->Find(piece) : nullptr;
	return found ? m_pImpl->pieces->Need(*found).beside.at(companion) : nullptr;
}


namespace
{
// How far under a hit the next is looked for, in metres.
constexpr double kPastHit = 0.01;

// Two heights of the ground are one within this, in metres: a cast's rounding, and far less than an
// edit.
constexpr double kSameHeight = 1.0e-3;


// The height of the shape's surface under or over a place, of those there are the nearest to one.
std::optional<double> SurfaceNear(const ShapeEntry &entry, const glm::dvec3 &place, double height)
{
	constexpr glm::dvec3 kDown{0.0, -1.0, 0.0};

	std::optional<double> nearest;

	// From over all of it, and to under all of it.
	const JPH::AABox bounds = entry.shape->GetLocalBounds();
	const JPH::Vec3 centre = entry.shape->GetCenterOfMass();
	double from = double{(centre + bounds.mMax).GetY()} + 1.0;
	const double least = double{(centre + bounds.mMin).GetY()} - 1.0;
	while (const std::optional<Detail::ShapeHit> hit =
	           Detail::CastRayOnShape(*entry.shape, {place.x, from, place.z}, kDown, from - least))
	{
		const double at = from - hit->distance;
		if (!nearest || std::abs(at - height) < std::abs(*nearest - height))
			nearest = at;

		// From inside a solid the next is where it begins.
		if (hit->distance <= 0.0)
			break;
		from = at - kPastHit;
	}
	return nearest;
}
} // namespace


bool PhysicsWorld::RereadPiece(Sim::SimWorld &world, std::string_view name)
{
	Impl &impl = *m_pImpl;
	Detail::Pieces::Piece *piece = impl.pieces ? impl.pieces->Find(name) : nullptr;
	if (piece == nullptr)
		return false;
	const std::shared_ptr<const ShapeEntry> was = impl.pieces->Reread(*piece);
	if (!was)
		return false;
	const ShapeEntry &now = *piece->load->entry;
	entt::registry &registry = world.Registry();
	std::size_t moved = 0;
	for (auto &[ground, record] : impl.records)
	{
		if (record.body.shape != name)
			continue;
		record.stale = true;
		const Sim::Transform at = registry.get<Sim::Transform>(ground);
		for (const auto &[entity, other] : impl.records)
		{
			const auto *body = registry.try_get<Body>(entity);
			if (other.key != record.key || body == nullptr || registry.all_of<OnRails>(entity) ||
			    (body->kind != BodyKind::Dynamic && body->kind != BodyKind::Character))
				continue;
			auto &place = registry.get<Sim::Transform>(entity);
			const glm::dvec3 local = glm::conjugate(at.orientation) * (place.position - at.position);
			const std::optional<Detail::ShapeHit> under =
			    Detail::CastRayOnShape(*was->shape, local, {0.0, -1.0, 0.0}, 2.0 * was->radius);
			if (!under)
				continue;
			const double height = local.y - under->distance;
			if (const std::optional<double> to = SurfaceNear(now, local, height);
			    to && std::abs(*to - height) > kSameHeight)
			{
				place.position += at.orientation * glm::dvec3{0.0, *to - height, 0.0};
				++moved;
			}
		}
	}
	world.MarkUnreplayable();
	Core::Log(
	    Core::Severity::Info, kPhysics,
	    "piece '{}' is read again, {} bodies moved with its ground: this run cannot be replayed", name,
	    moved);
	return true;
}


PieceReads PhysicsWorld::Reads() const
{
	return m_pImpl->pieces ? m_pImpl->pieces->Reads() : PieceReads{};
}


Detail::Pieces *PhysicsWorld::AllPieces()
{
	return m_pImpl->pieces.get();
}


bool PhysicsWorld::IsPiece(std::string_view name) const
{
	return m_pImpl->FindPiece(name) != nullptr;
}


std::vector<std::pair<entt::entity, entt::entity>> PhysicsWorld::Meetings() const
{
	std::vector<std::pair<entt::entity, entt::entity>> meetings;
	for (const auto &[pair, sensor] : m_pImpl->touching)
		if (!sensor)
			meetings.emplace_back(pair.first, pair.second);
	for (const auto &[entity, joint] : m_pImpl->joints)
		meetings.emplace_back(joint.joint.first.body, joint.joint.second.body);
	return meetings;
}


const LayerDefinitions &PhysicsWorld::Layers() const
{
	return m_pImpl->layerDefinitions;
}


const ShapeDefinition *PhysicsWorld::FindShapeDefinition(std::string_view name) const
{
	const ShapeEntry *entry = m_pImpl->FindShape(name);
	return entry ? &entry->definition : nullptr;
}


std::shared_ptr<const ShapeEntry> PhysicsWorld::Built(std::string_view name) const
{
	if (const auto found = m_pImpl->shapes.find(name); found != m_pImpl->shapes.end())
		return found->second;
	return m_pImpl->pieces ? m_pImpl->pieces->Loaded(name) : nullptr;
}


double PhysicsWorld::ShapeRadius(std::string_view name) const
{
	if (const Detail::Pieces::Piece *piece = m_pImpl->FindPiece(name))
		return piece->radius;
	const ShapeEntry *entry = m_pImpl->FindShape(name);
	if (!entry)
		throw std::invalid_argument{std::format("Physics: shape '{}' is not defined", name)};
	return entry->radius;
}


std::pair<glm::vec3, glm::vec3> PhysicsWorld::ShapeBounds(std::string_view name) const
{
	if (const Detail::Pieces::Piece *piece = m_pImpl->FindPiece(name))
		return {piece->least, piece->greatest};
	const ShapeEntry *entry = m_pImpl->FindShape(name);
	if (!entry)
		throw std::invalid_argument{std::format("Physics: shape '{}' is not defined", name)};

	// Jolt has a shape's bounds from its centre of mass, which a compound's is moved to.
	const JPH::Vec3 centre = entry->shape->GetCenterOfMass();
	const JPH::AABox bounds = entry->shape->GetLocalBounds();
	return {Detail::ToGlmFloat(centre + bounds.mMin), Detail::ToGlmFloat(centre + bounds.mMax)};
}


double PhysicsWorld::LargestShapeRadius() const
{
	double largest = m_pImpl->pieces ? m_pImpl->pieces->LargestRadius() : 0.0;
	for (const auto &[name, entry] : m_pImpl->shapes)
		largest = std::max(largest, entry->radius);
	return largest;
}


std::function<glm::dvec3(const glm::dvec3 &)> FrameModel::GravityAt(double /*simSeconds*/) const
{
	return {};
}


void PhysicsWorld::DefineFrame(std::uint64_t frame, std::unique_ptr<const FrameModel> model)
{
	if (!model)
		throw std::invalid_argument{std::format("Physics: frame {:#x} is defined as nothing", frame)};
	if (m_pImpl->frames.contains(frame))
		throw std::invalid_argument{std::format("Physics: frame {:#x} is already defined", frame)};
	m_pImpl->frames.emplace(frame, std::move(model));
	++m_pImpl->framesRevision;
}


void PhysicsWorld::AttachRunTimeFrames(Sim::SimWorld &world, FrameMaker maker)
{
	if (!maker)
		throw std::invalid_argument{"Physics: frames defined while the world runs need a maker"};
	if (m_pImpl->maker)
		throw std::logic_error{"Physics: frames defined while the world runs are already attached"};
	world.RegisterComponent<RunTimeFrame>();
	m_pImpl->maker = std::move(maker);
}


void PhysicsWorld::MakeFrames(const entt::registry &registry)
{
	MadeFrames next = m_pImpl->Remake(registry, m_pImpl->madeFrames);
	m_pImpl->Adopt(next);
}


bool PhysicsWorld::HasFrame(std::uint64_t frame) const
{
	return m_pImpl->FindFrame(frame) != nullptr;
}


glm::dvec3 PhysicsWorld::Gravity(
    std::uint64_t frame, const glm::dvec3 &position, double simSeconds) const
{
	const FrameModel *model = m_pImpl->FindFrame(frame);
	const auto field = model ? model->GravityAt(simSeconds) : nullptr;
	return field ? field(position) : glm::dvec3{0.0};
}


std::optional<double> PhysicsWorld::PlacedAt() const
{
	return m_pImpl->placedAt;
}


glm::dvec3 PhysicsWorld::FrameOrigin(
    std::uint64_t frame, std::string_view local, double simSeconds) const
{
	const WorldKey key{frame, std::string{local}};
	if (const std::optional<std::string> problem = m_pImpl->UnknownFrame(key))
		throw std::invalid_argument{std::format("Physics: no frame origin: a body there {}", *problem)};
	return m_pImpl->Origin(key, simSeconds);
}


Sim::Transform PhysicsWorld::RailsPlace(
    std::uint64_t frame, const OnRails &rails, double simSeconds) const
{
	if (const std::optional<std::string> problem = m_pImpl->UnknownRails(frame, rails))
		throw std::invalid_argument{std::format("Physics: nowhere on rails: {}", *problem)};
	return RailsTransform(*m_pImpl->FindFrame(frame), rails, simSeconds);
}


Velocity PhysicsWorld::RailsVelocity(
    std::uint64_t frame, const OnRails &rails, std::string_view local, double simSeconds,
    double fixedStep) const
{
	const WorldKey key{frame, std::string{local}};
	if (const std::optional<std::string> problem = m_pImpl->UnknownRails(frame, rails))
		throw std::invalid_argument{std::format("Physics: no velocity on rails: {}", *problem)};
	if (const std::optional<std::string> problem = m_pImpl->UnknownFrame(key))
		throw std::invalid_argument{
		    std::format("Physics: no velocity on rails: a body there {}", *problem)};

	// The body taken from the local frame's origin before the place is put on it, so a place on the
	// body whose local frame it is moves only as the body turns, and not at all, to the bit, on one
	// that does not.
	const FrameModel &model = *m_pImpl->FindFrame(frame);
	const auto place = [&](double time)
	{
		const Sim::Transform body = model.BodyAt(rails.body, time);
		return OnBody({body.position - m_pImpl->Origin(key, time), body.orientation}, rails);
	};
	const Sim::Transform from = place(simSeconds);
	const Sim::Transform to = place(simSeconds + fixedStep);
	return ImpliedVelocity(from.position, from.orientation, to.position, to.orientation, fixedStep);
}


std::size_t PhysicsWorld::BodyCount() const
{
	return m_pImpl->records.size();
}


std::size_t PhysicsWorld::BodyCount(std::uint64_t frame) const
{
	std::size_t count = 0;
	for (const auto &[key, world] : m_pImpl->worlds)
		if (key.frame == frame)
			count += world->BodyCount();
	return count;
}


std::size_t PhysicsWorld::FrameCount(std::uint64_t frame) const
{
	return static_cast<std::size_t>(std::ranges::count(
	    m_pImpl->worlds, frame, [](const auto &entry) { return entry.first.frame; }));
}


std::vector<std::uint64_t> PhysicsWorld::Frames() const
{
	std::vector<std::uint64_t> frames;
	for (const auto &[key, world] : m_pImpl->worlds)
		if (frames.empty() || frames.back() != key.frame)
			frames.push_back(key.frame);
	return frames;
}


const std::vector<ContactEvent> &PhysicsWorld::Contacts() const
{
	return m_pImpl->contacts;
}


bool PhysicsWorld::Asleep(entt::entity entity) const
{
	const auto found = m_pImpl->records.find(entity);
	return found != m_pImpl->records.end() && found->second.body.kind != BodyKind::Static &&
	       !found->second.world->System().GetBodyInterfaceNoLock().IsActive(found->second.id);
}


std::vector<entt::entity> PhysicsWorld::Touching(entt::entity entity) const
{
	std::vector<entt::entity> touching;
	for (const auto &[pair, sensor] : m_pImpl->touching)
	{
		if (pair.first == entity)
			touching.push_back(pair.second);
		else if (pair.second == entity)
			touching.push_back(pair.first);
	}
	std::ranges::sort(touching);
	return touching;
}


std::optional<CastHit> PhysicsWorld::CastRay(
    std::uint64_t frame, const glm::dvec3 &origin, const glm::dvec3 &direction, double maxDistance,
    const CastOptions &options) const
{
	// The nearest of each local frame's nearest, ordered as CastRayAll's hits are.
	const std::vector<CastHit> hits =
	    m_pImpl->RayHits(frame, origin, direction, maxDistance, options, true);
	if (hits.empty())
		return std::nullopt;
	return hits.front();
}


std::string_view PhysicsWorld::SurfaceOf(const CastHit &hit) const
{
	const auto record = m_pImpl->records.find(hit.entity);
	const ShapeDefinition *shape =
	    record == m_pImpl->records.end() ? nullptr : FindShapeDefinition(record->second.body.shape);
	return shape == nullptr ? std::string_view{} : Physics::SurfaceOf(*shape, hit.part, hit.surface);
}


std::optional<CastHit> PhysicsWorld::CastRayOnShape(
    std::string_view shape, const glm::dvec3 &origin, const glm::dvec3 &direction,
    double maxDistance) const
{
	const glm::dvec3 along = CastDirection(origin, direction, maxDistance);
	const ShapeEntry *entry = m_pImpl->FindShape(shape);
	if (!entry)
		throw std::invalid_argument{std::format("Physics: shape '{}' is not defined", shape)};
	const std::optional<Detail::ShapeHit> hit =
	    Detail::CastRayOnShape(*entry->shape, origin, along, maxDistance);
	if (!hit)
		return std::nullopt;
	return CastHit{
	    entt::null, hit->distance, origin + along * hit->distance, glm::normalize(hit->normal),
	    hit->part,  hit->surface};
}


std::vector<CastHit> PhysicsWorld::CastRayAll(
    std::uint64_t frame, const glm::dvec3 &origin, const glm::dvec3 &direction, double maxDistance,
    const CastOptions &options) const
{
	return m_pImpl->RayHits(frame, origin, direction, maxDistance, options, false);
}


std::optional<CastHit> PhysicsWorld::CastShape(
    std::uint64_t frame, std::string_view shape, const Sim::Transform &start,
    const glm::dvec3 &direction, double maxDistance, const CastOptions &options) const
{
	// As CastRay's.
	const std::vector<CastHit> hits = m_pImpl->ShapeHits<NearestHits<JPH::CastShapeCollector>>(
	    frame, shape, start, direction, maxDistance, options);
	if (hits.empty())
		return std::nullopt;
	return hits.front();
}


std::vector<CastHit> PhysicsWorld::CastShapeAll(
    std::uint64_t frame, std::string_view shape, const Sim::Transform &start,
    const glm::dvec3 &direction, double maxDistance, const CastOptions &options) const
{
	return m_pImpl->ShapeHits<JPH::AllHitCollisionCollector<JPH::CastShapeCollector>>(
	    frame, shape, start, direction, maxDistance, options);
}


std::vector<entt::entity> PhysicsWorld::Overlap(
    std::uint64_t frame, std::string_view shape, const Sim::Transform &at,
    const CastOptions &options) const
{
	const ShapeEntry *entry = m_pImpl->FindShape(shape);
	if (!entry)
		throw std::invalid_argument{std::format("Physics: shape '{}' is not defined", shape)};

	// Jolt collides convex shapes against others.
	if (entry->mesh)
		throw std::invalid_argument{
		    std::format("Physics: shape '{}' is a mesh, which has no inside to overlap", shape)};
	if (!Math::IsFinite(at.position))
		throw std::invalid_argument{std::format(
		    "Physics: an overlap at ({}, {}, {}) is not a place", at.position.x, at.position.y,
		    at.position.z)};
	return m_pImpl->Overlapping(frame, *entry->shape, at, options);
}


std::vector<entt::entity> PhysicsWorld::OverlapSphere(
    std::uint64_t frame, const glm::dvec3 &centre, double radius, const CastOptions &options) const
{
	if (!Math::IsFinite(centre) || !std::isfinite(radius) || radius <= 0.0)
		throw std::invalid_argument{std::format(
		    "Physics: a sphere of radius {} at ({}, {}, {}) is not a shape to overlap", radius,
		    centre.x, centre.y, centre.z)};

	// Checked as Jolt holds it, a float: a radius too small or too large for one is refused too.
	const auto inFloat = static_cast<float>(radius);
	if (!(inFloat > 0.0f) || !std::isfinite(inFloat))
		throw std::invalid_argument{
		    std::format("Physics: a sphere of radius {} is past what a float holds", radius)};
	const JPH::Ref<JPH::SphereShape> sphere = new JPH::SphereShape(inFloat);
	return m_pImpl->Overlapping(frame, *sphere, {centre, glm::dquat{1.0, 0.0, 0.0, 0.0}}, options);
}


void PhysicsWorld::Step(entt::registry &registry, double simSeconds, double stepEnd, double fixedStep)
{
	ZoneScopedN("Physics::Step");
	Impl &impl = *m_pImpl;
	MakeFrames(registry);

	// The storages a step reads and writes for every body, found once rather than through the
	// registry a body at a time: with thousands of bodies, finding them was much of the step.
	auto &transforms = registry.storage<Sim::Transform>();
	auto &velocities = registry.storage<Velocity>();
	const auto &bodyStorage = registry.storage<Body>();
	const auto *inFrames = std::as_const(registry).storage<Sim::InFrame>();
	const auto *localFrames = std::as_const(registry).storage<LocalFrame>();
	const auto *pieces = std::as_const(registry).storage<Piece>();
	const auto isLetGo = [&](entt::entity entity)
	{ return pieces && pieces->contains(entity) && !pieces->get(entity).held; };
	const auto frameOf = [&](entt::entity entity)
	{ return inFrames && inFrames->contains(entity) ? inFrames->get(entity).frame : Sim::kNoFrame; };

	// 1. Where the rails put their entities as the step ends, every one found, and every body checked,
	// before any is moved. Rails are checked as they change, which is seldom, and not every step.
	++impl.steps;
	std::vector<Placement> &placements = impl.placements;
	placements.clear();
	for (const auto [entity, rails, transform] :
	     registry.view<const OnRails, const Sim::Transform>().each())
	{
		const std::uint64_t frame = frameOf(entity);
		if (frame == Sim::kNoFrame)
			continue;
		RailsEntry &entry = impl.RailsOf(entity);
		if (!impl.RailsChecked(entry, entity, frame, rails))
		{
			if (const std::optional<std::string> problem = impl.UnknownRails(frame, rails))
				throw std::invalid_argument{
				    std::format("Physics: {} cannot be on rails: {}", Sim::Describe(entity), *problem)};
			impl.KeepRails(entry, entity, frame, rails);
		}
		entry.placement = static_cast<std::uint32_t>(placements.size());
		entry.placedIn = impl.steps;
		placements.push_back({entity, &rails, entry.site, {}});
	}
	const auto localFrameOf = [&](entt::entity entity) -> const LocalFrame *
	{ return localFrames && localFrames->contains(entity) ? &localFrames->get(entity) : nullptr; };
	const auto velocityOf = [&](entt::entity entity) -> Velocity &
	{ return velocities.contains(entity) ? velocities.get(entity) : velocities.emplace(entity); };

	// 2. What changes: the bodies whose entity no longer makes them what they were, then the
	// entities that should have a body and will not, every one checked before anything changes.
	// Those that stay are kept in entity order, so a candidate that has its body is passed over at
	// once.
	std::vector<entt::entity> removals;
	std::vector<entt::entity> kept;
	kept.reserve(impl.records.size());
	for (const auto &[entity, record] : impl.records)
	{
		const Body *body = bodyStorage.contains(entity) ? &bodyStorage.get(entity) : nullptr;
		const LocalFrame *local = localFrameOf(entity);
		if (!body || record.stale || isLetGo(entity) || !transforms.contains(entity) ||
		    frameOf(entity) != record.key.frame ||
		    (local ? std::string_view{local->body} : std::string_view{}) != record.key.localFrame ||
		    (IsPutBy(registry, entity) ? MadeAs(registry, entity, *body) != record.body
		                               : *body != record.body))
			removals.push_back(entity);
		else
		{
			if (impl.worldsRevision != impl.framesRevision)
				if (const std::optional<std::string> problem = impl.UnknownFrame(record.key))
					throw std::invalid_argument{std::format(
					    "Physics: {} cannot be a body: it {}", Sim::Describe(entity), *problem)};
			kept.push_back(entity);
		}
	}
	struct Creation
	{
		entt::entity entity;
		WorldKey key;
		Body body;
		const ShapeEntry *shape;

		// Where the body is made.
		Sim::Transform placed;
	};
	std::vector<Creation> creations;
	const auto candidates = registry.view<const Body, const Sim::Transform>();
	for (const entt::entity entity : candidates)
	{
		if (std::ranges::binary_search(kept, entity) || isLetGo(entity))
			continue;
		WorldKey key = KeyOf(registry, entity);
		if (key.frame == Sim::kNoFrame)
			continue;
		Body body = MadeAs(registry, entity, candidates.get<const Body>(entity));
		const ShapeEntry *shape = impl.FindShape(body.shape);
		std::optional<std::string> problem =
		    Unmakeable(body, shape, key, impl.layerNumbers, impl.characters);
		if (!problem)
			problem = impl.UnknownFrame(key);
		if (problem)
			throw std::invalid_argument{
			    std::format("Physics: {} cannot be a body: it {}", Sim::Describe(entity), *problem)};
		creations.push_back({entity, std::move(key), std::move(body), shape, {}});
	}
	std::ranges::sort(creations, std::less{}, &Creation::entity);
	if (!creations.empty())
	{
		std::map<std::uint64_t, std::size_t> counts;
		for (const auto &[key, world] : impl.worlds)
			counts[key.frame] += world->BodyCount();
		for (const entt::entity entity : removals)
			--counts[impl.records.at(entity).key.frame];
		for (const Creation &creation : creations)
		{
			if (++counts[creation.key.frame] > impl.settings.maxBodies)
				throw std::invalid_argument{std::format(
				    "Physics: {} cannot be a body: frame {:#x} has its {} already",
				    Sim::Describe(creation.entity), creation.key.frame, impl.settings.maxBodies)};
		}
	}

	// A body is placed once for everything riding on it.
	for (Placement &placement : placements)
	{
		RailsSite &site = impl.sites[placement.site];
		if (site.placedIn != impl.steps)
		{
			site.at = site.model->BodyAt(site.body, stepEnd);
			site.placedIn = impl.steps;
		}
		placement.to = OnBody(site.at, *placement.rails);
	}

	// Where the step puts an entity before physics moves it: where its rails do, or where the game has.
	const auto transformOf = [&](entt::entity entity) -> const Sim::Transform &
	{
		if (const RailsEntry *entry = impl.PlacedRails(entity))
			return placements[entry->placement].to;
		return transforms.get(entity);
	};

	// Every frame's motion over the step: a world's frame starts where the last step left it, and a
	// new one's where its body is now. A world keeps its own (FrameWorld::motion), and a key with no
	// world yet is kept here until the step makes it one.
	for (const auto &[key, world] : impl.worlds)
		world->motion.reset();
	const auto motionIn = [&](const WorldKey &key, Detail::FrameWorld &world) -> const FrameMotion &
	{
		if (!world.motion)
		{
			const glm::dvec3 end = impl.Origin(key, stepEnd);
			world.motion = FrameMotion{
			    world.frameOrigin, end, (end - world.frameOrigin) / fixedStep, world.frameVelocity};
		}
		return *world.motion;
	};
	std::map<WorldKey, FrameMotion> unmade;
	const auto motionOf = [&](const WorldKey &key) -> const FrameMotion &
	{
		if (const auto world = impl.worlds.find(key); world != impl.worlds.end())
			return motionIn(key, *world->second);
		auto [found, made] = unmade.try_emplace(key);
		if (made)
		{
			FrameMotion &motion = found->second;
			motion.start = impl.Origin(key, simSeconds);
			motion.end = impl.Origin(key, stepEnd);
			motion.velocity = (motion.end - motion.start) / fixedStep;
			motion.before = (motion.start - impl.Origin(key, simSeconds - fixedStep)) / fixedStep;
		}
		return found->second;
	};

	// What the game wrote that Jolt would assert on, refused as the load refuses it (Unplaceable,
	// VelocityHolds), before anything changes: a transform past its broad phase or turned by no
	// rotation, and a velocity whose square a float cannot hold. A body is checked where the step
	// would write it to Jolt.
	const auto refuseUnusable = [&](entt::entity entity, const Body &body, const ShapeEntry &shape,
	                                const Sim::Transform *placed, const glm::dvec3 &origin, bool moved)
	{
		std::optional<std::string> problem;
		if (placed)
			problem = Unplaceable(*placed, origin, shape);
		const Velocity *velocity = velocities.contains(entity) ? &velocities.get(entity) : nullptr;
		if (!problem && moved && (body.kind == BodyKind::Dynamic || body.kind == BodyKind::Character) &&
		    velocity && !VelocityHolds(*velocity))
			problem = kBadVelocity;
		if (const auto *stopped = registry.try_get<Stopped>(entity);
		    !problem && stopped && !VelocityHolds(stopped->velocity))
			problem = kBadVelocity;
		if (!problem && body.kind == BodyKind::Character)
			problem = CannotWalk(registry, entity);
		if (problem)
			throw std::invalid_argument{
			    std::format("Physics: {} cannot be a body: it {}", Sim::Describe(entity), *problem)};
	};
	// Bodies of one shape come in runs, as a game makes them, so the last one found is asked first.
	const ShapeEntry *lastShape = nullptr;
	std::string_view lastShapeName;

	// The bodies removed, and those the game put elsewhere, which take their support with them. A
	// kinematic body is swept there, and wakes what it leaves.
	std::vector<entt::entity> disturbed = removals;
	for (const auto &[entity, record] : impl.records)
	{
		if (std::ranges::binary_search(removals, entity))
			continue;
		const FrameMotion &motion = motionIn(record.key, *record.world);
		const bool kinematic = record.body.kind == BodyKind::Kinematic;
		const Velocity *velocity = velocities.contains(entity) ? &velocities.get(entity) : nullptr;
		if (lastShape == nullptr || record.body.shape != lastShapeName)
		{
			lastShape = impl.FindShape(record.body.shape);
			lastShapeName = record.body.shape;

			// A load made it so (Prepare).
			if (lastShape == nullptr)
				throw std::invalid_argument{std::format(
				    "Physics: {} cannot be a body: it names shape '{}', which is not defined",
				    Sim::Describe(entity), lastShapeName)};
		}
		const Sim::Transform &transform = transformOf(entity);
		const bool written = !Detail::SameTransform(transform, record.placed);
		refuseUnusable(
		    entity, record.body, *lastShape, kinematic || written ? &transform : nullptr,
		    kinematic ? motion.end : motion.start, velocity && *velocity != record.velocity);
		if (written && (record.body.kind == BodyKind::Static || record.body.kind == BodyKind::Dynamic))
			disturbed.push_back(entity);
	}
	for (Creation &creation : creations)
	{
		// A kinematic body is made where the step begins and moved from there to where it ends.
		const Body &body = creation.body;
		const FrameMotion &motion = motionOf(creation.key);
		const Sim::Transform &transform = transformOf(creation.entity);
		const bool kinematic = body.kind == BodyKind::Kinematic;
		const auto *rails = kinematic ? registry.try_get<OnRails>(creation.entity) : nullptr;
		creation.placed =
		    rails ? RailsTransform(*impl.FindFrame(creation.key.frame), *rails, simSeconds) : transform;
		refuseUnusable(creation.entity, body, *creation.shape, &creation.placed, motion.start, true);
		if (kinematic)
			refuseUnusable(creation.entity, body, *creation.shape, &transform, motion.end, false);
	}

	// The joints: which are made, made again and gone, by where their ends will be. A joint is checked
	// as it changes, as a body is.
	std::vector<entt::entity> unjoined;
	std::vector<entt::entity> joined;
	std::vector<std::pair<entt::entity, JointBreak>> breaks;
	if (impl.jointed)
	{
		struct End
		{
			const WorldKey *key;
			const Body *body;
		};
		const auto endOf = [&](entt::entity entity) -> std::optional<End>
		{
			if (std::ranges::binary_search(kept, entity))
			{
				const Record &record = impl.records.at(entity);
				return End{&record.key, &record.body};
			}
			const auto made =
			    std::ranges::lower_bound(creations, entity, std::less{}, &Creation::entity);
			if (made == creations.end() || made->entity != entity)
				return std::nullopt;
			return End{&made->key, &made->body};
		};
		const auto refuse = [](entt::entity entity, const std::string &problem)
		{
			throw std::invalid_argument{
			    std::format("Physics: {} cannot be a joint: it {}", Sim::Describe(entity), problem)};
		};
		for (const auto &[entity, joint] : impl.joints)
			if (!registry.valid(entity) || !registry.all_of<Joint>(entity))
				unjoined.push_back(entity);
		for (const entt::entity entity : Sim::InEntityOrder<Joint>(registry))
		{
			const Joint &joint = registry.get<Joint>(entity);
			if (const auto *drive = registry.try_get<JointDrive>(entity);
			    drive != nullptr && !Detail::IsAim(*drive))
				refuse(entity, std::format("is driven to {}, which is not a target", drive->target));
			const auto was = impl.joints.find(entity);
			const bool same = was != impl.joints.end() && was->second.joint == joint;
			if (!same)
				if (const std::optional<std::string> problem = Detail::Unjoinable(joint))
					refuse(entity, *problem);
			const bool toWorld = joint.first.body == entt::null;
			const std::optional<End> second = endOf(joint.second.body);
			const std::optional<End> first = toWorld ? second : endOf(joint.first.body);
			if (!first || !second)
			{
				breaks.emplace_back(entity, JointBreak::EndGone);
				continue;
			}
			if (*first->key != *second->key)
			{
				breaks.emplace_back(entity, JointBreak::Parted);
				continue;
			}
			for (const End &end : {*first, *second})
				if (end.body->kind == BodyKind::Dynamic && end.body->mass < kMinDynamicMass)
					refuse(
					    entity, std::format(
					                "holds a body of {} kg, and needs {} kg or more", end.body->mass,
					                kMinDynamicMass));
			if (same && !std::ranges::binary_search(removals, joint.first.body) &&
			    !std::ranges::binary_search(removals, joint.second.body))
				continue;
			unjoined.push_back(entity);
			joined.push_back(entity);
		}
	}

	// Nothing is refused from here on.
	impl.worldsRevision = impl.framesRevision;
	for (const Placement &placement : placements)
		transforms.get(placement.entity) = placement.to;
	impl.contacts.clear();
	std::ranges::sort(disturbed);
	impl.WakeAgainst(disturbed);

	// A joint is taken from Jolt before the bodies it holds are, and one whose end the game has put
	// elsewhere wakes what hangs from it.
	impl.broken.clear();
	for (const entt::entity entity : unjoined)
		impl.Unmake(entity);
	for (const auto &[entity, reason] : breaks)
		impl.Break(registry, entity, reason);
	for (const auto &[entity, joint] : impl.joints)
		if (std::ranges::binary_search(disturbed, joint.joint.first.body) ||
		    std::ranges::binary_search(disturbed, joint.joint.second.body))
			impl.WakeEnds(joint.joint);

	// Whether anything dynamic in the world slept as the step began, found once a static body is put
	// somewhere: a game's start-up makes thousands, with nothing yet to wake.
	std::optional<std::set<const Detail::FrameWorld *>> sleepers;
	const auto hasSleeper = [&](const Detail::FrameWorld &world)
	{
		if (!sleepers)
		{
			sleepers.emplace();
			for (const auto &[entity, record] : impl.records)
				if (record.body.kind == BodyKind::Dynamic &&
				    !record.world->System().GetBodyInterfaceNoLock().IsActive(record.id))
					sleepers->insert(record.world);
		}
		return sleepers->contains(&world);
	};

	// A body made again in another local frame of its frame keeps its velocity, relative to the new
	// frame as it moved over the last step: the world it joins takes its own change of speed off
	// every body in it below.
	std::map<entt::entity, glm::dvec3> leftFrames;

	// Those that go again asleep, in entity order.
	std::vector<entt::entity> rested;
	for (const entt::entity entity : removals)
	{
		const auto found = impl.records.find(entity);
		Detail::FrameWorld &world = *found->second.world;
		if (registry.valid(entity) && Sim::FrameOf(registry, entity) == found->second.key.frame)
			leftFrames.emplace(entity, world.frameVelocity);
		impl.EndContacts(entity);
		world.System().GetBodyInterfaceNoLock().RemoveBody(found->second.id);
		world.System().GetBodyInterfaceNoLock().DestroyBody(found->second.id);
		world.Release(found->second.id);
		world.restingSteps = 0;
		if (impl.pieces)
			impl.pieces->Leave(found->second.body.shape);
		impl.records.erase(found);
	}
	for (Creation &creation : creations)
	{
		Record record;
		record.body = std::move(creation.body);
		record.placed = creation.placed;
		record.world = &impl.World(creation.key, motionOf(creation.key));
		if (record.body.kind != BodyKind::Static)
		{
			Velocity &velocity = registry.get_or_emplace<Velocity>(creation.entity);
			if (const auto *stopped = registry.try_get<Stopped>(creation.entity))
			{
				if (velocity == Velocity{})
					velocity = stopped->velocity;
				if (stopped->asleep && record.body.kind == BodyKind::Dynamic)
					rested.push_back(creation.entity);
				registry.remove<Stopped>(creation.entity);
			}
			if (const auto left = leftFrames.find(creation.entity); left != leftFrames.end())
				velocity.linear =
				    glm::vec3{glm::dvec3{velocity.linear} + left->second - record.world->frameVelocity};
			record.velocity = velocity;
		}
		record.key = std::move(creation.key);
		record.id = record.world->Allocate();
		record.world->restingSteps = 0;
		impl.Make(*record.world, record.id, creation.entity, record, *creation.shape);
		if (record.body.kind == BodyKind::Static && !record.body.sensor && hasSleeper(*record.world))
			Impl::WakeAround(*record.world, record.id);
		if (impl.pieces)
			impl.pieces->Join(record.body.shape);
		impl.records.emplace(creation.entity, std::move(record));
	}
	if (impl.pieces)
		impl.pieces->Sweep();
	std::erase_if(impl.worlds, [](const auto &entry) { return entry.second->BodyCount() == 0; });
	for (const entt::entity entity : joined)
	{
		JointRecord &joint = impl.joints[entity];
		joint.joint = registry.get<Joint>(entity);
		if (const auto *drive = registry.try_get<JointDrive>(entity))
			joint.drive = *drive;
		Impl::MakeJoint(entity, joint, impl.records);
		impl.WakeEnds(joint.joint);
	}
	for (auto &[entity, joint] : impl.joints)
	{
		const auto *drive = registry.try_get<JointDrive>(entity);
		const JointDrive asked = drive != nullptr ? *drive : JointDrive{};
		if (asked == joint.drive)
			continue;
		joint.drive = asked;
		if (joint.constraint)
			Detail::Drive(*joint.constraint, joint.joint, asked);
		impl.WakeEnds(joint.joint);
	}
	if (!unjoined.empty() || !joined.empty() || !breaks.empty())
		impl.KeepApart();
	for (const entt::entity entity : rested)
		impl.Rest(entity);
	for (const auto &[key, world] : impl.worlds)
		motionIn(key, *world);

	// 3. What the game wrote since the last step, then what changes a dynamic body's velocity
	// besides: its frame's gravity, from where the bodies are as the step begins (semi-implicit
	// Euler, as Jolt integrates, whose error over a low orbit's revolution is centimetres), less its
	// frame's change of speed since the last step. A frame on rails falls with its body, so beside a
	// platform that leaves the tide, a few ten-thousandths of a metre a second squared.
	const auto step = static_cast<float>(fixedStep);
	std::set<const Detail::FrameWorld *> moving;
	std::set<const Detail::FrameWorld *> walking;
	for (const auto &[entity, record] : impl.records)
	{
		if (record.body.kind == BodyKind::Dynamic || record.body.kind == BodyKind::Character)
			moving.insert(record.world);
		if (record.body.kind == BodyKind::Character)
			walking.insert(record.world);
	}
	using GravityField = std::function<glm::dvec3(const glm::dvec3 &)>;
	std::map<std::uint64_t, GravityField> fields;
	const GravityField none;
	const auto fieldOf = [&](std::uint64_t frame) -> const GravityField &
	{
		const FrameModel *model = impl.FindFrame(frame);
		if (!model)
			return none;
		auto [found, made] = fields.try_emplace(frame);
		if (made)
			found->second = model->GravityAt(simSeconds);
		return found->second;
	};

	// What touches another body, or is joined to one, which a sleeper rests on or hangs from: found
	// once there is a sleeper to ask about.
	std::optional<std::vector<entt::entity>> held;
	const auto isHeld = [&](entt::entity entity)
	{
		if (!held)
		{
			held.emplace();
			for (const auto &[pair, sensor] : impl.touching)
				if (!sensor)
					held->insert(held->end(), {pair.first, pair.second});
			for (const auto &[joint, record] : impl.joints)
				held->insert(held->end(), {record.joint.first.body, record.joint.second.body});
			std::ranges::sort(*held);
		}
		return std::ranges::binary_search(*held, entity);
	};
	for (auto &[entity, record] : impl.records)
	{
		JPH::BodyInterface &bodies = record.world->System().GetBodyInterfaceNoLock();
		const FrameMotion &motion = *record.world->motion;
		const Sim::Transform &transform = transforms.get(entity);
		switch (record.body.kind)
		{
			case BodyKind::Static:
			case BodyKind::Dynamic:
				if (!Detail::SameTransform(transform, record.placed))
				{
					bodies.SetPositionAndRotation(
					    record.id, Detail::ToJolt(transform.position - motion.start),
					    Detail::ToJolt(transform.orientation).Normalized(),
					    record.body.kind == BodyKind::Static && !record.body.sensor
					        ? JPH::EActivation::DontActivate
					        : JPH::EActivation::Activate);
					if (record.body.kind == BodyKind::Static && !record.body.sensor &&
					    hasSleeper(*record.world))
						Impl::WakeAround(*record.world, record.id);
					record.placed = transform;
				}
				break;
			case BodyKind::Kinematic:
				if (moving.contains(record.world))
				{
					// Moved from exactly where it was put, in a world a character walks in, as a load
					// makes it, rather than from where Jolt's integration left it, rounded: so a
					// character on a turning deck walks on in a world loaded mid-walk as it did in the
					// one saved.
					if (walking.contains(record.world))
						bodies.SetPositionAndRotation(
						    record.id, Detail::ToJolt(record.placed.position - motion.start),
						    Detail::ToJolt(record.placed.orientation).Normalized(),
						    JPH::EActivation::DontActivate);
					bodies.MoveKinematic(
					    record.id, Detail::ToJolt(transform.position - motion.end),
					    Detail::ToJolt(transform.orientation).Normalized(), step);

					// A sensor never sleeps while there is anything to see.
					if (record.body.sensor && !bodies.IsActive(record.id))
						bodies.ActivateBody(record.id);
				}
				else
				{
					// With nothing dynamic in its world a kinematic body pushes and senses nothing, so
					// it is put where it is, at rest and asleep: its state is then its place alone,
					// which a fast-forward puts it at in one step, where a sweep's would be the history
					// of every step (a ring turning after its planet, a platform's spin, the
					// rounding of a place far out). MoveKinematic sweeps it on from there once
					// something dynamic joins.
					// Its Velocity is still what moving there implies, as a sweep's would be.
					record.velocity = ImpliedVelocity(
					    record.placed.position - motion.start, record.placed.orientation,
					    transform.position - motion.end, transform.orientation, fixedStep);
					bodies.SetPositionAndRotation(
					    record.id, Detail::ToJolt(transform.position - motion.end),
					    Detail::ToJolt(transform.orientation).Normalized(),
					    JPH::EActivation::DontActivate);
					bodies.SetLinearAndAngularVelocity(
					    record.id, JPH::Vec3::sZero(), JPH::Vec3::sZero());
					bodies.DeactivateBody(record.id);
				}
				record.placed = transform;
				break;

			// Walked below, once every other body is where the step starts it from.
			case BodyKind::Character: break;
		}
		if (record.body.kind != BodyKind::Dynamic)
			continue;

		// A velocity the game wrote is relative to the frame as the last step moved it, as the one
		// physics wrote back is: the flight model changes what it read.
		glm::dvec3 change = motion.Change();
		const Velocity &velocity = velocityOf(entity);
		if (velocity != record.velocity)
		{
			bodies.SetLinearAndAngularVelocity(
			    record.id, Detail::ToJolt(velocity.linear), Detail::ToJolt(velocity.angular));
			record.velocity = velocity;
		}
		if (const GravityField &field = fieldOf(record.key.frame))
			change += field(record.placed.position) * fixedStep;

		// A pull wakes what it is added to, so one at rest on something is left asleep under the pull
		// it came to rest under, which for one that was put by asleep is this one.
		if (std::ranges::binary_search(rested, entity))
			record.pull = change;
		if (!bodies.IsActive(record.id) && StaysAsleep(change, record.pull, fixedStep) &&
		    isHeld(entity))
			continue;
		if (change != glm::dvec3{0.0})
			bodies.AddLinearVelocity(record.id, Detail::ToJolt(glm::vec3{change}));
		record.pull = change;
	}
	for (const auto &[key, world] : impl.worlds)
	{
		const FrameMotion &motion = *world->motion;
		world->frameOrigin = motion.end;
		world->frameVelocity = motion.velocity;
	}

	// Each character walked over the step, in entity order, before Jolt steps the rest: kinematic
	// bodies have the velocity of their move and dynamic ones theirs, so what it stands on carries it,
	// and its body is put where it walks to, as Jolt's own inner body is. Each is walked from its
	// record, its Transform if the game put it elsewhere and its Velocity if the game wrote one, so a
	// character a load made walks as the one saved.
	std::map<entt::entity, Velocity> walked;
	std::map<entt::entity, Velocity> met;
	for (auto &[entity, record] : impl.records)
	{
		if (record.body.kind != BodyKind::Character)
			continue;
		const FrameMotion &motion = *record.world->motion;
		Sim::Transform &transform = registry.get<Sim::Transform>(entity);
		if (!Detail::SameTransform(transform, record.placed))
			record.placed = transform;
		Velocity &velocity = registry.get_or_emplace<Velocity>(entity);
		if (velocity != record.velocity)
			record.velocity = velocity;
		if (!record.walker)
			record.walker = std::make_unique<Detail::Walker>(
			    *record.world, *impl.FindShape(record.body.shape)->shape, entity, record.id,
			    impl.layers->pairs, Detail::Layers::Moving(impl.LayerNumber(record.body.layer)),
			    impl.GroupOf(entity, record.body), step, impl.scratch);
		const GravityField &field = fieldOf(record.key.frame);
		const glm::dvec3 gravity = field ? field(record.placed.position) : glm::dvec3{0.0};
		const auto *character = registry.try_get<Character>(entity);
		const auto *controls = registry.try_get<CharacterControls>(entity);
		const JPH::Quat rotation = Detail::ToJolt(record.placed.orientation).Normalized();

		Detail::Strode strode = record.walker->Walk(
		    {Detail::ToJolt(record.placed.position - motion.start), rotation,
		     Detail::ToJolt(record.velocity.linear),
		     rotation * Detail::ToJolt(controls ? controls->velocity : glm::vec3{0.0f}),
		     Detail::ToJolt(glm::vec3{gravity + motion.Change() / fixedStep}), record.body.mass,
		     impl.settings.maxLinearVelocity, character ? *character : Character{}},
		    step, met, impl.scratch);
		record.world->System().GetBodyInterfaceNoLock().SetPositionAndRotation(
		    record.id, strode.position, strode.rotation, JPH::EActivation::DontActivate);
		record.placed = {motion.end + Detail::ToGlm(strode.position), Detail::ToGlm(strode.rotation)};
		record.velocity = {Detail::ToGlmFloat(strode.linear), Detail::ToGlmFloat(strode.angular)};
		transform = record.placed;
		velocity = record.velocity;
		registry.emplace_or_replace<CharacterState>(entity, strode.state);
		if (!strode.ground.cells.empty())
			registry.emplace_or_replace<CharacterGround>(entity, std::move(strode.ground));
		else
			registry.remove<CharacterGround>(entity);
		if (strode.crowded && !impl.reportedCrowd)
		{
			Core::Log(
			    Core::Severity::Warning, kPhysics,
			    "character {} met more than the {} bodies it keeps contacts for, so it walked by "
			    "those Jolt found first; said once",
			    Sim::Describe(entity), Detail::kCharacterMaxHits);
			impl.reportedCrowd = true;
		}
		walked.emplace(
		    entity, Velocity{Detail::ToGlmFloat(strode.approach), Detail::ToGlmFloat(strode.angular)});
	}
	impl.recorder.Walking(std::move(walked), std::move(met));

	// 4. The step. A world at rest is passed over, as a quiet step passes over them all (QuietFrom): a
	// game's platforms are a world each, most with nothing about them.
	const auto resting = [&moving](const Detail::FrameWorld &world)
	{
		return !moving.contains(&world) &&
		       world.System().GetNumActiveBodies(JPH::EBodyType::RigidBody) == 0;
	};
	for (const auto &[key, world] : impl.worlds)
	{
		if (world->restingSteps >= kRestingUpdates && resting(*world))
			continue;
		if (impl.jointed)
			Detail::PrimeStep(world->System(), step);
		impl.recorder.Begin(world->frameOrigin);
		const JPH::EPhysicsUpdateError errors =
		    world->System().Update(step, 1, &impl.scratch, impl.jobs.get());
		if (errors != JPH::EPhysicsUpdateError::None && !impl.reportedUpdateError)
		{
			// Jolt carries on with what fitted, as deterministically as ever; the step's contacts
			// were incomplete, and the capacities are too small for this frame.
			Core::Log(
			    Core::Severity::Warning, kPhysics,
			    "frame {:#x} outgrew its capacities ({:#x}: manifolds 1, pairs 2, contacts 4); "
			    "said once",
			    key.frame, static_cast<unsigned>(errors));
			impl.reportedUpdateError = true;
		}
		world->restingSteps = resting(*world) ? world->restingSteps + 1 : 0;
	}

	// 5. Where it left the moving bodies: a kinematic body's Transform is already where it was
	// moved to, and its velocity is what moving it there took.
	for (auto &[entity, record] : impl.records)
	{
		// A character's are written as it is walked.
		if (record.body.kind == BodyKind::Static || record.body.kind == BodyKind::Character)
			continue;
		// The body found once for its velocities and its place, as BodyInterface's getters each find
		// it: a moving body is never static, so they read it as they would.
		const JPH::BodyLockRead lock{record.world->System().GetBodyLockInterfaceNoLock(), record.id};
		JETTISON_VERIFY(lock.Succeeded());
		const JPH::Body &body = lock.GetBody();
		if (record.body.kind == BodyKind::Dynamic || moving.contains(record.world))
			record.velocity = {
			    Detail::ToGlmFloat(body.GetLinearVelocity()),
			    Detail::ToGlmFloat(body.GetAngularVelocity())};
		velocityOf(entity) = record.velocity;
		if (record.body.kind != BodyKind::Dynamic)
			continue;
		record.placed = {
		    record.world->frameOrigin + Detail::ToGlm(body.GetPosition()),
		    Detail::ToGlm(body.GetRotation())};
		transforms.get(entity) = record.placed;
	}

	// A jointed body is put back exactly where it was written to be, as a load makes it there: Jolt
	// holds it by its centre of mass, a rounding away, and a swinging one never settles to lose the
	// difference. Then the joints the step loaded past what they bear break, in entity order.
	std::set<entt::entity> hung;
	std::vector<std::pair<entt::entity, Detail::JointLoad>> overloaded;
	for (const auto &[entity, joint] : impl.joints)
	{
		if (!joint.constraint)
			continue;
		hung.insert({joint.joint.first.body, joint.joint.second.body});
		const Detail::JointLoad load = Detail::LoadOf(
		    Detail::ImpulsesOf(*joint.constraint, joint.joint.kind), joint.joint.kind, step);
		if (!(load.force <= joint.joint.breakForce.value_or(kMaxJointLoad)) ||
		    !(load.torque <= joint.joint.breakTorque.value_or(kMaxJointLoad)))
			overloaded.emplace_back(entity, load);
	}
	for (const entt::entity entity : hung)
	{
		const auto found = impl.records.find(entity);
		if (found == impl.records.end() || found->second.body.kind != BodyKind::Dynamic)
			continue;
		Record &record = found->second;
		Detail::Settle(
		    record.world->System(), Impl::BodyOf(record),
		    Detail::ToJolt(record.placed.position - record.world->frameOrigin),
		    Detail::ToJolt(record.placed.orientation).Normalized());
		record.still = IsStill(record.velocity) ? std::min(record.still + 1, kStillSteps) : 0;
		Impl::LetSleep(record, record.still == kStillSteps);
	}
	for (const auto &[entity, load] : overloaded)
		impl.Break(registry, entity, JointBreak::Load, load);
	if (!overloaded.empty())
		impl.KeepApart();

	// 6. What began and ended touching. A pair still touches while Jolt's cache holds a contact
	// between them, or a contact was added this step (a continuous body's, met as it was swept, is
	// not cached until the next); and while neither is awake, since Jolt drops a sleeping body's
	// contacts though it lies where it was.
	const std::map<Pair, Meeting> meetings = impl.recorder.Take();
	for (auto found = impl.touching.begin(); found != impl.touching.end();)
	{
		const Record &first = impl.records.at(found->first.first);
		const Record &second = impl.records.at(found->first.second);
		const JPH::BodyInterface &bodies = first.world->System().GetBodyInterfaceNoLock();
		if (meetings.contains(found->first) ||
		    first.world->System().WereBodiesInContact(first.id, second.id) ||
		    (!bodies.IsActive(first.id) && !bodies.IsActive(second.id)))
		{
			++found;
			continue;
		}
		impl.contacts.push_back(
		    {ContactPhase::Ended, found->first.first, found->first.second, found->second});
		found = impl.touching.erase(found);
	}
	for (const auto &[pair, meeting] : meetings)
		if (impl.touching.emplace(pair, meeting.sensor).second)
			impl.contacts.push_back(
			    {ContactPhase::Began, pair.first, pair.second, meeting.sensor, meeting.point,
			     meeting.normal, meeting.speed});
	std::ranges::sort(
	    impl.contacts, std::less{}, [](const ContactEvent &event)
	    { return std::tuple{event.first, event.second, event.phase == ContactPhase::Began}; });

	const bool allResting =
	    removals.empty() && creations.empty() &&
	    std::ranges::all_of(impl.worlds, [&](const auto &entry) { return resting(*entry.second); });
	impl.restingSteps = allResting ? impl.restingSteps + 1 : 0;
	impl.placedAt = stepEnd;
}


std::uint64_t PhysicsWorld::QuietFrom(
    const entt::registry &registry, std::uint64_t step, double now) const
{
	const Impl &impl = *m_pImpl;

	// Two: the first step with nothing awake still empties the contacts Jolt cached in the one before.
	if (impl.restingSteps < 2 || !impl.FramesMade(registry) ||
	    impl.worldsRevision != impl.framesRevision)
		return step;

	// One made this step, or whose ends have changed, is the next step's to see.
	if (!impl.joints.empty() || !registry.view<const Joint>().empty())
		return step;
	std::size_t bodies = 0;
	for (const auto [entity, body, transform] :
	     registry.view<const Body, const Sim::Transform>().each())
	{
		if (Sim::FrameOf(registry, entity) == Sim::kNoFrame || IsLetGo(registry, entity))
			continue;
		++bodies;
		const auto found = impl.records.find(entity);
		if (found == impl.records.end() || found->second.stale ||
		    (IsPutBy(registry, entity) ? MadeAs(registry, entity, body) != found->second.body
		                               : body != found->second.body) ||
		    KeyOf(registry, entity) != found->second.key)
			return step;

		// A kinematic body off rails is where the game puts it; a static one the game has moved is
		// placed by the next step.
		if (body.kind == BodyKind::Static ? !Detail::SameTransform(transform, found->second.placed)
		                                  : !registry.all_of<OnRails>(entity))
			return step;
	}
	if (bodies != impl.records.size())
		return step;

	// A body is put back where it was by a skip only if its rails are those it was placed by.
	std::map<std::pair<const FrameModel *, std::string_view>, Sim::Transform> bodiesAt;
	for (const auto [entity, rails, transform] :
	     registry.view<const OnRails, const Sim::Transform>().each())
	{
		const std::uint64_t frame = Sim::FrameOf(registry, entity);
		if (frame == Sim::kNoFrame)
			continue;
		if (impl.UnknownRails(frame, rails))
			return step;
		const auto record = impl.records.find(entity);
		if (record == impl.records.end())
			continue;
		const FrameModel *model = impl.FindFrame(frame);
		const auto [found, made] = bodiesAt.try_emplace({model, rails.body});
		if (made)
			found->second = model->BodyAt(rails.body, now);
		if (!Detail::SameTransform(OnBody(found->second, rails), record->second.placed))
			return step;
	}
	return std::numeric_limits<std::uint64_t>::max();
}


void PhysicsWorld::Skip(entt::registry &registry, double lastBegan, double now, double fixedStep)
{
	Impl &impl = *m_pImpl;
	impl.placedAt = now;

	// As Step's 1, 3 and 5 have them for the last step passed over, which ended at now: each body's
	// place as that step began and ended, found once for everything riding on it.
	std::map<
	    std::pair<const FrameModel *, std::string_view>,
	    std::optional<std::pair<Sim::Transform, Sim::Transform>>>
	    bodiesAt;
	for (const auto [entity, rails, transform] : registry.view<const OnRails, Sim::Transform>().each())
	{
		const std::uint64_t frame = Sim::FrameOf(registry, entity);
		if (frame == Sim::kNoFrame)
			continue;
		const FrameModel *model = impl.FindFrame(frame);
		const auto [found, made] = bodiesAt.try_emplace({model, rails.body});
		if (made && model && model->HasBody(rails.body))
			found->second.emplace(model->BodyAt(rails.body, lastBegan), model->BodyAt(rails.body, now));
		if (!found->second)
			continue;
		const Sim::Transform before = OnBody(found->second->first, rails);
		transform = OnBody(found->second->second, rails);
		const auto record = impl.records.find(entity);
		if (record == impl.records.end() || impl.UnknownFrame(record->second.key))
			continue;
		const glm::dvec3 start = impl.Origin(record->second.key, lastBegan);
		const glm::dvec3 end = impl.Origin(record->second.key, now);
		if (record->second.body.kind == BodyKind::Static)
		{
			// As Step's 3 puts one the rails moved.
			if (!Detail::SameTransform(transform, record->second.placed))
			{
				record->second.world->System().GetBodyInterfaceNoLock().SetPositionAndRotation(
				    record->second.id, Detail::ToJolt(transform.position - start),
				    Detail::ToJolt(transform.orientation).Normalized(),
				    record->second.body.sensor ? JPH::EActivation::Activate
				                               : JPH::EActivation::DontActivate);
				record->second.placed = transform;
			}
			continue;
		}
		record->second.velocity = ImpliedVelocity(
		    before.position - start, before.orientation, transform.position - end,
		    transform.orientation, fixedStep);
		record->second.world->System().GetBodyInterfaceNoLock().SetPositionAndRotation(
		    record->second.id, Detail::ToJolt(transform.position - end),
		    Detail::ToJolt(transform.orientation).Normalized(), JPH::EActivation::DontActivate);
		record->second.placed = transform;
		registry.emplace_or_replace<Velocity>(entity, record->second.velocity);
	}
	for (const auto &[key, world] : impl.worlds)
	{
		if (impl.UnknownFrame(key))
			continue;
		const glm::dvec3 start = impl.Origin(key, lastBegan);
		world->frameOrigin = impl.Origin(key, now);
		world->frameVelocity = (world->frameOrigin - start) / fixedStep;
	}
	impl.contacts.clear();
}


void PhysicsWorld::StartAt(Sim::SimWorld &world, double simSeconds)
{
	Impl &impl = *m_pImpl;
	entt::registry &registry = world.Registry();
	MakeFrames(registry);
	std::map<const Detail::FrameWorld *, glm::dvec3> were;
	for (const auto &[key, frameWorld] : impl.worlds)
		were.emplace(frameWorld.get(), frameWorld->frameOrigin);
	Skip(registry, simSeconds - world.FixedStep(), simSeconds, world.FixedStep());

	// What Jolt or a walk moves is where it was in its local frame, unless the game has put it
	// elsewhere since.
	for (auto &[entity, record] : impl.records)
	{
		if (record.body.kind != BodyKind::Dynamic && record.body.kind != BodyKind::Character)
			continue;
		const Sim::Transform was = record.placed;
		record.placed.position += record.world->frameOrigin - were.at(record.world);
		auto *transform = registry.valid(entity) ? registry.try_get<Sim::Transform>(entity) : nullptr;
		if (transform && Detail::SameTransform(*transform, was))
			*transform = record.placed;
	}
}


void PhysicsWorld::Save(Serialise::BinaryWriter &writer) const
{
	const Impl &impl = *m_pImpl;
	std::map<WorldKey, std::vector<const std::pair<const entt::entity, Record> *>> byWorld;
	for (const auto &entry : impl.records)
		byWorld[entry.second.key].push_back(&entry);

	writer.WriteUnsigned(kLayout, 2);
	writer.WriteUnsigned(impl.worlds.size(), 4);
	for (const auto &[key, world] : impl.worlds)
	{
		writer.Write(key.frame);
		writer.Write(key.localFrame);
		writer.Write(world->frameOrigin);
		writer.Write(world->frameVelocity);
		writer.Write(world->Sequences());
		const auto &bodies = byWorld.at(key);
		writer.WriteUnsigned(bodies.size(), 4);
		for (const auto *entry : bodies)
		{
			const Record &record = entry->second;
			writer.Write(entry->first);
			writer.WriteUnsigned(record.id.GetIndex(), 4);
			writer.Write(record.body);
			writer.Write(record.placed);
			writer.Write(record.velocity);
			writer.Write(!world->System().GetBodyInterfaceNoLock().IsActive(record.id));
		}
	}

	writer.WriteUnsigned(impl.touching.size(), 4);
	for (const auto &[pair, sensor] : impl.touching)
	{
		writer.Write(pair.first);
		writer.Write(pair.second);
		writer.Write(sensor);
	}
	writer.Write(impl.contacts);
	if (!impl.jointed)
		return;
	writer.WriteUnsigned(impl.joints.size(), 4);
	for (const auto &[entity, joint] : impl.joints)
	{
		writer.Write(entity);
		writer.Write(joint.joint);
		writer.Write(joint.drive);
		writer.Write(
		    joint.constraint ? Detail::ImpulsesOf(*joint.constraint, joint.joint.kind)
		                     : std::vector<float>{});
	}
}


std::any PhysicsWorld::Prepare(
    Serialise::BinaryReader &reader, const entt::registry &loaded,
    std::span<const entt::meta_any> /*queued*/, double simSeconds) const
{
	// The records may name entities the save no longer has, or whose Body, frame or local frame changed
	// after physics ran in the step the save was taken after: the next step deals with them as it
	// would have in the world saved, so they are read as they are.
	const Impl &impl = *m_pImpl;
	const std::uint64_t layout = reader.ReadUnsigned(2);
	if (layout != kLayout)
		reader.Fail(std::format("the physics state is layout {}, not {}", layout, kLayout));

	auto pending = std::make_shared<Pending>();

	// Every model made afresh, from the registry it will have: the one in use may have been made from
	// an entity of the same identifier and revision in another state.
	try
	{
		pending->made = impl.Remake(loaded, {});
	}
	catch (const std::invalid_argument &refused)
	{
		reader.Fail(refused.what());
	}

	const auto worldCount = static_cast<std::uint32_t>(reader.ReadUnsigned(4));
	for (std::uint32_t worldIndex = 0; worldIndex < worldCount; ++worldIndex)
	{
		WorldKey key;
		reader.Read(key.frame);
		reader.Read(key.localFrame);
		if (key.frame == Sim::kNoFrame ||
		    (!pending->worlds.empty() && key <= pending->worlds.rbegin()->first))
			reader.Fail(
			    std::format(
			        "the physics state's worlds are not in order at {:#x} '{}'", key.frame,
			        key.localFrame));
		if (const std::optional<std::string> problem = impl.UnknownFrame(key, pending->made))
			reader.Fail(std::format("a world {}", *problem));
		std::unique_ptr<Detail::FrameWorld> world = impl.NewWorld();
		reader.Read(world->frameOrigin);
		reader.Read(world->frameVelocity);

		// A frame's own world is its frame, which stays put. A local frame's moves with its body, at a
		// velocity Jolt is given in a float as the frame's speed changes, and asserts on if not finite.
		const bool still =
		    world->frameOrigin == glm::dvec3{0.0} && world->frameVelocity == glm::dvec3{0.0};
		if (key.localFrame.empty() ? !still
		                           : !Math::IsFinite(world->frameOrigin) ||
		                                 !FloatSquareHolds(glm::vec3{world->frameVelocity}))
			reader.Fail(
			    std::format(
			        "frame {:#x} '{}''s world is at ({}, {}, {}) moving at ({}, {}, {}), which it "
			        "cannot be",
			        key.frame, key.localFrame, world->frameOrigin.x, world->frameOrigin.y,
			        world->frameOrigin.z, world->frameVelocity.x, world->frameVelocity.y,
			        world->frameVelocity.z));

		// The step leaves a local frame's world where its rails put it as the step ends, so one
		// elsewhere was saved under other rails or edited, and the next step would carry its bodies
		// the whole way at once, at a change of speed Jolt may not hold.
		if (!key.localFrame.empty())
		{
			const glm::dvec3 railed = impl.Origin(key, simSeconds, pending->made);
			if (!(glm::distance(world->frameOrigin, railed) <= kSavedOriginTolerance))
				reader.Fail(
				    std::format(
				        "frame {:#x} '{}''s world is at ({}, {}, {}), not at ({}, {}, {}), where its "
				        "rails put it at {} s",
				        key.frame, key.localFrame, world->frameOrigin.x, world->frameOrigin.y,
				        world->frameOrigin.z, railed.x, railed.y, railed.z, simSeconds));
		}
		std::vector<std::uint8_t> sequences;
		reader.Read(sequences);
		if (sequences.size() > impl.settings.maxBodies)
			reader.Fail(
			    std::format(
			        "frame {:#x} has {} body identifiers, more than its {}", key.frame,
			        sequences.size(), impl.settings.maxBodies));

		const auto bodyCount = static_cast<std::uint32_t>(reader.ReadUnsigned(4));
		if (bodyCount == 0 || bodyCount > sequences.size())
			reader.Fail(
			    std::format(
			        "frame {:#x} has {} bodies for {} identifiers", key.frame, bodyCount,
			        sequences.size()));
		std::vector<bool> held(sequences.size());
		struct Made
		{
			entt::entity entity;
			const ShapeEntry *shape;
			bool asleep;
		};
		std::vector<Made> made;

		// In place of a shape the content no longer has, for a body the save alone still has: of a
		// thing made from content, which the game takes away once the world is loaded if the content
		// has dropped it (Sim::AuthoredThings::Reconcile), or of an entity gone since the last step.
		// The next step removes the body, or refuses it if the game has kept it.
		std::optional<ShapeEntry> gone;
		for (std::uint32_t bodyIndex = 0; bodyIndex < bodyCount; ++bodyIndex)
		{
			entt::entity entity = entt::null;
			reader.Read(entity);
			const auto index = static_cast<std::uint32_t>(reader.ReadUnsigned(4));
			Record record;
			reader.Read(record.body);
			reader.Read(record.placed);
			reader.Read(record.velocity);
			if (!VelocityHolds(record.velocity))
				reader.Fail(std::format("{} {}", Sim::Describe(entity), kBadVelocity));

			// A body made again has to be told it sleeps.
			bool asleep = false;
			reader.Read(asleep);
			if (index >= sequences.size() || held[index])
				reader.Fail(
				    std::format(
				        "{} has body index {}, which is not free", Sim::Describe(entity), index));
			const ShapeEntry *shape = nullptr;
			try
			{
				shape = impl.FindShape(record.body.shape);
			}
			catch (const std::runtime_error &unread)
			{
				reader.Fail(unread.what());
			}
			if (shape == nullptr && (!loaded.valid(entity) || loaded.all_of<Sim::Authored>(entity)))
			{
				if (!gone)
				{
					ShapeDefinition ball;
					ball.kind = ShapeKind::Sphere;
					gone.emplace(Detail::BuildShape("gone", ball), false, BoundingRadius(ball), ball);
				}
				shape = &*gone;
			}
			std::optional<std::string> problem =
			    Unmakeable(record.body, shape, key, impl.layerNumbers, impl.characters);
			if (!problem && asleep && record.body.kind == BodyKind::Character)
				problem = "is a character asleep, which a character never is";
			if (!problem)
				problem = Unplaceable(record.placed, world->frameOrigin, *shape);
			if (problem)
				reader.Fail(std::format("{} cannot be a body: it {}", Sim::Describe(entity), *problem));
			record.key = key;
			record.id = JPH::BodyID{index, sequences[index]};
			record.world = world.get();
			if (!pending->records.emplace(entity, std::move(record)).second)
				reader.Fail(std::format("{} is a body twice", Sim::Describe(entity)));
			held[index] = true;
			made.push_back({entity, shape, asleep});
		}
		world->RestoreIdentifiers(std::move(sequences), held, bodyCount);
		for (const Made &body : made)
		{
			const Record &record = pending->records.at(body.entity);
			impl.Make(*world, record.id, body.entity, record, *body.shape, body.asleep);
		}
		pending->worlds.emplace(std::move(key), std::move(world));
	}

	// What touches is two bodies of one world.
	const auto pairCount = static_cast<std::uint32_t>(reader.ReadUnsigned(4));
	for (std::uint32_t pairIndex = 0; pairIndex < pairCount; ++pairIndex)
	{
		Pair pair{entt::null, entt::null};
		bool sensor = false;
		reader.Read(pair.first);
		reader.Read(pair.second);
		reader.Read(sensor);
		const auto first = pending->records.find(pair.first);
		const auto second = pending->records.find(pair.second);
		if (!(pair.first < pair.second) || first == pending->records.end() ||
		    second == pending->records.end() || first->second.world != second->second.world ||
		    (!pending->touching.empty() && pair <= pending->touching.rbegin()->first))
			reader.Fail(
			    std::format(
			        "{} and {} cannot touch: they are not two bodies of one world, in order",
			        Sim::Describe(pair.first), Sim::Describe(pair.second)));
		pending->touching.emplace(pair, sensor);
	}
	reader.Read(pending->contacts);

	// Each joint is made as it was between the bodies just made, and its impulses put back.
	const auto jointCount =
	    impl.jointed ? static_cast<std::uint32_t>(reader.ReadUnsigned(4)) : std::uint32_t{0};
	for (std::uint32_t jointIndex = 0; jointIndex < jointCount; ++jointIndex)
	{
		entt::entity entity = entt::null;
		JointRecord joint;
		std::vector<float> impulses;
		reader.Read(entity);
		reader.Read(joint.joint);
		reader.Read(joint.drive);
		reader.Read(impulses);
		if (!pending->joints.empty() && entity <= pending->joints.rbegin()->first)
			reader.Fail(std::format("{} is a joint out of order", Sim::Describe(entity)));
		std::optional<std::string> problem = Detail::Unjoinable(joint.joint);
		if (!problem && !Detail::IsAim(joint.drive))
			problem = "is driven to a target that is not one";
		if (!problem)
		{
			const auto first = pending->records.find(joint.joint.first.body);
			const auto second = pending->records.find(joint.joint.second.body);
			const auto light = [](const Record &end)
			{ return end.body.kind == BodyKind::Dynamic && end.body.mass < kMinDynamicMass; };
			if (second == pending->records.end() ||
			    (joint.joint.first.body != entt::null &&
			     (first == pending->records.end() || first->second.world != second->second.world)))
				problem = "does not hold two bodies of one world";
			else if (light(second->second) || (first != pending->records.end() && light(first->second)))
				problem = std::format("holds a body lighter than {} kg", kMinDynamicMass);
		}
		if (!problem)
		{
			Impl::MakeJoint(entity, joint, pending->records);
			if (joint.constraint)
				problem = Detail::Impossible(impulses, joint.joint.kind);
			else if (!impulses.empty())
				problem = "carries impulses, and holds nothing";
		}
		if (problem)
			reader.Fail(std::format("{} cannot be a joint: it {}", Sim::Describe(entity), *problem));
		if (joint.constraint)
			Detail::Restore(*joint.constraint, impulses);
		pending->joints.emplace(entity, std::move(joint));
	}
	if (const auto *joints = loaded.storage<Joint>())
		for (const auto [entity, joint] : joints->each())
			if (const std::optional<std::string> problem = Detail::Unjoinable(joint))
				reader.Fail(
				    std::format("{} cannot be a joint: it {}", Sim::Describe(entity), *problem));
	if (const auto *drives = loaded.storage<JointDrive>())
		for (const auto [entity, drive] : drives->each())
			if (!Detail::IsAim(drive))
				reader.Fail(
				    std::format(
				        "{} is driven to {}, which is not a target", Sim::Describe(entity),
				        drive.target));

	// The characters' components are the registry's, which physics reads as it walks them. A state's
	// ground is what the step saw, as a body's record is, and may have gone since: physics reads none
	// of it, and the next step finds the ground again.
	if (const auto *characters = loaded.storage<Character>())
		for (const auto [entity, character] : characters->each())
			if (const std::optional<std::string> problem = Detail::Unwalkable(character))
				reader.Fail(std::format("{} {}", Sim::Describe(entity), *problem));
	if (const auto *controls = loaded.storage<CharacterControls>())
		for (const auto [entity, control] : controls->each())
			if (const std::optional<std::string> problem = Detail::Unwanted(control))
				reader.Fail(std::format("{} {}", Sim::Describe(entity), *problem));
	if (const auto *states = loaded.storage<CharacterState>())
		for (const auto [entity, state] : states->each())
		{
			if (!Math::IsFinite(state.groundNormal) || !Math::IsFinite(state.groundVelocity) ||
			    !Math::IsFinite(state.locomotion))
				reader.Fail(
				    std::format("{} stands on ground that is not finite", Sim::Describe(entity)));
		}

	m_pImpl->loading = pending;
	return pending;
}


void PhysicsWorld::Commit(std::any &prepared) noexcept
{
	Pending &pending = **std::any_cast<std::shared_ptr<Pending>>(&prepared);
	m_pImpl->loading.reset();
	m_pImpl->madeFrames = std::move(pending.made);
	++m_pImpl->framesRevision;
	m_pImpl->records = std::move(pending.records);
	if (m_pImpl->pieces)
	{
		m_pImpl->pieces->LeaveAll();
		for (const auto &[entity, record] : m_pImpl->records)
			m_pImpl->pieces->Join(record.body.shape);
	}

	// Before the worlds they are in, whose bodies the old ones hold.
	m_pImpl->joints = std::move(pending.joints);
	m_pImpl->broken.clear();
	m_pImpl->worlds = std::move(pending.worlds);
	m_pImpl->touching = std::move(pending.touching);
	m_pImpl->contacts = std::move(pending.contacts);
	m_pImpl->restingSteps = 0;
	m_pImpl->placedAt.reset();
	m_pImpl->KeepApart();
}


PhysicsWorld &ComposePhysicalWorld(Sim::SimWorld &world, const PhysicsSettings &settings)
{
	world.RegisterComponent<Sim::Transform>();
	world.RegisterComponent<Sim::InFrame>();
	PhysicsWorld &physics = PhysicsWorld::Attach(world, settings);
	world.RegisterComponent<Sim::ControlledBy>();
	return physics;
}
} // namespace Jettison::Physics
