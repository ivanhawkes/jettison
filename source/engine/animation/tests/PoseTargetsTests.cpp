#include "PoseTargets.h"

#include <doctest/doctest.h>
#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <filesystem>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <jettison/animation/Components.h>
#include <jettison/animation/ControlFile.h>
#include <jettison/animation/Playback.h>
#include <jettison/animation/RigLoader.h>
#include <jettison/core/File.h>
#include <jettison/geometry/GltfFile.h>
#include <jettison/serialise/Archive.h>

#include "ControlRigFixture.h"

using namespace Jettison;
using namespace Jettison::Animation;

namespace
{
constexpr float kFrame = 1.0f / 60.0f;

// A leg of 45 and 40 cm hung from a body turned a little, its bones' axes its own, bent a little ahead.
constexpr std::size_t kThigh = 1;
constexpr std::size_t kShin = 2;
constexpr std::size_t kFoot = 3;
constexpr LimbNodes kLeg{kThigh, kShin, kFoot};
constexpr float kLongest = 0.85f;


Rig MakeLeg(float bend = 0.2f)
{
	Rig rig;
	rig.nodes = {
	    {-1, {0.1f, 1.0f, -0.05f}, glm::angleAxis(0.3f, glm::normalize(glm::vec3{0.2f, 1.0f, 0.1f}))},
	    {0, {0.1f, -0.05f, 0.0f}, glm::angleAxis(-bend, glm::vec3{1.0f, 0.0f, 0.0f})},
	    {1, {0.0f, -0.45f, 0.0f}, glm::angleAxis(2.0f * bend, glm::vec3{1.0f, 0.0f, 0.0f})},
	    {2, {0.0f, -0.4f, 0.0f}, glm::angleAxis(0.4f, glm::vec3{0.0f, 0.0f, 1.0f})}};
	rig.nodeNames = {"hips", "thigh", "shin", "foot"};
	rig.meshes.push_back({0, 0, {}, {}, {}, {}});
	return rig;
}


ControlLimb MakeLimb()
{
	ControlLimb limb;
	limb.name = "leg";
	limb.joints = {"thigh", "shin", "foot"};
	limb.flex = {0.0f, glm::radians(150.0f)};
	limb.swing = glm::pi<float>();
	limb.fade = 0.2f;
	return limb;
}


glm::vec3 At(const std::vector<RigNode> &nodes, std::size_t node)
{
	return PlaceNode(nodes, node).position;
}


float Between(const glm::quat &a, const glm::quat &b)
{
	return 2.0f * std::acos(std::min(std::abs(glm::dot(a, b)), 1.0f));
}


bool SameNodes(const std::vector<RigNode> &a, const std::vector<RigNode> &b)
{
	return a.size() == b.size() && std::memcmp(a.data(), b.data(), a.size() * sizeof(RigNode)) == 0;
}


// Its bones as long as at rest, and every rotation one.
void CheckWhole(const std::vector<RigNode> &nodes)
{
	CHECK(glm::distance(At(nodes, kThigh), At(nodes, kShin)) == doctest::Approx(0.45f).epsilon(1e-4));
	CHECK(glm::distance(At(nodes, kShin), At(nodes, kFoot)) == doctest::Approx(0.4f).epsilon(1e-4));
	for (const RigNode &node : nodes)
		CHECK(glm::length(node.rotation) == doctest::Approx(1.0f).epsilon(1e-4));
}


// How far the leg's knee is bent from straight, in radians.
float Flex(const std::vector<RigNode> &nodes)
{
	const glm::vec3 thigh = glm::normalize(At(nodes, kShin) - At(nodes, kThigh));
	const glm::vec3 shin = glm::normalize(At(nodes, kFoot) - At(nodes, kShin));
	return std::atan2(glm::length(glm::cross(thigh, shin)), glm::dot(thigh, shin));
}
} // namespace


TEST_CASE("Limb: its end is put at any goal in reach and turned as asked, its bones as long")
{
	const Rig rig = MakeLeg();
	const glm::vec3 root = At(rig.nodes, kThigh);
	const glm::quat turn = glm::angleAxis(1.1f, glm::normalize(glm::vec3{1.0f, 2.0f, 3.0f}));
	float furthest = 0.0f;
	float mostOff = 0.0f;
	for (const float distance : {0.3f, 0.5f, 0.7f, 0.84f})
		for (int around = 0; around < 12; ++around)
			for (int down = 0; down <= 6; ++down)
			{
				const float yaw = glm::radians(30.0f * static_cast<float>(around));
				const float pitch = glm::radians(30.0f * static_cast<float>(down));
				const glm::vec3 goal =
				    root + distance * glm::vec3{
				                          std::sin(pitch) * std::sin(yaw), -std::cos(pitch),
				                          std::sin(pitch) * std::cos(yaw)};
				std::vector<RigNode> nodes = rig.nodes;
				SolveLimb(rig, MakeLimb(), kLeg, {goal, turn, 1.0f}, nodes);
				CheckWhole(nodes);
				furthest = std::max(furthest, glm::distance(At(nodes, kFoot), goal));
				mostOff = std::max(mostOff, Between(PlaceNode(nodes, kFoot).rotation, turn));
			}
	MESSAGE("furthest from its goal ", furthest, " m, most turned from it ", mostOff, " rad");
	CHECK(furthest < 1.0e-4f);
	CHECK(mostOff < 2.0e-3f);

	// The knee stays ahead of a goal below, as it was.
	std::vector<RigNode> nodes = rig.nodes;
	SolveLimb(rig, MakeLimb(), kLeg, {root + glm::vec3{0, -0.6f, 0}, turn, 1.0f}, nodes);
	const glm::vec3 ahead = ((At(nodes, kThigh) + At(nodes, kFoot)) * 0.5f) - At(nodes, kShin);
	CHECK(ahead.z < -0.1f);
}


TEST_CASE(
    "Limb: past its reach it points at the goal, straight, and it stops at its flex and its swing")
{
	const Rig rig = MakeLeg();
	const glm::vec3 root = At(rig.nodes, kThigh);
	ControlLimb limb = MakeLimb();
	std::vector<RigNode> nodes = rig.nodes;

	// Twice its length off, and as straight as its least flex lets it be.
	const glm::vec3 way = glm::normalize(glm::vec3{0.3f, -1.0f, 0.5f});
	SolveLimb(rig, limb, kLeg, {root + (2.0f * kLongest * way), {1, 0, 0, 0}, 1.0f}, nodes);
	CheckWhole(nodes);
	CHECK(glm::distance(At(nodes, kFoot), root + (kLongest * way)) < 1.0e-3f);
	limb.flex.x = glm::radians(10.0f);
	nodes = rig.nodes;
	SolveLimb(rig, limb, kLeg, {root + (2.0f * kLongest * way), {1, 0, 0, 0}, 1.0f}, nodes);
	CHECK(Flex(nodes) == doctest::Approx(glm::radians(10.0f)).epsilon(0.01));
	CHECK(glm::dot(glm::normalize(At(nodes, kFoot) - root), way) > 0.99999f);

	// Nearer than it folds, it folds as far as it does, and no further.
	limb.flex.y = glm::radians(120.0f);
	nodes = rig.nodes;
	SolveLimb(rig, limb, kLeg, {root + (0.05f * way), {1, 0, 0, 0}, 1.0f}, nodes);
	CheckWhole(nodes);
	CHECK(Flex(nodes) == doctest::Approx(glm::radians(120.0f)).epsilon(0.01));

	// Swung 45 degrees from rest at most, towards a goal straight ahead of a body turned with it, and
	// one directly opposite the way it hangs.
	limb.swing = glm::radians(45.0f);
	const glm::vec3 rest = glm::normalize(At(rig.nodes, kFoot) - root);
	for (const glm::vec3 &goal : {root + glm::vec3{0, 0, 0.6f}, root - (0.6f * rest)})
	{
		nodes = rig.nodes;
		SolveLimb(rig, limb, kLeg, {goal, {1, 0, 0, 0}, 1.0f}, nodes);
		CheckWhole(nodes);
		const glm::vec3 swung = glm::normalize(At(nodes, kFoot) - root);
		CHECK(std::acos(glm::dot(swung, rest)) == doctest::Approx(limb.swing).epsilon(0.01));
	}
}


TEST_CASE("Limb: a straight limb bends the way it is given, and one with no way to go stays whole")
{
	// Straight down, its goal on its own line: the knee goes ahead of the body, not aside.
	const Rig rig = MakeLeg(0.0f);
	const glm::vec3 root = At(rig.nodes, kThigh);
	const glm::vec3 down = glm::normalize(At(rig.nodes, kFoot) - root);
	std::vector<RigNode> nodes = rig.nodes;
	SolveLimb(rig, MakeLimb(), kLeg, {root + (0.6f * down), {1, 0, 0, 0}, 1.0f}, nodes);
	CheckWhole(nodes);
	CHECK(glm::distance(At(nodes, kFoot), root + (0.6f * down)) < 1.0e-4f);
	const glm::vec3 knee = At(nodes, kShin) - root;
	const glm::vec3 out = glm::normalize(knee - (glm::dot(knee, down) * down));
	CHECK(glm::dot(out, glm::vec3{0, 0, 1}) > 0.9f);

	// The goal on its root; a bend along the limb, which is no way to bend; a limb folded back on
	// itself; and a bone of no length, which is left.
	const auto finite = [](const std::vector<RigNode> &posed)
	{
		return std::ranges::all_of(
		    posed,
		    [](const RigNode &node) { return std::isfinite(glm::dot(node.rotation, node.rotation)); });
	};
	nodes = rig.nodes;
	SolveLimb(rig, MakeLimb(), kLeg, {root, {1, 0, 0, 0}, 1.0f}, nodes);
	CheckWhole(nodes);
	CHECK(finite(nodes));
	ControlLimb along = MakeLimb();
	along.bend = down;
	nodes = rig.nodes;
	SolveLimb(rig, along, kLeg, {root + (0.6f * down), {1, 0, 0, 0}, 1.0f}, nodes);
	CheckWhole(nodes);
	CHECK(glm::distance(At(nodes, kFoot), root + (0.6f * down)) < 1.0e-4f);
	Rig folded = MakeLeg(0.0f);
	folded.nodes[kFoot].translation = {0.0f, 0.45f, 0.0f};
	nodes = folded.nodes;
	SolveLimb(folded, MakeLimb(), kLeg, {root + (0.6f * down), {1, 0, 0, 0}, 1.0f}, nodes);
	CHECK(finite(nodes));
	CHECK(glm::distance(At(nodes, kFoot), root + (0.6f * down)) < 1.0e-4f);
	Rig stump = MakeLeg();
	stump.nodes[kFoot].translation = glm::vec3{0.0f};
	nodes = stump.nodes;
	SolveLimb(stump, MakeLimb(), kLeg, {root + (0.6f * down), {1, 0, 0, 0}, 1.0f}, nodes);
	CHECK(SameNodes(nodes, stump.nodes));
}


TEST_CASE("Limb: a target is faded in, held, and faded out from where it was, evenly and to the bit")
{
	const Rig rig = MakeLeg();
	ControlFile file;
	file.limbs = {MakeLimb()};
	PoseTargetsComponent targets;
	const glm::vec3 goal = At(rig.nodes, kThigh) + glm::vec3{0.2f, -0.5f, 0.3f};
	const auto pose = [&]
	{
		std::vector<RigNode> nodes = rig.nodes;
		CHECK(ReachTargets(rig, file, targets, kFrame, nodes).empty());
		return nodes;
	};
	CHECK(SameNodes(pose(), rig.nodes));

	// In over 0.2 s, twelve frames, no frame moving it more than a few times its even share.
	targets.limbs["leg"].position = goal;
	const float whole = glm::distance(At(rig.nodes, kFoot), goal);
	std::vector<RigNode> last = rig.nodes;
	float mostMoved = 0.0f;
	for (int frame = 0; frame < 13; ++frame)
	{
		const std::vector<RigNode> nodes = pose();
		mostMoved = std::max(mostMoved, glm::distance(At(nodes, kFoot), At(last, kFoot)));
		last = nodes;
	}
	CHECK(glm::distance(At(last, kFoot), goal) < 1.0e-4f);
	CHECK(mostMoved < whole / 12.0f * 3.0f);

	// The end keeps the pose's turn when none is asked, and takes one that is.
	CHECK(Between(PlaceNode(last, kFoot).rotation, PlaceNode(rig.nodes, kFoot).rotation) < 2.0e-3f);
	const glm::quat turn = glm::angleAxis(0.8f, glm::vec3{0, 1, 0});
	targets.limbs["leg"].orientation = turn;
	CHECK(Between(PlaceNode(pose(), kFoot).rotation, turn) < 2.0e-3f);

	// Half its weight holds it part of the way; let go, it is the pose's again, to the bit.
	targets.limbs["leg"].weight = 0.5f;
	for (int frame = 0; frame < 13; ++frame)
		last = pose();
	const float part = glm::distance(At(last, kFoot), goal);
	CHECK(part > 0.2f * whole);
	CHECK(part < 0.8f * whole);
	targets.limbs.clear();
	last = pose();
	CHECK(!SameNodes(last, rig.nodes));
	for (int frame = 0; frame < 13; ++frame)
		last = pose();
	CHECK(SameNodes(last, rig.nodes));

	// A limb the rig lacks a joint of, or whose joints are out of order, and one the file does not
	// name.
	file.limbs[0].joints = {"thigh", "shin", "toe"};
	targets.limbs["leg"].position = goal;
	targets.limbs["arm"].position = goal;
	for (int frame = 0; frame < 13; ++frame)
		last = pose();
	CHECK(SameNodes(last, rig.nodes));
	file.limbs[0].joints = {"shin", "thigh", "foot"};
	CHECK(SameNodes(pose(), rig.nodes));
}


namespace
{
// models/person.glb, made in Blender (scripts/make-test-models.py): a figure 1.7 m tall of legs, arms,
// a neck, a head and eyes, its bones' axes Blender's.
Rig PersonRig()
{
	const std::vector<std::byte> bytes =
	    Core::ReadFile(std::filesystem::path{JETTISON_TEST_CONTENT_DIR} / "models" / "person.glb");
	return ReadGltfRig(*Geometry::GltfFile::Parse(bytes, "models/person.glb"));
}


std::size_t NodeOf(const Rig &rig, std::string_view name)
{
	const auto found = std::ranges::find(rig.nodeNames, name);
	REQUIRE(found != rig.nodeNames.end());
	return static_cast<std::size_t>(found - rig.nodeNames.begin());
}


// The way a node faces in the model's space, +Z at rest.
glm::vec3 Facing(const Rig &rig, const std::vector<RigNode> &nodes, std::string_view name)
{
	const std::size_t node = NodeOf(rig, name);
	return PlaceNode(nodes, node).rotation * glm::conjugate(PlaceNode(rig.nodes, node).rotation) *
	       glm::vec3{0, 0, 1};
}


// How far off the way from the node to the target it faces, in radians.
float OffTarget(
    const Rig &rig, const std::vector<RigNode> &nodes, std::string_view name, const glm::vec3 &target)
{
	const glm::vec3 way = glm::normalize(target - At(nodes, NodeOf(rig, name)));
	const glm::vec3 facing = Facing(rig, nodes, name);
	return std::atan2(glm::length(glm::cross(facing, way)), glm::dot(facing, way));
}


ControlFile LookFile(std::vector<std::string> eyes = {"eye.L", "eye.R"})
{
	ControlFile file;
	file.look = ControlLook{
	    {"neck", "head"},
	    std::move(eyes),
	    glm::radians(glm::vec2{70.0f, 40.0f}),
	    glm::radians(glm::vec2{35.0f, 25.0f}),
	    glm::radians(240.0f),
	    0.2f};
	return file;
}


// The eyes' turns given to their nodes, as PoseRig does with no control rig.
void TurnEyes(const Rig &rig, const std::vector<EyeTurn> &turns, std::vector<RigNode> &nodes)
{
	for (const EyeTurn &turn : turns)
		TurnEye(rig, turn, nodes);
}
} // namespace


TEST_CASE("Look: a head and its eyes turn to a target in reach, and stop at their limits past it")
{
	const Rig rig = PersonRig();
	const ControlFile file = LookFile();
	const glm::vec3 head = At(rig.nodes, NodeOf(rig, "head"));
	const auto settle = [&](const glm::vec3 &target)
	{
		PoseTargetsComponent targets;
		targets.look = LookTarget{target};
		std::vector<RigNode> nodes;
		for (int frame = 0; frame < 90; ++frame)
		{
			nodes = rig.nodes;
			TurnEyes(rig, ReachTargets(rig, file, targets, kFrame, nodes), nodes);
		}
		return nodes;
	};

	// To the left, up, down and close by: the head within a thousandth of a radian, the eyes within
	// two.
	for (const glm::vec3 &way :
	     {glm::vec3{0, 0, 2}, glm::vec3{1.5f, 0, 1}, glm::vec3{-1, 0.8f, 1.5f},
	      glm::vec3{0.3f, -0.4f, 0.8f}})
	{
		const glm::vec3 target = head + way;
		const std::vector<RigNode> nodes = settle(target);
		CHECK(OffTarget(rig, nodes, "head", target) < 1.0e-3f);
		CHECK(OffTarget(rig, nodes, "eye.L", target) < 2.0e-3f);
		CHECK(OffTarget(rig, nodes, "eye.R", target) < 2.0e-3f);
	}

	// Behind and to the left: the head 70 degrees round, the neck half of it, and the eyes 35 more.
	const std::vector<RigNode> behind = settle(head + glm::vec3{1.0f, 0.0f, -1.0f});
	const auto yaw = [&](std::string_view name)
	{ return glm::degrees(FacingAngles(Facing(rig, behind, name)).x); };
	CHECK(yaw("neck") == doctest::Approx(35.0f).epsilon(0.01));
	CHECK(yaw("head") == doctest::Approx(70.0f).epsilon(0.01));
	CHECK(yaw("eye.L") == doctest::Approx(105.0f).epsilon(0.01));

	// At the head itself, and at an eye: nowhere to turn, and still a pose.
	for (const std::vector<RigNode> &nodes :
	     {settle(head), settle(At(rig.nodes, NodeOf(rig, "eye.L")))})
		for (const RigNode &node : nodes)
			CHECK(glm::length(node.rotation) == doctest::Approx(1.0f).epsilon(1e-4));
}


TEST_CASE("Look: it follows at its speed, fades in and out, and keeps the nod a clip gives the head")
{
	const Rig rig = PersonRig();
	const ControlFile file = LookFile();
	const glm::vec3 head = At(rig.nodes, NodeOf(rig, "head"));
	const glm::vec3 left = head + glm::vec3{2.0f, 0.0f, 1.0f};
	const glm::vec3 right = head + glm::vec3{-2.0f, 0.0f, 1.0f};
	PoseTargetsComponent targets;
	std::vector<RigNode> posed = rig.nodes;
	std::vector<RigNode> nodes;
	const auto frame = [&]
	{
		nodes = posed;
		TurnEyes(rig, ReachTargets(rig, file, targets, kFrame, nodes), nodes);
		return FacingAngles(Facing(rig, nodes, "head")).x;
	};
	CHECK(frame() == 0.0f);

	// In over its fade, never faster than the whole turn's share of it a frame.
	targets.look = LookTarget{left};
	float last = 0.0f;
	for (int step = 0; step < 13; ++step)
	{
		const float yaw = frame();
		CHECK(yaw >= last - 1.0e-4f);
		CHECK(yaw - last < glm::radians(70.0f) / 12.0f * 1.5f);
		last = yaw;
	}
	CHECK(last == doctest::Approx(std::atan2(2.0f, 1.0f)).epsilon(0.02));

	// The target across the way: no faster than 240 degrees a second, and there within a second.
	targets.look->position = right;
	for (int step = 0; step < 60; ++step)
	{
		const float yaw = frame();
		CHECK(std::abs(yaw - last) < glm::radians(240.0f) * kFrame + 1.0e-3f);
		last = yaw;
	}
	CHECK(last == doctest::Approx(-std::atan2(2.0f, 1.0f)).epsilon(0.02));

	// A nod under it still nods the head as far, and the eyes stay on the target through it.
	const std::size_t headNode = NodeOf(rig, "head");
	const glm::vec3 before = Facing(rig, nodes, "head");
	posed[headNode].rotation =
	    posed[headNode].rotation * glm::angleAxis(0.15f, glm::vec3{1.0f, 0.0f, 0.0f});
	frame();
	CHECK(
	    std::acos(glm::dot(before, Facing(rig, nodes, "head"))) ==
	    doctest::Approx(0.15f).epsilon(0.02));
	CHECK(OffTarget(rig, nodes, "eye.L", right) < 2.0e-3f);

	// Let go, it is the pose's again, to the bit.
	targets.look.reset();
	for (int step = 0; step < 13; ++step)
		frame();
	CHECK(SameNodes(nodes, posed));
}


namespace
{
// The person's legs, as its control files name them.
ControlFile FeetFile()
{
	ControlFile file;
	for (const std::string side : {"L", "R"})
	{
		ControlLimb limb = MakeLimb();
		limb.name = "foot." + side;
		limb.joints = {"thigh." + side, "shin." + side, "foot." + side};
		limb.sole = {0.09f, 0.075f, 0.175f, glm::radians(30.0f)};
		file.limbs.push_back(limb);
	}
	return file;
}


// A grid of 10 cm cells, 1.3 m along and 0.6 m across, in the model's own axes, each cell's height and
// normal given by its middle.
template <typename Ground> GroundTarget MakeGround(const Ground &ground)
{
	GroundTarget target;
	target.grid = {6, 13, 0.1f, {}};
	for (std::uint32_t row = 0; row < target.grid.rows; ++row)
		for (std::uint32_t column = 0; column < target.grid.columns; ++column)
			target.grid.cells.push_back(ground(
			    target.grid.Centre(column, target.grid.columns),
			    target.grid.Centre(row, target.grid.rows)));
	return target;
}


// The corners of a foot's sole in the model's space, by its box: the joint 5 cm over its underside.
std::array<glm::vec3, 4> Sole(const Rig &rig, const std::vector<RigNode> &nodes, std::string_view name)
{
	const std::size_t node = NodeOf(rig, name);
	const NodePlace place = PlaceNode(nodes, node);
	const glm::quat turn = place.rotation * glm::conjugate(PlaceNode(rig.nodes, node).rotation);
	std::array<glm::vec3, 4> corners{};
	std::size_t corner = 0;
	for (const float side : {-0.045f, 0.045f})
		for (const float along : {-0.075f, 0.175f})
			corners[corner++] = place.position + turn * glm::vec3{side, -0.05f, along};
	return corners;
}
} // namespace


TEST_CASE("Feet: each stands on the highest ground under its sole, tilted to it, the body between them")
{
	const Rig rig = PersonRig();
	const ControlFile file = FeetFile();
	const glm::vec3 up{0, 1, 0};
	const auto settle = [&](const GroundTarget &ground)
	{
		PoseTargetsComponent targets;
		targets.ground = ground;
		std::vector<RigNode> nodes;
		for (int frame = 0; frame < 90; ++frame)
		{
			nodes = rig.nodes;
			ReachTargets(rig, file, targets, kFrame, nodes);
		}
		return nodes;
	};
	const auto lowest = [&](const std::vector<RigNode> &nodes, std::string_view foot)
	{ return std::ranges::min(Sole(rig, nodes, foot), {}, &glm::vec3::y).y; };
	const float hips = At(rig.nodes, NodeOf(rig, "hips")).y;

	// Level ground where the model stands leaves the pose where it was, within a tenth of a millimetre.
	std::vector<RigNode> nodes =
	    settle(MakeGround([&](float, float) { return Math::GroundCell{0, up}; }));
	for (const std::string_view name : {"hips", "shin.L", "foot.L", "foot.R"})
		CHECK(glm::distance(At(nodes, NodeOf(rig, name)), At(rig.nodes, NodeOf(rig, name))) < 1.0e-4f);

	// A step of 15 cm down on the left: the body goes down with that foot, and the right leg bends.
	nodes =
	    settle(MakeGround([&](float x, float) { return Math::GroundCell{x > 0 ? -0.15f : 0.0f, up}; }));
	CHECK(lowest(nodes, "foot.L") == doctest::Approx(-0.15f).epsilon(0.005));
	CHECK(std::abs(lowest(nodes, "foot.R")) < 1.0e-3f);
	CHECK(At(nodes, NodeOf(rig, "hips")).y == doctest::Approx(hips - 0.15f).epsilon(0.005));

	// A strip narrower than the cells, 4 cm up, under the left foot's toes: the foot is on the strip.
	nodes = settle(
	    MakeGround([&](float x, float z)
	               { return Math::GroundCell{x > 0 && z > 0.05f && z < 0.15f ? 0.04f : 0.0f, up}; }));
	CHECK(lowest(nodes, "foot.L") == doctest::Approx(0.04f).epsilon(0.02));
	CHECK(std::abs(lowest(nodes, "foot.R")) < 1.0e-3f);

	// A slope of 15 degrees up ahead, each cell's height its uphill edge's as physics finds it: no
	// corner of a sole in the ground, and none higher over it than the rise within a cell.
	const float slope = std::tan(glm::radians(15.0f));
	const glm::vec3 normal = glm::normalize(glm::vec3{0.0f, 1.0f, -slope});
	nodes = settle(
	    MakeGround([&](float, float z) { return Math::GroundCell{(z + 0.05f) * slope, normal}; }));
	for (const std::string_view foot : {"foot.L", "foot.R"})
		for (const glm::vec3 &corner : Sole(rig, nodes, foot))
		{
			CHECK(corner.y > (corner.z * slope) - 1.0e-3f);
			CHECK(corner.y < (corner.z * slope) + (0.1f * slope) + 2.0e-3f);
		}

	// Steeper than its tilt, 60 degrees: tilted 30, and still above every cell it is over.
	const float steep = std::tan(glm::radians(60.0f));
	nodes = settle(MakeGround(
	    [&](float, float z)
	    {
		    return Math::GroundCell{
		        (z + 0.05f) * steep * 0.2f, glm::normalize(glm::vec3{0, 1, -steep})};
	    }));
	const glm::vec3 facing = Facing(rig, nodes, "foot.L");
	CHECK(std::asin(facing.y) == doctest::Approx(glm::radians(30.0f)).epsilon(0.02));

	// Nothing under it, a foot keeps its pose.
	nodes = settle(MakeGround([](float, float) { return Math::GroundCell{}; }));
	CHECK(SameNodes(nodes, rig.nodes));
}


TEST_CASE("Feet: the model raised by a step leaves a standing foot where it was, and its body eased up")
{
	const Rig rig = PersonRig();
	const ControlFile file = FeetFile();
	PoseTargetsComponent targets;
	const glm::vec3 up{0, 1, 0};
	std::vector<RigNode> nodes;
	const auto frame = [&](float elevation)
	{
		// Ground whose height holds still, seen from a model that rises.
		targets.ground = MakeGround([&](float, float) { return Math::GroundCell{-elevation, up}; });
		targets.ground->elevation = elevation;
		nodes = rig.nodes;
		ReachTargets(rig, file, targets, kFrame, nodes);
		return glm::vec2{
		    At(nodes, NodeOf(rig, "foot.L")).y + elevation,
		    At(nodes, NodeOf(rig, "hips")).y + elevation};
	};
	glm::vec2 last{0.0f};
	for (int step = 0; step < 30; ++step)
		last = frame(0.0f);
	for (int step = 0; step < 30; ++step)
	{
		const glm::vec2 now = frame(0.12f);
		CHECK(std::abs(now.x - last.x) < 1.0e-3f);
		CHECK(std::abs(now.y - last.y) < 0.03f);
		last = now;
	}

	// The air takes the ground away: the feet fade back to the pose.
	targets.ground.reset();
	for (int step = 0; step < 90; ++step)
	{
		nodes = rig.nodes;
		ReachTargets(rig, file, targets, kFrame, nodes);
	}
	CHECK(SameNodes(nodes, rig.nodes));
}


namespace
{
// A face a control rig drives, as a MetaHuman's: a mesh with the rig's shape and the channels a line's
// clip keys, its jaw and an eye's look, over the joints of the rig (Fixture::WriteEyeRig).
struct EyedHead
{
	Rig rig;
	ControlRigComponent controlRigs;

	EyedHead()
	{
		rig.nodes = {{}, {-1, {0, 1.6f, 0}}, {1, {0.03f, 0.08f, 0.08f}}, {1, {-0.03f, 0.08f, 0.08f}}};
		rig.nodeNames = {"face", "head", "FACIAL_L_Eye", "FACIAL_R_Eye"};
		rig.meshes.push_back(
		    {0,
		     0,
		     {},
		     {"jaw_open", "ctrl.CTRL_expressions.jawOpen", "ctrl.CTRL_expressions.eyeLookUpL"},
		     {0, 0, 0},
		     {}});
		const auto key = [](std::size_t shape, float value)
		{
			Track track;
			track.path = TrackPath::Weight;
			track.shape = shape;
			track.times = {0.0f};
			track.values = {{value, 0, 0, 0}};
			return track;
		};
		rig.clips.push_back({"hail", 1.0f, {key(1, 0.7f), key(2, 0.9f)}, {}});
		controlRigs.rigs.push_back(
		    BindControlRig(rig, ControlRig::Read(Fixture::WriteEyeRig(), "eyes.head.rig"), 1));
	}
};
} // namespace


TEST_CASE("Look: a MetaHuman's eyes turn by its rig's look controls, beside a line and not over it")
{
	EyedHead head;
	const std::vector<ControlRigGaze> &gazes = head.controlRigs.rigs[0].gazes;
	REQUIRE(gazes.size() == 2);
	CHECK(gazes[0].node == 2);
	REQUIRE(gazes[0].controls.size() == 4);
	CHECK(gazes[0].controls[0].turn.y == doctest::Approx(glm::radians(30.0f)).epsilon(1e-3));
	CHECK(gazes[0].controls[2].turn.x == doctest::Approx(glm::radians(40.0f)).epsilon(1e-3));
	CHECK(gazes[0].controls[3].turn.x == doctest::Approx(glm::radians(-40.0f)).epsilon(1e-3));

	const ControlFile file = []
	{
		ControlFile made = LookFile({"FACIAL_L_Eye", "FACIAL_R_Eye"});
		made.look->joints = {};
		return made;
	}();
	const glm::vec3 target{0.35f, 1.4f, 1.0f};
	SkeletonComponent skeleton;
	const auto pose = [&](bool says, PoseTargetsComponent &targets)
	{
		AnimationPlayerComponent player;
		player.clipName = says ? "hail" : "";
		const TargetInputs inputs{file, targets};
		PoseRig(
		    head.rig, &player, nullptr, nullptr, nullptr, kFrame, skeleton, nullptr, &head.controlRigs,
		    &inputs);
		return skeleton.meshes[0].weights[0];
	};
	PoseTargetsComponent none;
	const float jaw = pose(true, none);
	CHECK(jaw == doctest::Approx(0.7f));
	const std::vector<RigNode> looksUp = skeleton.pose.nodes;

	// The line with a look: its jaw to the bit as without, and each eye on the target, not up as it
	// keys.
	PoseTargetsComponent targets;
	targets.look = LookTarget{target};
	for (int frame = 0; frame < 13; ++frame)
		CHECK(pose(true, targets) == jaw);
	CHECK(OffTarget(head.rig, skeleton.pose.nodes, "FACIAL_L_Eye", target) < 0.01f);
	CHECK(OffTarget(head.rig, skeleton.pose.nodes, "FACIAL_R_Eye", target) < 0.01f);

	// The look with no line: the same eyes, to the bit, and the jaw shut.
	const std::vector<RigNode> withLine = skeleton.pose.nodes;
	CHECK(pose(false, targets) == 0.0f);
	CHECK(SameNodes(skeleton.pose.nodes, withLine));

	// Let go, the line's own look is back.
	targets.look.reset();
	for (int frame = 0; frame < 13; ++frame)
		pose(true, targets);
	CHECK(SameNodes(skeleton.pose.nodes, looksUp));

	// With no control rig bound the same look turns the eyes' joints.
	head.controlRigs.rigs.clear();
	targets.look = LookTarget{target};
	for (int frame = 0; frame < 13; ++frame)
		pose(false, targets);
	CHECK(OffTarget(head.rig, skeleton.pose.nodes, "FACIAL_L_Eye", target) < 2.0e-3f);
}


TEST_CASE("Control file: limbs and a look, in degrees, and what could not be reached is refused")
{
	const ControlFile file = ReadControlFile(
	    R"(version: 1
limbs:
  - name: hand
    joints: [upper, lower, hand]
    bend: [0, 0, -2]
    flex: [5, 140]
    swing: 100
    fade: 0.3
  - name: foot
    joints: [thigh, shin, foot]
    sole: {width: 0.1, heel: 0.08, toe: 0.17}
look:
  joints: [neck, head]
  turn: [60, 30]
)",
	    "person.control.yaml");
	REQUIRE(file.limbs.size() == 2);
	CHECK(file.limbs[0].joints[1] == "lower");
	CHECK(file.limbs[0].bend == glm::vec3{0, 0, -1});
	CHECK(file.limbs[0].flex.y == doctest::Approx(glm::radians(140.0f)));
	CHECK(file.limbs[0].swing == doctest::Approx(glm::radians(100.0f)));
	CHECK(!file.limbs[0].sole);
	REQUIRE(file.limbs[1].sole);
	CHECK(file.limbs[1].sole->tilt == doctest::Approx(glm::radians(30.0f)));
	REQUIRE(file.look);
	CHECK(file.look->turn.x == doctest::Approx(glm::radians(60.0f)));
	CHECK(!ReadControlFile("version: 1\n", "empty.control.yaml").look);

	const auto refused = [](const std::string &text, const char *what)
	{
		CAPTURE(text);
		CHECK_THROWS_WITH_AS(
		    ReadControlFile("version: 1\n" + text, "bad.control.yaml"), doctest::Contains(what),
		    Serialise::FormatError);
	};
	const std::string limb = "limbs:\n  - {name: hand, joints: [a, b, c]";
	refused("limbs:\n  - {name: hand, joints: [a, b]}\n", "limb 'hand' is not of three named joints");
	refused("limbs:\n  - {joints: [a, b, c]}\n", "limb names must be non-empty");
	refused(
	    limb + "}\n  - {name: hand, joints: [a, b, c]}\n", "limb names must be non-empty and unique");
	refused(limb + ", bend: [0, 0, 0]}\n", "bends no way");
	refused(limb + ", flex: [90, 30]}\n", "flex does not rise");
	refused(limb + ", swing: 190}\n", "swing is not within");
	refused(limb + ", fade: -1}\n", "fades for a time");
	refused(limb + ", sole: {width: -1}}\n", "a size that is negative");
	refused(limb + ", sole: {width: 0.1, tilt: 90}}\n", "tilts by other than");
	refused("look: {fade: 1}\n", "turns no joint and no eye");
	refused("look: {joints: [a], turn: [30, 95]}\n", "the look turns other than");
	refused("look: {joints: [a], speed: 0}\n", "at a speed that is not over 0");
}
