#include "Joints.h"

#include <Jolt/Physics/Body/Body.h>
#include <Jolt/Physics/Constraints/DistanceConstraint.h>
#include <Jolt/Physics/Constraints/FixedConstraint.h>
#include <Jolt/Physics/Constraints/HingeConstraint.h>
#include <Jolt/Physics/Constraints/SliderConstraint.h>
#include <Jolt/Physics/PhysicsSystem.h>
#include <Jolt/Physics/StateRecorder.h>

#include <glm/geometric.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <format>
#include <initializer_list>
#include <numbers>
#include <span>
#include <utility>

#include <jettison/core/Assert.h>
#include <jettison/math/Vector.h>

#include "Convert.h"

namespace Jettison::Physics::Detail
{
namespace
{
// How far the square of a quaternion's or a direction's length may be from one.
constexpr float kUnitTolerance = 1.0e-3f;

// The impulses of each kind, as Jolt writes them: a fixed joint's turn and point; a hinge's motor,
// turn, point and limit; a slider's motor, point, turn and limit; and a distance joint's one, and then
// the way between its points.
constexpr std::array<std::size_t, 4> kImpulses{6, 7, 7, 4};

std::size_t ImpulseCount(JointKind kind)
{
	return kImpulses.at(static_cast<std::size_t>(kind));
}


// Jolt's state of one joint, one body or a system's own few numbers, in memory: a byte first, whether a
// joint is enabled or which parts of a system's follow, and then for both of those floats.
class State final : public JPH::StateRecorder
{
  public:
	static constexpr std::size_t kHeader = 1;

	void WriteBytes(const void *data, std::size_t count) override
	{
		JETTISON_VERIFY(m_size + count <= m_bytes.size());
		std::memcpy(m_bytes.data() + m_size, data, count);
		m_size += count;
	}


	void ReadBytes(void *data, std::size_t count) override
	{
		JETTISON_VERIFY(m_read + count <= m_size);
		std::memcpy(data, m_bytes.data() + m_read, count);
		m_read += count;
	}


	bool IsEOF() const override
	{
		return false;
	}


	bool IsFailed() const override
	{
		return false;
	}


	// A Jolt whose state is laid out another way stops here rather than being given it wrong.
	void Get(std::span<float> values) const
	{
		JETTISON_VERIFY(m_size >= kHeader + values.size_bytes());
		std::memcpy(values.data(), m_bytes.data() + kHeader, values.size_bytes());
	}


	void Set(std::span<const float> values)
	{
		JETTISON_VERIFY(m_size >= kHeader + values.size_bytes());
		std::memcpy(m_bytes.data() + kHeader, values.data(), values.size_bytes());
	}


  private:
	std::array<std::byte, 256> m_bytes{};
	std::size_t m_size{0};
	std::size_t m_read{0};
};


bool Within(float value, float most)
{
	return std::isfinite(value) && std::abs(value) <= most;
}


bool IsSpring(const JointSpring &spring)
{
	return spring.frequency >= 0.0f && spring.frequency <= kMaxSpringFrequency &&
	       spring.damping >= 0.0f && spring.damping <= kMaxSpringDamping;
}


bool IsEnd(const JointEnd &end)
{
	const float length = glm::dot(end.turn, end.turn);
	return Within(end.at.x, kMaxJointReach) && Within(end.at.y, kMaxJointReach) &&
	       Within(end.at.z, kMaxJointReach) && std::abs(length - 1.0f) <= kUnitTolerance;
}


bool AreLimits(const JointLimits &limits, JointKind kind)
{
	const float most = kind == JointKind::Hinge ? std::numbers::pi_v<float> : kMaxJointReach;
	if (!Within(limits.min, most) || !Within(limits.max, most) || !IsSpring(limits.spring))
		return false;
	if (kind == JointKind::Distance)
		return limits.min >= 0.0f && limits.min <= limits.max && limits.max > 0.0f;

	// Jolt asks for a fixed joint where there is no travel, unless it gives.
	return limits.min <= 0.0f && limits.max >= 0.0f &&
	       (limits.min < limits.max || limits.spring.frequency > 0.0f);
}


JPH::SpringSettings ToJolt(const JointSpring &spring)
{
	return {JPH::ESpringMode::FrequencyAndDamping, spring.frequency, spring.damping};
}


// Where the end is from its body's centre of mass, and its axes.
struct Held
{
	JPH::RVec3 point;
	JPH::Vec3 x;
	JPH::Vec3 y;
};


Held HeldAt(const JointEnd &end, const JPH::Body &body)
{
	const JPH::Quat turn =
	    JPH::Quat{end.turn.x, end.turn.y, end.turn.z, end.turn.w}.Normalized();
	return {
	    JPH::RVec3{Detail::ToJolt(end.at) - body.GetShape()->GetCenterOfMass()}, turn.RotateAxisX(),
	    turn.RotateAxisY()};
}


template <typename Constraint>
void DriveAs(Constraint &constraint, const JointDrive &drive)
{
	switch (drive.aim)
	{
		case JointAim::Off: constraint.SetMotorState(JPH::EMotorState::Off); break;
		case JointAim::Velocity: constraint.SetMotorState(JPH::EMotorState::Velocity); break;
		case JointAim::Position: constraint.SetMotorState(JPH::EMotorState::Position); break;
	}
}


JPH::Ref<JPH::TwoBodyConstraint> Made(
    JPH::TwoBodyConstraintSettings &settings, JPH::Body &first, JPH::Body &second,
    std::uint32_t priority)
{
	// On the stack, so no reference Jolt takes deletes it.
	settings.SetEmbedded();
	settings.mConstraintPriority = priority;
	return settings.Create(first, second);
}
} // namespace


std::optional<std::string> Unjoinable(const Joint &joint)
{
	if (joint.second.body == entt::null)
		return "has no second body: the world is the first end's";
	if (joint.first.body == joint.second.body)
		return "holds a body to itself";
	if (!IsEnd(joint.first) || !IsEnd(joint.second))
		return std::format(
		    "has an end that is past {} m from its body's origin, or is not turned by a rotation",
		    kMaxJointReach);
	if (joint.limits && (joint.kind == JointKind::Fixed || !AreLimits(*joint.limits, joint.kind)))
		return std::format(
		    "has limits of {} to {} by a spring of {} Hz and {}, which a joint of its kind cannot have",
		    joint.limits->min, joint.limits->max, joint.limits->spring.frequency,
		    joint.limits->spring.damping);
	if (!joint.limits && joint.kind == JointKind::Distance)
		return "is a distance joint with no limits";
	if (joint.motor && ((joint.kind != JointKind::Hinge && joint.kind != JointKind::Slider) ||
	                    !Within(joint.motor->maxLoad, kMaxJointLoad) || joint.motor->maxLoad < 0.0f ||
	                    !IsSpring(joint.motor->spring) || joint.motor->spring.frequency == 0.0f))
		return std::format(
		    "has a motor of {} by a spring of {} Hz and {}, which a joint of its kind cannot have",
		    joint.motor->maxLoad, joint.motor->spring.frequency, joint.motor->spring.damping);
	for (const std::optional<float> &load : {joint.breakForce, joint.breakTorque})
		if (load && !(*load > 0.0f && *load <= kMaxJointLoad))
			return std::format("breaks at a load of {}, which is not one", *load);
	return std::nullopt;
}


bool IsAim(const JointDrive &drive)
{
	return Within(drive.target, kMaxJointReach);
}


JPH::Ref<JPH::TwoBodyConstraint> MakeConstraint(
    const Joint &joint, JPH::Body &first, JPH::Body &second, std::uint32_t priority)
{
	const Held one = HeldAt(joint.first, first);
	const Held other = HeldAt(joint.second, second);
	switch (joint.kind)
	{
		case JointKind::Fixed:
		{
			JPH::FixedConstraintSettings settings;
			settings.mSpace = JPH::EConstraintSpace::LocalToBodyCOM;
			settings.mPoint1 = one.point;
			settings.mAxisX1 = one.x;
			settings.mAxisY1 = one.y;
			settings.mPoint2 = other.point;
			settings.mAxisX2 = other.x;
			settings.mAxisY2 = other.y;
			return Made(settings, first, second, priority);
		}
		case JointKind::Hinge:
		{
			JPH::HingeConstraintSettings settings;
			settings.mSpace = JPH::EConstraintSpace::LocalToBodyCOM;
			settings.mPoint1 = one.point;
			settings.mHingeAxis1 = one.x;
			settings.mNormalAxis1 = one.y;
			settings.mPoint2 = other.point;
			settings.mHingeAxis2 = other.x;
			settings.mNormalAxis2 = other.y;
			if (joint.limits)
			{
				settings.mLimitsMin = joint.limits->min;
				settings.mLimitsMax = joint.limits->max;
				settings.mLimitsSpringSettings = ToJolt(joint.limits->spring);
			}
			if (joint.motor)
			{
				settings.mMotorSettings.mSpringSettings = ToJolt(joint.motor->spring);
				settings.mMotorSettings.SetTorqueLimit(joint.motor->maxLoad);
			}
			return Made(settings, first, second, priority);
		}
		case JointKind::Slider:
		{
			JPH::SliderConstraintSettings settings;
			settings.mSpace = JPH::EConstraintSpace::LocalToBodyCOM;
			settings.mPoint1 = one.point;
			settings.mSliderAxis1 = one.x;
			settings.mNormalAxis1 = one.y;
			settings.mPoint2 = other.point;
			settings.mSliderAxis2 = other.x;
			settings.mNormalAxis2 = other.y;
			if (joint.limits)
			{
				settings.mLimitsMin = joint.limits->min;
				settings.mLimitsMax = joint.limits->max;
				settings.mLimitsSpringSettings = ToJolt(joint.limits->spring);
			}
			if (joint.motor)
			{
				settings.mMotorSettings.mSpringSettings = ToJolt(joint.motor->spring);
				settings.mMotorSettings.SetForceLimit(joint.motor->maxLoad);
			}
			return Made(settings, first, second, priority);
		}
		case JointKind::Distance: break;
	}
	JPH::DistanceConstraintSettings settings;
	settings.mSpace = JPH::EConstraintSpace::LocalToBodyCOM;
	settings.mPoint1 = one.point;
	settings.mPoint2 = other.point;
	settings.mMinDistance = joint.limits->min;
	settings.mMaxDistance = joint.limits->max;
	settings.mLimitsSpringSettings = ToJolt(joint.limits->spring);
	JPH::Ref<JPH::TwoBodyConstraint> made = Made(settings, first, second, priority);

	// Jolt holds points at their least distance apart along the way they last were, so two that meet at
	// none would stick there.
	if (joint.limits->min == 0.0f)
		static_cast<JPH::DistanceConstraint &>(*made).SetDistance(-1.0f, joint.limits->max);
	return made;
}


void Drive(JPH::TwoBodyConstraint &constraint, const Joint &joint, const JointDrive &drive)
{
	if (!joint.motor)
		return;
	if (joint.kind == JointKind::Hinge)
	{
		auto &hinge = static_cast<JPH::HingeConstraint &>(constraint);
		DriveAs(hinge, drive);
		hinge.SetTargetAngularVelocity(drive.target);
		hinge.SetTargetAngle(drive.target);
	}
	else
	{
		auto &slider = static_cast<JPH::SliderConstraint &>(constraint);
		DriveAs(slider, drive);
		slider.SetTargetVelocity(drive.target);
		slider.SetTargetPosition(drive.target);
	}
}


std::vector<float> ImpulsesOf(const JPH::TwoBodyConstraint &constraint, JointKind kind)
{
	State state;
	constraint.SaveState(state);
	std::vector<float> impulses(ImpulseCount(kind));
	state.Get(impulses);
	return impulses;
}


std::optional<std::string> Impossible(const std::vector<float> &impulses, JointKind kind)
{
	if (impulses.size() != ImpulseCount(kind))
		return std::format("carries {} impulses, not {}", impulses.size(), ImpulseCount(kind));
	if (!std::ranges::all_of(impulses, [](float impulse) { return Within(impulse, kMaxJointLoad); }))
		return "carries an impulse no step gives";
	if (kind == JointKind::Distance)
	{
		const glm::vec3 way{impulses[1], impulses[2], impulses[3]};
		if (!(std::abs(glm::dot(way, way) - 1.0f) <= kUnitTolerance))
			return "is held along no direction";
	}
	return std::nullopt;
}


void Restore(JPH::TwoBodyConstraint &constraint, const std::vector<float> &impulses)
{
	State state;
	constraint.SaveState(state);
	state.Set(impulses);
	constraint.RestoreState(state);
}


JointLoad LoadOf(const std::vector<float> &impulses, JointKind kind, float step)
{
	const auto length = [&](std::initializer_list<float> parts)
	{
		double square = 0.0;
		for (const float part : parts)
			square += double{part} * double{part};
		return static_cast<float>(std::sqrt(square) / double{step});
	};
	const std::vector<float> &by = impulses;
	switch (kind)
	{
		case JointKind::Fixed: return {length({by[3], by[4], by[5]}), length({by[0], by[1], by[2]})};
		case JointKind::Hinge:
			return {length({by[3], by[4], by[5]}), length({by[1], by[2], by[0] + by[6]})};
		case JointKind::Slider:
			return {length({by[1], by[2], by[0] + by[6]}), length({by[3], by[4], by[5]})};
		case JointKind::Distance: break;
	}
	return {length({by[0]}), 0.0f};
}


void PrimeStep(JPH::PhysicsSystem &system, float step)
{
	State state;
	system.SaveState(state, JPH::EStateRecorderState::Global);
	state.Set({&step, 1});
	system.RestoreState(state);
}


void Settle(JPH::PhysicsSystem &system, JPH::Body &body, JPH::RVec3Arg at, JPH::QuatArg turn)
{
	if (body.GetRotation() == turn &&
	    body.GetCenterOfMassPosition() == at + turn * body.GetShape()->GetCenterOfMass())
		return;
	body.SetPositionAndRotationInternal(at, turn, false);

	// Jolt tells its broad phase of the body's new bounds as it restores a body, and leaves alone how
	// long it has been still, which placing it by its interface starts again.
	State state;
	system.SaveBodyState(body, state);
	system.RestoreBodyState(body, state);
}


bool Apart::CanCollide(const JPH::CollisionGroup &one, const JPH::CollisionGroup &other) const
{
	if (one.GetGroupID() != JPH::CollisionGroup::cInvalidGroup &&
	    one.GetGroupID() == other.GetGroupID())
		return false;
	const std::pair<JPH::CollisionGroup::SubGroupID, JPH::CollisionGroup::SubGroupID> pair =
	    std::minmax(one.GetSubGroupID(), other.GetSubGroupID());
	return !std::ranges::binary_search(m_pairs, pair);
}


void Apart::Keep(std::vector<std::pair<entt::entity, entt::entity>> pairs)
{
	m_pairs.clear();
	for (const auto &[one, other] : pairs)
		m_pairs.emplace_back(std::minmax(entt::to_integral(one), entt::to_integral(other)));
	std::ranges::sort(m_pairs);
}
} // namespace Jettison::Physics::Detail
