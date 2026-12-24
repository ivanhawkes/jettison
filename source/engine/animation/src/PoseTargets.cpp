#include "PoseTargets.h"

#include <glm/gtc/constants.hpp>
#include <glm/gtx/quaternion.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <string>
#include <string_view>

#include <jettison/core/Assert.h>

namespace Jettison::Animation
{
namespace
{
constexpr glm::vec3 kUp{0.0f, 1.0f, 0.0f};
constexpr glm::quat kNoTurn{1.0f, 0.0f, 0.0f, 0.0f};

// Below this length, in metres, or as a part of one, a direction is none: a tenth of a millimetre, past
// what a float rounds a limb's joints by.
constexpr float kNoLength = 1.0e-4f;

// The bend, as a share of the limb's length, under which it is all but straight, and its own way of
// bending gives over evenly to the limb's: at a hundredth, a leg's knee is a centimetre off its line.
constexpr float kStraightShare = 0.01f;

// How fast a foot eases to other ground, and the body between its feet, as shares a second: a foot has
// all but a hundredth of the way done in a quarter of a second, before it bears, and the body half as
// fast, so a flight of steps lifts it evenly.
constexpr float kFootEase = 20.0f;
constexpr float kBodyEase = 10.0f;

// The share of what is left of its turn the look takes in a second, under its speed: it slows as it
// arrives.
constexpr float kLookEase = 12.0f;

// The most the body moves for its feet, as a share of a leg's length: a crouch, not a squat.
constexpr float kMostBodyMove = 0.4f;

// A change of the model's elevation past this in a frame, in metres, is a move elsewhere, not a step.
constexpr float kMostStep = 1.0f;


// The most ancestors followed is the nodes' count, so a hierarchy with a cycle, refused when its meshes
// are posed (Rig::MeshPoses), ends here.
template <typename Visit>
void ForEachAncestor(std::span<const RigNode> nodes, std::size_t node, Visit &&visit)
{
	int at = nodes[node].parent;
	for (std::size_t steps = 0; at >= 0 && steps < nodes.size(); ++steps)
	{
		const auto index = static_cast<std::size_t>(at);
		visit(index);
		at = nodes[index].parent;
	}
}


bool IsUnder(std::span<const RigNode> nodes, std::size_t node, std::size_t ancestor)
{
	bool under = false;
	ForEachAncestor(nodes, node, [&](std::size_t index) { under = under || index == ancestor; });
	return under;
}


NodePlace PlaceParent(std::span<const RigNode> nodes, std::size_t node)
{
	const int parent = nodes[node].parent;
	return parent < 0 ? NodePlace{} : PlaceNode(nodes, static_cast<std::size_t>(parent));
}


// How far the node's parent is turned from rest, in the model's space.
glm::quat ParentTurn(const Rig &rig, std::span<const RigNode> nodes, std::size_t node)
{
	return PlaceParent(nodes, node).rotation * glm::conjugate(PlaceParent(rig.nodes, node).rotation);
}


// The node turned, in its parent's space, so that it is so in the model's.
void SetRotation(std::vector<RigNode> &nodes, std::size_t node, const glm::quat &rotation)
{
	nodes[node].rotation = glm::normalize(glm::conjugate(PlaceParent(nodes, node).rotation) * rotation);
}


glm::vec3 Across(const glm::vec3 &vector, const glm::vec3 &axis)
{
	return vector - (glm::dot(vector, axis) * axis);
}


// A direction at a right angle to the axis: the vector's part across it, or any.
glm::vec3 DirectionAcross(const glm::vec3 &vector, const glm::vec3 &axis)
{
	const glm::vec3 across = Across(vector, axis);
	if (const float length = glm::length(across); length > kNoLength)
		return across / length;
	return glm::normalize(Across(std::abs(axis.y) < std::abs(axis.x) ? kUp : glm::vec3{1, 0, 0}, axis));
}


// The turn that takes a bone and the hinge it bends about to another.
glm::quat BoneTurn(
    const glm::vec3 &bone, const glm::vec3 &hinge, const glm::vec3 &toBone, const glm::vec3 &toHinge)
{
	const auto axes = [](const glm::vec3 &along, const glm::vec3 &about)
	{
		const glm::vec3 across = DirectionAcross(about, along);
		return glm::mat3{along, across, glm::cross(along, across)};
	};
	return glm::quat_cast(axes(toBone, toHinge) * glm::transpose(axes(bone, hinge)));
}


// The distance from a limb's root to its end, of bones of those lengths bent by so much from straight.
float ReachAt(float upper, float lower, float flex)
{
	return std::sqrt(
	    std::max((upper * upper) + (lower * lower) + (2.0f * upper * lower * std::cos(flex)), 0.0f));
}


// The value moved evenly towards another, from 0 to 1 in fade seconds.
float FadeTo(float value, float to, float fade, float frameTime)
{
	if (!(fade > 0.0f))
		return to;
	const float step = frameTime / fade;
	return value + std::clamp(to - value, -step, step);
}


// The share of a gap closed over the frame at a rate, the same over one frame or many.
float EaseShare(float rate, float frameTime)
{
	return 1.0f - std::exp(-rate * frameTime);
}


std::optional<std::size_t> FindNode(const Rig &rig, std::string_view name)
{
	const auto found = std::ranges::find(rig.nodeNames, name);
	if (found == rig.nodeNames.end())
		return std::nullopt;
	return static_cast<std::size_t>(found - rig.nodeNames.begin());
}


// shortcut: found by name each frame, some ten names among a rig's nodes; keep them by the rig's and
// the file's revisions if a profile shows it.
std::optional<LimbNodes> FindLimb(const Rig &rig, const ControlLimb &limb)
{
	LimbNodes nodes{};
	for (std::size_t joint = 0; joint < nodes.size(); ++joint)
	{
		const std::optional<std::size_t> found = FindNode(rig, limb.joints[joint]);
		if (!found || (joint > 0 && !IsUnder(rig.nodes, *found, nodes[joint - 1])))
			return std::nullopt;
		nodes[joint] = *found;
	}
	return nodes;
}


// The ground under a foot's sole: the normal, no more than its tilt from level, that it is stood on,
// and the height of the ground's plane under the foot's joint, no cell the sole is over reaching
// through it; nothing where there is no ground.
struct Footing
{
	float height{0.0f};
	glm::vec3 normal{kUp};
};

// The cells under a sole, from the lowest column and row to one past the highest.
struct Cells
{
	glm::uvec2 from{0};
	glm::uvec2 to{0};
};


Cells CellsUnder(
    const ControlSole &sole, const Math::GroundGrid &grid, const glm::vec3 &joint,
    const glm::quat &turn)
{
	glm::vec2 low{std::numeric_limits<float>::max()};
	glm::vec2 high{std::numeric_limits<float>::lowest()};
	for (const float side : {-sole.width * 0.5f, sole.width * 0.5f})
		for (const float along : {-sole.heel, sole.toe})
		{
			const glm::vec3 corner = joint + turn * glm::vec3{side, 0.0f, along};
			low = glm::min(low, {corner.x, corner.z});
			high = glm::max(high, {corner.x, corner.z});
		}
	const glm::vec2 count{grid.columns, grid.rows};
	const auto cell = [&](const glm::vec2 &place)
	{ return glm::clamp((place / grid.spacing) + (count * 0.5f), glm::vec2{0.0f}, count); };
	return {glm::uvec2{glm::floor(cell(low))}, glm::uvec2{glm::ceil(cell(high))}};
}


// The foot's joint and its turn from rest are in the grid's axes. normal is eased from the one it was
// stood on by share, so its height is that of the plane it is stood on this frame.
std::optional<Footing> FindFooting(
    const ControlSole &sole, const Math::GroundGrid &grid, const glm::vec3 &joint,
    const glm::quat &turn, const glm::vec3 &from, float share)
{
	const Cells cells = CellsUnder(sole, grid, joint, turn);
	const auto each = [&](const auto &visit)
	{
		for (std::uint32_t row = cells.from.y; row < cells.to.y; ++row)
			for (std::uint32_t column = cells.from.x; column < cells.to.x; ++column)
				if (const Math::GroundCell &cell = grid.At(column, row); cell.normal != glm::vec3{0.0f})
					visit(
					    cell,
					    glm::vec2{grid.Centre(column, grid.columns), grid.Centre(row, grid.rows)});
	};
	glm::vec3 sum{0.0f};
	each([&](const Math::GroundCell &cell, const glm::vec2 &) { sum += cell.normal; });
	if (sum == glm::vec3{0.0f})
		return std::nullopt;

	const glm::vec3 side = Across(sum, kUp);
	const float tilt = std::min(std::atan2(glm::length(side), sum.y), sole.tilt);
	const glm::vec3 level = glm::length(side) > 0.0f ? glm::normalize(side) : glm::vec3{0.0f};
	Footing footing;
	footing.normal =
	    glm::normalize(glm::mix(from, (std::cos(tilt) * kUp) + (std::sin(tilt) * level), share));

	// The plane's fall away from the joint is taken at each cell's lowest corner, where the cell's
	// highest ground may be.
	const glm::vec2 slope{-footing.normal.x / footing.normal.y, -footing.normal.z / footing.normal.y};
	const float corner = (std::abs(slope.x) + std::abs(slope.y)) * grid.spacing * 0.5f;
	footing.height = std::numeric_limits<float>::lowest();
	each(
	    [&](const Math::GroundCell &cell, const glm::vec2 &centre)
	    {
		    const float fall = glm::dot(slope, centre - glm::vec2{joint.x, joint.z}) - corner;
		    footing.height = std::max(footing.height, cell.height - fall);
	    });
	return footing;
}


// The target faded in towards what is asked, or out from where it was for none.
template <typename Target>
void Hold(const Target *pAsked, float fade, float frameTime, Target &target, float &held)
{
	if (pAsked != nullptr)
		target = *pAsked;
	held = FadeTo(held, pAsked != nullptr ? pAsked->weight : 0.0f, fade, frameTime);
}


// The feet's goals on the ground, by the file's limbs, and the body moved between them; a goal of no
// weight for what is no foot, or stands on nothing.
std::vector<LimbGoal> StandFeet(
    const Rig &rig, const ControlFile &file, std::span<const std::optional<LimbNodes>> limbs,
    PoseTargetsComponent &targets, float frameTime, std::vector<RigNode> &nodes)
{
	std::vector<LimbGoal> goals(limbs.size(), LimbGoal{.weight = 0.0f});
	const GroundTarget *pGround =
	    targets.ground && !targets.ground->grid.cells.empty() ? &*targets.ground : nullptr;

	// What the model was raised by since the last frame is taken out of what its feet and its body
	// were, so they are eased from where they stood.
	float raised =
	    pGround != nullptr && targets.elevation ? pGround->elevation - *targets.elevation : 0.0f;
	if (!(std::abs(raised) < kMostStep))
		raised = 0.0f;
	targets.elevation = pGround != nullptr ? std::optional{pGround->elevation} : std::nullopt;

	std::optional<std::size_t> body;
	float bodyRise = 0.0f;
	float mostMove = 0.0f;
	bool stands = false;
	for (std::size_t index = 0; index < limbs.size(); ++index)
	{
		const ControlLimb &limb = file.limbs[index];
		if (!limbs[index] || !limb.sole)
			continue;
		const auto [upper, middle, end] = *limbs[index];
		LimbState &state = targets.limbStates[index];
		const NodePlace foot = PlaceNode(nodes, end);
		const NodePlace rest = PlaceNode(rig.nodes, end);
		const float lift = std::max(foot.position.y - rest.position.y, 0.0f);
		std::optional<Footing> footing;
		if (pGround != nullptr)
		{
			const glm::quat toModel = glm::quat_cast(glm::mat3{pGround->transform});
			const glm::mat4 toGrid = glm::inverse(pGround->transform);
			const glm::vec3 joint{toGrid * glm::vec4{foot.position, 1.0f}};
			footing = FindFooting(
			    *limb.sole, pGround->grid, joint,
			    glm::conjugate(toModel) * foot.rotation * glm::conjugate(rest.rotation),
			    glm::conjugate(toModel) * (state.grounded > 0.0f ? state.normal : kUp),
			    state.grounded > 0.0f ? EaseShare(kFootEase, frameTime) : 1.0f);
			if (footing)
			{
				const glm::vec4 under{joint.x, footing->height, joint.z, 1.0f};
				const float height = (pGround->transform * under).y;

				// Eased while the foot is in the air, by what its lift gives, and never into the
				// ground.
				const float was = state.rise - raised;
				state.rise =
				    state.grounded > 0.0f
				        ? std::max(
				              glm::mix(was, height, EaseShare(kFootEase, frameTime)), height - lift)
				        : height;
				state.normal = toModel * footing->normal;
			}
		}
		state.grounded = FadeTo(state.grounded, footing ? 1.0f : 0.0f, limb.fade, frameTime);

		// The joint is over the sole by its height at rest, square to the ground the foot is tilted to.
		const float over = rest.position.y / std::max(state.normal.y, kNoLength);
		goals[index] = {
		    {foot.position.x, state.rise + lift + over, foot.position.z},
		    glm::rotation(kUp, state.normal) * foot.rotation,
		    state.grounded};

		// The body the leg is on goes down, or up, with its lowest foot.
		if (const int parent = nodes[upper].parent; parent >= 0)
		{
			body = static_cast<std::size_t>(parent);
			const float reach =
			    glm::distance(PlaceNode(nodes, upper).position, PlaceNode(nodes, middle).position) +
			    glm::distance(PlaceNode(nodes, middle).position, foot.position);
			mostMove = std::max(mostMove, reach * kMostBodyMove);
			if (footing)
			{
				bodyRise = stands ? std::min(bodyRise, state.rise) : state.rise;
				stands = true;
			}
		}
	}
	if (!body)
		return goals;
	targets.bodyRise = std::clamp(
	    glm::mix(targets.bodyRise - raised, bodyRise, EaseShare(kBodyEase, frameTime)), -mostMove,
	    mostMove);
	if (!stands && std::abs(targets.bodyRise) < kNoLength)
		targets.bodyRise = 0.0f;
	const NodePlace parent = PlaceParent(nodes, *body);
	nodes[*body].translation +=
	    glm::conjugate(parent.rotation) * (targets.bodyRise * kUp) / parent.scale;
	return goals;
}


// The look's joints turned towards its target, and its eyes' turns.
std::vector<EyeTurn> Look(
    const Rig &rig, const ControlLook &look, LookState &state, float frameTime, bool fresh,
    std::vector<RigNode> &nodes)
{
	std::vector<std::size_t> joints;
	for (const std::string &name : look.joints)
		if (const std::optional<std::size_t> joint = FindNode(rig, name))
			joints.push_back(*joint);
	const glm::vec3 &target = state.target.position;
	if (!joints.empty())
	{
		// Measured from the way the body faces, and turned over the pose, so what a clip has the head
		// do is kept, and the eyes make up for it. Each joint takes an even share about the one axis.
		std::vector<glm::quat> posed;
		posed.reserve(joints.size());
		for (const std::size_t joint : joints)
			posed.push_back(nodes[joint].rotation);
		const glm::quat body = ParentTurn(rig, nodes, joints.front());
		const auto turnJoints = [&]
		{
			const glm::quat whole = body * FacingTurn(state.aim * state.held) * glm::conjugate(body);
			const glm::quat share =
			    glm::slerp(kNoTurn, whole, 1.0f / static_cast<float>(joints.size()));
			for (std::size_t index = 0; index < joints.size(); ++index)
				nodes[joints[index]].rotation = posed[index];
			for (const std::size_t joint : joints)
				SetRotation(nodes, joint, share * PlaceNode(nodes, joint).rotation);
		};

		// From where the last joint is as already turned, since the ones before it carry it.
		turnJoints();
		const glm::vec3 from = PlaceNode(nodes, joints.back()).position;
		if (const glm::vec3 to = glm::conjugate(body) * (target - from); glm::length(to) > kNoLength)
		{
			const glm::vec2 way = glm::clamp(FacingAngles(to), -look.turn, look.turn) - state.aim;
			const float left = glm::length(way);
			const float step =
			    fresh ? left : std::min(left * EaseShare(kLookEase, frameTime), look.speed * frameTime);
			if (left > 0.0f)
				state.aim += way * (step / left);
		}
		turnJoints();
	}

	std::vector<EyeTurn> turns;
	for (const std::string &name : look.eyes)
		if (const std::optional<std::size_t> eye = FindNode(rig, name))
		{
			const glm::vec3 to = glm::conjugate(ParentTurn(rig, nodes, *eye)) *
			                     (target - PlaceNode(nodes, *eye).position);
			turns.push_back(
			    {*eye,
			     glm::length(to) > kNoLength ? glm::clamp(FacingAngles(to), -look.eyeTurn, look.eyeTurn)
			                                 : glm::vec2{0.0f},
			     state.held});
		}
	return turns;
}
} // namespace


NodePlace PlaceNode(std::span<const RigNode> nodes, std::size_t node)
{
	const RigNode &own = nodes[node];
	NodePlace place{own.translation, own.rotation, own.scale.x};
	ForEachAncestor(
	    nodes, node,
	    [&](std::size_t index)
	    {
		    const RigNode &parent = nodes[index];
		    place.position = parent.translation + (parent.rotation * (parent.scale * place.position));
		    place.rotation = parent.rotation * place.rotation;
		    place.scale *= parent.scale.x;
	    });
	return place;
}


glm::quat FacingTurn(const glm::vec2 &angles)
{
	return glm::angleAxis(angles.x, kUp) * glm::angleAxis(-angles.y, glm::vec3{1.0f, 0.0f, 0.0f});
}


glm::vec2 FacingAngles(const glm::vec3 &direction)
{
	return {
	    std::atan2(direction.x, direction.z),
	    std::atan2(direction.y, glm::length(glm::vec2{direction.x, direction.z}))};
}


void SolveLimb(
    const Rig &rig, const ControlLimb &limb, const LimbNodes &joints, const LimbGoal &goal,
    std::vector<RigNode> &nodes)
{
	if (!(goal.weight > 0.0f))
		return;
	const auto [upper, middle, end] = joints;
	const NodePlace root = PlaceNode(nodes, upper);
	const NodePlace hinge = PlaceNode(nodes, middle);
	const NodePlace tip = PlaceNode(nodes, end);
	const float upperLength = glm::distance(root.position, hinge.position);
	const float lowerLength = glm::distance(hinge.position, tip.position);
	if (upperLength < kNoLength || lowerLength < kNoLength)
		return;
	const glm::vec3 upperBone = (hinge.position - root.position) / upperLength;
	const glm::vec3 lowerBone = (tip.position - hinge.position) / lowerLength;

	// The line from its root to its end, and the way it bends from it.
	const glm::quat body = ParentTurn(rig, nodes, upper);
	const glm::vec3 across = tip.position - root.position;
	const float apart = glm::length(across);
	const glm::vec3 line = apart > kNoLength ? across / apart : upperBone;
	glm::vec3 bend = Across(upperLength * upperBone, line);
	const float straight = kStraightShare * (upperLength + lowerLength);
	bend += std::max(straight - glm::length(bend), 0.0f) * Across(body * limb.bend, line);
	bend = DirectionAcross(bend, line);
	const glm::vec3 axis = glm::cross(line, bend);

	// The way to the goal, no further round from rest than its swing.
	const glm::vec3 to = goal.position - root.position;
	const float distance = glm::length(to);
	glm::vec3 way = distance > kNoLength ? to / distance : line;
	const glm::vec3 atRest = PlaceNode(rig.nodes, end).position - PlaceNode(rig.nodes, upper).position;
	if (const float length = glm::length(atRest); length > kNoLength)
	{
		const glm::vec3 rest = body * (atRest / length);
		if (std::acos(std::clamp(glm::dot(rest, way), -1.0f, 1.0f)) > limb.swing)
		{
			const glm::vec3 about = glm::cross(rest, way);
			way = glm::angleAxis(
			          limb.swing, glm::length(about) > kNoLength ? glm::normalize(about)
			                                                     : DirectionAcross(axis, rest)) *
			      rest;
		}
	}
	const glm::quat turned = glm::dot(line, way) > kNoLength - 1.0f
	                             ? glm::rotation(line, way)
	                             : glm::angleAxis(glm::pi<float>(), axis);
	const glm::vec3 toBend = DirectionAcross(turned * bend, way);
	const glm::vec3 toAxis = glm::cross(way, toBend);

	// How far it reaches, within its flex, and its joints there, by the triangle its bones make.
	const float reach = std::max(
	    std::clamp(
	        distance, ReachAt(upperLength, lowerLength, limb.flex.y),
	        ReachAt(upperLength, lowerLength, limb.flex.x)),
	    kNoLength);
	const float along = std::clamp(
	    ((upperLength * upperLength) + (reach * reach) - (lowerLength * lowerLength)) /
	        (2.0f * upperLength * reach),
	    -1.0f, 1.0f);
	const glm::vec3 toUpper = (along * way) + (std::sqrt(1.0f - (along * along)) * toBend);
	const glm::vec3 toLower = glm::normalize((reach * way) - (upperLength * toUpper));

	const std::array<glm::quat, 3> posed{
	    nodes[upper].rotation, nodes[middle].rotation, nodes[end].rotation};
	SetRotation(nodes, upper, BoneTurn(upperBone, axis, toUpper, toAxis) * root.rotation);
	SetRotation(nodes, middle, BoneTurn(lowerBone, axis, toLower, toAxis) * hinge.rotation);
	SetRotation(nodes, end, goal.rotation);
	if (goal.weight < 1.0f)
		for (std::size_t joint = 0; joint < joints.size(); ++joint)
			nodes[joints[joint]].rotation =
			    glm::slerp(posed[joint], nodes[joints[joint]].rotation, goal.weight);
}


void TurnEye(const Rig &rig, const EyeTurn &turn, std::vector<RigNode> &nodes)
{
	if (!(turn.weight > 0.0f))
		return;
	const glm::quat posed = nodes[turn.node].rotation;
	SetRotation(
	    nodes, turn.node,
	    ParentTurn(rig, nodes, turn.node) * FacingTurn(turn.angles) *
	        PlaceNode(rig.nodes, turn.node).rotation);
	if (turn.weight < 1.0f)
		nodes[turn.node].rotation = glm::slerp(posed, nodes[turn.node].rotation, turn.weight);
}


std::vector<EyeTurn> ReachTargets(
    const Rig &rig, const ControlFile &file, PoseTargetsComponent &targets, float frameTime,
    std::vector<RigNode> &nodes)
{
	// Another file, or the first: every target is held anew.
	if (targets.limbStates.size() != file.limbs.size())
	{
		targets.limbStates.assign(file.limbs.size(), {});
		targets.bodyRise = 0.0f;
	}
	std::vector<std::optional<LimbNodes>> limbs;
	limbs.reserve(file.limbs.size());
	for (const ControlLimb &limb : file.limbs)
		limbs.push_back(FindLimb(rig, limb));
	const std::vector<LimbGoal> ground = StandFeet(rig, file, limbs, targets, frameTime, nodes);
	for (std::size_t index = 0; index < limbs.size(); ++index)
	{
		LimbState &state = targets.limbStates[index];
		const auto asked = targets.limbs.find(file.limbs[index].name);
		Hold(
		    asked != targets.limbs.end() ? &asked->second : nullptr, file.limbs[index].fade, frameTime,
		    state.target, state.held);
		if (!limbs[index])
			continue;

		// Its target over the ground, by how far each is held.
		const LimbGoal &foot = ground[index];
		const float under = foot.weight * (1.0f - state.held);
		LimbGoal goal{.weight = state.held + under};
		if (!(goal.weight > 0.0f))
			continue;
		JETTISON_ASSERT(std::isfinite(glm::dot(state.target.position, state.target.position)));
		const float over = state.held / goal.weight;
		const glm::quat posed = PlaceNode(nodes, limbs[index]->back()).rotation;
		goal.position = glm::mix(foot.position, state.target.position, over);
		goal.rotation = glm::slerp(
		    foot.weight > 0.0f ? foot.rotation : posed, state.target.orientation.value_or(posed), over);
		SolveLimb(rig, file.limbs[index], *limbs[index], goal, nodes);
	}

	if (!file.look)
		return {};
	LookState &state = targets.lookState;
	const bool fresh = !(state.held > 0.0f);
	Hold(targets.look ? &*targets.look : nullptr, file.look->fade, frameTime, state.target, state.held);
	if (!(state.held > 0.0f))
		return {};
	JETTISON_ASSERT(std::isfinite(glm::dot(state.target.position, state.target.position)));
	return Look(rig, *file.look, state, frameTime, fresh, nodes);
}
} // namespace Jettison::Animation
