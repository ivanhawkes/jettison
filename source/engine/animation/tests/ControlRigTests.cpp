#include <doctest/doctest.h>
#include <glm/gtc/quaternion.hpp>

#include <array>
#include <cstddef>
#include <cstring>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

#include <jettison/animation/Components.h>
#include <jettison/animation/ControlFile.h>
#include <jettison/animation/ControlRig.h>
#include <jettison/animation/Playback.h>
#include <jettison/animation/RigLoader.h>

#include "ControlRigFixture.h"

using namespace Jettison;

namespace
{
glm::quat Turn(float degrees, const glm::vec3 &axis)
{
	return glm::angleAxis(glm::radians(degrees), axis);
}


void CheckNear(const glm::quat &a, const glm::quat &b)
{
	// A quaternion and its negation are one rotation.
	CHECK(std::abs(glm::dot(a, b)) == doctest::Approx(1.0f).epsilon(1e-6));
}


std::vector<float> Outputs(const Animation::ControlRigState &state)
{
	std::vector<float> values;
	for (const Animation::DrivenJoint &joint : state.Joints())
		for (const float value :
		     {joint.translation.x, joint.translation.y, joint.translation.z, joint.rotation.w,
		      joint.rotation.x, joint.rotation.y, joint.rotation.z, joint.scale.x})
			values.push_back(value);
	values.insert(values.end(), state.ShapeWeights().begin(), state.ShapeWeights().end());
	values.insert(values.end(), state.MapWeights().begin(), state.MapWeights().end());
	return values;
}


bool SameBits(const std::vector<float> &a, const std::vector<float> &b)
{
	return a.size() == b.size() && std::memcmp(a.data(), b.data(), a.size() * sizeof(float)) == 0;
}
} // namespace


TEST_CASE("A control rig names its DNA's controls, joints, shapes and maps")
{
	const auto pRig =
	    Animation::ControlRig::Read(Animation::Fixture::WriteControlRig(), "face.head.rig");
	CHECK(
	    pRig->Controls() ==
	    std::vector<std::string>{"CTRL_expressions.jawOpen", "CTRL_expressions.mouthSmileL"});
	CHECK(pRig->Joints() == std::vector<std::string>{"root", "jaw", "head"});
	CHECK(pRig->Shapes() == std::vector<std::string>{"jaw_open", "smile_jaw"});
	CHECK(pRig->Maps() == std::vector<std::string>{"head_wm1_normal_head_wm1.jawOpen"});
	CHECK(pRig->LevelCount() == 2);
	CHECK(pRig->FindControl("CTRL_expressions.mouthSmileL") == 1);
	CHECK(!pRig->FindControl("jawOpen"));
}


TEST_CASE("A control rig evaluates controls into joints, correctives, shapes and wrinkle maps by level")
{
	const auto pRig =
	    Animation::ControlRig::Read(Animation::Fixture::WriteControlRig(), "face.head.rig");
	Animation::ControlRigState state{pRig};

	// The joints it drives at their neutral before an evaluation, the head turned X first, then Y, as
	// the cook turns a DNA's joints.
	REQUIRE(state.Joints().size() == 2);
	CHECK(state.Joints()[0].joint == 1);
	CHECK(state.Joints()[1].joint == 2);
	CHECK(state.Joints()[0].translation.y == doctest::Approx(0.1f));
	const glm::quat headNeutral = Turn(20, {0, 1, 0}) * Turn(10, {1, 0, 0});
	CheckNear(state.Joints()[1].rotation, headNeutral);

	state.SetControl(0, 0.5f);
	state.SetControl(1, 0.8f);
	state.Evaluate();
	const Animation::DrivenJoint &jaw = state.Joints()[0];
	CHECK(jaw.translation.x == doctest::Approx(0.0f));
	CHECK(jaw.translation.y == doctest::Approx(0.095f));
	CHECK(jaw.translation.z == doctest::Approx(0.02f));
	CHECK(jaw.scale == glm::vec3{1.0f});
	CheckNear(jaw.rotation, Turn(10, {1, 0, 0}));
	CheckNear(state.Joints()[1].rotation, headNeutral * Turn(12, {0, 0, 1}));
	REQUIRE(state.ShapeWeights().size() == 2);
	CHECK(state.ShapeWeights()[0] == doctest::Approx(0.5f));
	CHECK(state.ShapeWeights()[1] == doctest::Approx(0.4f));
	REQUIRE(state.MapWeights().size() == 1);
	CHECK(state.MapWeights()[0] == doctest::Approx(1.0f));

	// The coarser level opens the jaw without turning it, leaves the head and the corrective's shape,
	// and clamps its map's weight to 1.
	state.SetControl(0, 0.2f);
	state.SetLevel(7);
	CHECK(state.Level() == 1);
	state.Evaluate();
	REQUIRE(state.Joints().size() == 1);
	CHECK(state.Joints()[0].translation.y == doctest::Approx(0.098f));
	CheckNear(state.Joints()[0].rotation, glm::quat{1, 0, 0, 0});
	CHECK(state.ShapeWeights()[0] == doctest::Approx(0.2f));
	CHECK(state.ShapeWeights()[1] == 0.0f);
	CHECK(state.MapWeights()[0] == doctest::Approx(0.4f));
}


TEST_CASE("Characters on one control rig evaluate alike in any order and on any threads")
{
	const auto pRig =
	    Animation::ControlRig::Read(Animation::Fixture::WriteControlRig(), "face.head.rig");
	const auto evaluate = [&](bool reversed, bool threads)
	{
		Animation::ControlRigState a{pRig};
		Animation::ControlRigState b{pRig};
		a.SetControl(0, 0.5f);
		a.SetControl(1, 0.8f);
		b.SetControl(0, 1.0f);
		b.SetControl(1, 0.3f);
		if (threads)
		{
			std::thread first{[&] { a.Evaluate(); }};
			std::thread second{[&] { b.Evaluate(); }};
			first.join();
			second.join();
		}
		else if (reversed)
		{
			b.Evaluate();
			a.Evaluate();
		}
		else
		{
			a.Evaluate();
			b.Evaluate();
		}
		return std::pair{Outputs(a), Outputs(b)};
	};
	const auto inOrder = evaluate(false, false);
	CHECK(!SameBits(inOrder.first, inOrder.second));
	const auto reversed = evaluate(true, false);
	const auto threaded = evaluate(false, true);
	CHECK(SameBits(inOrder.first, reversed.first));
	CHECK(SameBits(inOrder.second, reversed.second));
	CHECK(SameBits(inOrder.first, threaded.first));
	CHECK(SameBits(inOrder.second, threaded.second));
}


TEST_CASE(
    "A control rig is refused, naming its file, for bytes that are no DNA or an index past its joints")
{
	const std::vector<std::byte> junk(64, std::byte{7});
	CHECK_THROWS_WITH_AS(
	    Animation::ControlRig::Read(junk, "junk.head.rig"),
	    doctest::Contains("junk.head.rig: it is not a DNA the library reads"), std::runtime_error);
	CHECK_THROWS_WITH_AS(
	    Animation::ControlRig::Read(Animation::Fixture::WriteControlRig(true), "past.head.rig"),
	    doctest::Contains("past.head.rig: it is not a rig RigLogic can evaluate: joint group 0"),
	    std::runtime_error);
}


namespace
{
Animation::Rig ControlRigModel()
{
	const std::string text = Animation::Fixture::ControlRigModel();
	return Animation::ReadGltfRig(
	    *Animation::ModelFile::Parse(std::as_bytes(std::span{text}), "models/face.gltf"));
}
} // namespace


TEST_CASE("A control rig binds to a model by name and drives its joints, shapes and wrinkle regions")
{
	const Animation::Rig rig = ControlRigModel();
	Animation::ControlRigComponent controlRigs;
	controlRigs.rigs.push_back(
	    Animation::BindControlRig(
	        rig, Animation::ControlRig::Read(Animation::Fixture::WriteControlRig(), "face.head.rig"),
	        1));
	const Animation::BoundControlRig &bound = controlRigs.rigs[0];
	REQUIRE(bound.channels.size() == 1);
	CHECK(bound.channels[0].index == 0);
	CHECK(bound.channels[0].shape == 2);
	CHECK(bound.nodes == std::vector<std::size_t>{1, 2, 3});
	REQUIRE(bound.shapes.size() == 2);
	CHECK(bound.shapes[1].shape == 1);
	REQUIRE(bound.regions.size() == 1);
	CHECK(bound.regions[0].second == "wrinkle.head_wm1_normal_head_wm1.jawOpen");

	// A quarter of a second into talk, jawOpen at 0.25 from its channel and mouthSmileL at 0.8 set by
	// name: the jaw down 2.5 mm and turned 5 degrees, the head by the corrective's 0.2, 6 degrees; the
	// shapes the rig's, and the region its driver's 0.2 x 0.5 and the map's 0.5.
	Animation::AnimationPlayerComponent player;
	player.clipName = "talk";
	Animation::ShapeWeightsComponent shapes;
	shapes.weights["ctrl.CTRL_expressions.mouthSmileL"] = 0.8f;
	Animation::SkeletonComponent skeleton;
	Animation::PoseRig(rig, &player, nullptr, nullptr, &shapes, 0.25f, skeleton, nullptr, &controlRigs);
	const auto &nodes = skeleton.pose.nodes;
	CHECK(nodes[2].translation.y == doctest::Approx(0.0975f));
	CheckNear(nodes[2].rotation, Turn(5, {1, 0, 0}));
	CheckNear(nodes[3].rotation, Turn(20, {0, 1, 0}) * Turn(10, {1, 0, 0}) * Turn(6, {0, 0, 1}));
	CHECK(skeleton.meshes[0].weights[0] == doctest::Approx(0.25f));
	CHECK(skeleton.meshes[0].weights[1] == doctest::Approx(0.2f));
	REQUIRE(skeleton.meshes[0].regions.size() == 1);
	CHECK(skeleton.meshes[0].regions[0] == doctest::Approx(0.6f));

	// The control set by name let go goes back to where it starts, so the corrective is gone; at the
	// coarser level the jaw opens without turning and the head is left as the model has it.
	shapes.weights.clear();
	Animation::PoseRig(rig, &player, nullptr, nullptr, &shapes, 0.0f, skeleton, nullptr, &controlRigs);
	CheckNear(skeleton.pose.nodes[3].rotation, Turn(20, {0, 1, 0}) * Turn(10, {1, 0, 0}));
	CHECK(skeleton.meshes[0].weights[1] == 0.0f);
	controlRigs.level = 1;
	Animation::PoseRig(rig, &player, nullptr, nullptr, &shapes, 0.0f, skeleton, nullptr, &controlRigs);
	CHECK(skeleton.pose.nodes[2].translation.y == doctest::Approx(0.0975f));
	CheckNear(skeleton.pose.nodes[2].rotation, glm::quat{1, 0, 0, 0});
	CheckNear(skeleton.pose.nodes[3].rotation, glm::quat{1, 0, 0, 0});
	CHECK(skeleton.pose.nodes[3].translation.y == 0.2f);
}


TEST_CASE("A control rig reads each solver's quaternion from the joint its controls name")
{
	const auto pHead =
	    Animation::ControlRig::Read(Animation::Fixture::WriteNeckRig(true), "neck.head.rig");
	REQUIRE(pHead->QuaternionInputs().size() == 1);
	const Animation::QuaternionInput &input = pHead->QuaternionInputs()[0];
	CHECK(input.controls == std::array<std::size_t, 4>{0, 1, 2, 3});
	CHECK(input.joint == 0);
	CheckNear(input.neutral, Turn(30, {0, 1, 0}));
	CHECK(
	    Animation::ControlRig::Read(Animation::Fixture::WriteControlRig(), "face.head.rig")
	        ->QuaternionInputs()
	        .empty());
}


TEST_CASE("A control rig is refused, naming the control, for a quaternion input that names no joint")
{
	CHECK_THROWS_WITH_AS(
	    Animation::ControlRig::Read(
	        Animation::Fixture::WriteNeckRig(true, {"neck.qx", "neck.qy", "neck.qz", "neck.w"}),
	        "misnamed.head.rig"),
	    doctest::Contains(
	        "misnamed.head.rig: it is not a rig RigLogic can evaluate: the quaternion "
	        "input neck.w does not name a joint"),
	    std::runtime_error);
	CHECK_THROWS_WITH_AS(
	    Animation::ControlRig::Read(
	        Animation::Fixture::WriteNeckRig(true, {"chin.qx", "chin.qy", "chin.qz", "chin.qw"}),
	        "jointless.head.rig"),
	    doctest::Contains("the quaternion input chin.qx does not name a joint"), std::runtime_error);
}


namespace
{
// The neck's model with its body's rig and then its head's bound to it.
struct Neck
{
	Animation::Rig rig;
	Animation::ControlRigComponent controlRigs;

	Neck()
	{
		const std::string text = Animation::Fixture::NeckModel();
		rig = Animation::ReadGltfRig(
		    *Animation::ModelFile::Parse(std::as_bytes(std::span{text}), "models/neck.gltf"));
		for (const bool head : {false, true})
			controlRigs.rigs.push_back(
			    Animation::BindControlRig(
			        rig,
			        Animation::ControlRig::Read(
			            Animation::Fixture::WriteNeckRig(head),
			            head ? "neck.head.rig" : "neck.body.rig"),
			        1));
	}

	// The corrective's weight once posed, with the neck's rotation.
	float Pose(
	    const Animation::ShapeWeightsComponent *pShapes, Animation::AnimationControlComponent *pControl,
	    Animation::SkeletonComponent &skeleton)
	{
		Animation::PoseRig(
		    rig, nullptr, pControl, nullptr, pShapes, 0.0f, skeleton, nullptr, &controlRigs);
		return skeleton.meshes[0].weights[0];
	}
};

constexpr std::size_t kNeckNode = 1;
} // namespace


TEST_CASE("A control rig's corrective is driven from a joint an earlier control rig turned")
{
	Neck neck;
	REQUIRE(neck.controlRigs.rigs[0].nodes == std::vector<std::size_t>{kNeckNode});
	Animation::SkeletonComponent skeleton;
	Animation::ShapeWeightsComponent shapes;

	// The body's rig turns the neck from its neutral, and the head's reads the turn: its corrective
	// whole at the solver's turned pose, half way at half the turn, none at the neutral. Read from the
	// other side of the neutral (rotation * neutral^-1), the turn would be about another axis, which
	// the solver would weigh less.
	shapes.weights["ctrl.CTRL_neck.turn"] = 1.0f;
	CHECK(neck.Pose(&shapes, nullptr, skeleton) == doctest::Approx(1.0f).epsilon(0.01));
	CheckNear(skeleton.pose.nodes[kNeckNode].rotation, Turn(30, {0, 1, 0}) * Turn(40, {1, 0, 0}));
	shapes.weights["ctrl.CTRL_neck.turn"] = 0.5f;
	CHECK(neck.Pose(&shapes, nullptr, skeleton) == doctest::Approx(0.5f).epsilon(0.01));
	shapes.weights["ctrl.CTRL_neck.turn"] = 0.0f;
	CHECK(neck.Pose(&shapes, nullptr, skeleton) == doctest::Approx(0.0f).epsilon(0.01));

	// A value the game sets wins over the pose: the neck turned, its quaternion set to the neutral.
	shapes.weights["ctrl.CTRL_neck.turn"] = 1.0f;
	shapes.weights["ctrl.neck.qx"] = 0.0f;
	shapes.weights["ctrl.neck.qy"] = 0.0f;
	shapes.weights["ctrl.neck.qz"] = 0.0f;
	shapes.weights["ctrl.neck.qw"] = 1.0f;
	CHECK(neck.Pose(&shapes, nullptr, skeleton) == doctest::Approx(0.0f).epsilon(0.01));
}


TEST_CASE("A tag moves a control through its control file's rule, and the pose wins over a channel")
{
	Neck neck;
	Animation::ControlFile file;
	file.shapes = {"ctrl.CTRL_neck.turn", "ctrl.neck.qw"};
	Animation::ControlRule turn;
	turn.all = {Core::StringId{"head.turn"}};
	turn.shapes = {{0, 1.0f}};
	turn.fade = 0.0f;
	Animation::ControlRule channel;
	channel.all = {Core::StringId{"head.still"}};
	channel.shapes = {{1, 0.0f}};
	channel.fade = 0.0f;
	file.rules = {turn, channel};
	Animation::AnimationTagsComponent tags;
	Animation::AnimationControlComponent control;
	Animation::SkeletonComponent skeleton;

	// No tag held, the neck at its neutral; the tag held, the rule's control turns it.
	Animation::RunControl(file, 1, &tags, control, 0.0f);
	CHECK(neck.Pose(nullptr, &control, skeleton) == doctest::Approx(0.0f).epsilon(0.01));
	Animation::HoldTag(tags, "head.turn");
	Animation::RunControl(file, 1, &tags, control, 0.0f);
	CHECK(neck.Pose(nullptr, &control, skeleton) == doctest::Approx(1.0f).epsilon(0.01));
	CheckNear(skeleton.pose.nodes[kNeckNode].rotation, Turn(30, {0, 1, 0}) * Turn(40, {1, 0, 0}));

	// A rule's channel of the quaternion, as a clip's would be, is not the joint drawn: the pose wins.
	Animation::HoldTag(tags, "head.still");
	Animation::RunControl(file, 1, &tags, control, 0.0f);
	CHECK(neck.Pose(nullptr, &control, skeleton) == doctest::Approx(1.0f).epsilon(0.01));
}
