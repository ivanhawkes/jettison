#pragma once

#include <Jolt/Jolt.h>
// Jolt.h has to come first.
#include <Jolt/Core/Reference.h>
#include <Jolt/Physics/Collision/CollisionGroup.h>
#include <Jolt/Physics/Collision/GroupFilter.h>
#include <Jolt/Physics/Constraints/TwoBodyConstraint.h>
#include <Jolt/Physics/PhysicsSystem.h>

#include <entt/entt.hpp>

#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include <jettison/physics/Joint.h>

namespace Jettison::Physics::Detail
{
// Why the joint cannot be one, or nothing: what Jolt asserts on, or could not solve.
std::optional<std::string> Unjoinable(const Joint &joint);

// Whether the motor can be asked for it.
bool IsAim(const JointDrive &drive);

// The joint as Jolt has it between the two bodies, the first Body::sFixedToWorld for the world, the
// joint a possible one (Unjoinable). It depends on its definition and the bodies' shapes alone, not on
// where they are, so one a load makes is the one saved. The priority, which no two have the same, is
// its place in the order Jolt solves them in, and no order they were made in is.
JPH::Ref<JPH::TwoBodyConstraint> MakeConstraint(
    const Joint &joint, JPH::Body &first, JPH::Body &second, std::uint32_t priority);

void Drive(JPH::TwoBodyConstraint &constraint, const Joint &joint, const JointDrive &drive);

// What Jolt keeps of a joint from one step to the next: the impulses its last solving ended at, from
// which the next starts, in newton seconds and newton metre seconds, and for a distance joint, last,
// the way between its points. Saved, since a step's result depends on them.
std::vector<float> ImpulsesOf(const JPH::TwoBodyConstraint &constraint, JointKind kind);

// Why no step could have left a joint of the kind with the impulses, or nothing.
std::optional<std::string> Impossible(const std::vector<float> &impulses, JointKind kind);

// The impulses, possible ones, put back in a joint just made. Nothing of a save but these numbers
// reaches Jolt, which reads its own state unchecked.
void Restore(JPH::TwoBodyConstraint &constraint, const std::vector<float> &impulses);

// In newtons and newton metres, from the impulses of a step that long.
struct JointLoad
{
	float force{0.0f};
	float torque{0.0f};
};

JointLoad LoadOf(const std::vector<float> &impulses, JointKind kind, float step);

// Tells Jolt the last step was as long as the next, as it would know but for a load: it scales the
// impulses it starts from by the two, and takes none from a world that has not stepped.
void PrimeStep(JPH::PhysicsSystem &system, float step);

// Puts the body where it is but for rounding, as one is made there, with nothing else about it changed.
void Settle(JPH::PhysicsSystem &system, JPH::Body &body, JPH::RVec3Arg at, JPH::QuatArg turn);

// Which bodies never meet: those of one group (Body::group), and those a joint keeps apart, by their
// entities, which are their subgroups. Asked on Jolt's threads as it steps, and changed only between.
class Apart final : public JPH::GroupFilter
{
  public:
	bool CanCollide(const JPH::CollisionGroup &one, const JPH::CollisionGroup &other) const override;

	void Keep(std::vector<std::pair<entt::entity, entt::entity>> pairs);

  private:
	// Each the lower first, in order.
	std::vector<std::pair<JPH::CollisionGroup::SubGroupID, JPH::CollisionGroup::SubGroupID>> m_pairs;
};
} // namespace Jettison::Physics::Detail
