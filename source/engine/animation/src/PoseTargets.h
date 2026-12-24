#pragma once

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include <array>
#include <cstddef>
#include <optional>
#include <span>
#include <vector>

#include <jettison/animation/Components.h>
#include <jettison/animation/ControlFile.h>
#include <jettison/animation/Rig.h>

// The solve of a pose's targets (docs/animation.md, "Feet, hands and gaze"), in the model's space, over
// a rig's local pose. A node's scale is taken as even: its parts of a limb keep their lengths however
// it turns.
namespace Jettison::Animation
{
// A node in the model's space.
struct NodePlace
{
	glm::vec3 position{0.0f};
	glm::quat rotation{1.0f, 0.0f, 0.0f, 0.0f};
	float scale{1.0f};
};

// Where the node is, its ancestors' transforms applied to its own.
NodePlace PlaceNode(std::span<const RigNode> nodes, std::size_t node);

// Turned from facing +Z, with +Y up: angles are to the left, about +Y, and then up, in radians.
glm::quat FacingTurn(const glm::vec2 &angles);

// The angles of a direction, of any length but none, as FacingTurn's.
glm::vec2 FacingAngles(const glm::vec3 &direction);

// The nodes of a limb's joints (ControlLimb::joints).
using LimbNodes = std::array<std::size_t, 3>;

// Where a limb's end is to be, in the model's space, and how much of the way it goes.
struct LimbGoal
{
	glm::vec3 position{0.0f};
	glm::quat rotation{1.0f, 0.0f, 0.0f, 0.0f};
	float weight{1.0f};
};

// The limb turned and bent so that its end is at the goal, the end turned as the goal has it: to the
// bit where it was at no weight, and between, its three joints that much of the way round. Within the
// limb's flex and swing: a goal past its reach, or nearer than it folds, is pointed at from as near as
// it comes, and one at its root is reached for the way the end was. It bends the way it was bent, and
// where it was all but straight, the way of its bend. Its bones do not stretch; a limb with a bone of
// no length is left as it was.
void SolveLimb(
    const Rig &rig, const ControlLimb &limb, const LimbNodes &joints, const LimbGoal &goal,
    std::vector<RigNode> &nodes);

// An eye's turn from looking straight out of the head, as FacingTurn's angles, and how much of it is
// taken over the pose's own.
struct EyeTurn
{
	std::size_t node{};
	glm::vec2 angles{0.0f};
	float weight{};
};

// The eye's node turned.
void TurnEye(const Rig &rig, const EyeTurn &turn, std::vector<RigNode> &nodes);

// The pose with its targets reached (PoseTargetsComponent): the feet on the ground, with the body
// lowered or raised between them, each limb to its target, and the look's joints turned; returns its
// eyes' turns, for their nodes (TurnEye) or their controls (BoundControlRig::gazes). A joint the rig
// lacks, or a limb whose joints are not each under the one before, moves nothing.
std::vector<EyeTurn> ReachTargets(
    const Rig &rig, const ControlFile &file, PoseTargetsComponent &targets, float frameTime,
    std::vector<RigNode> &nodes);
} // namespace Jettison::Animation
