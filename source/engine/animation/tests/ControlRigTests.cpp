#include <dna/BinaryStreamWriter.h>
#include <doctest/doctest.h>
#include <glm/gtc/quaternion.hpp>

#include <cstddef>
#include <cstring>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

#include <jettison/animation/ControlRig.h>

using namespace Jettison;

namespace
{
// A face's rig as the cook writes one, in glTF's axes and metres, rotations in degrees: two controls
// and their product as a corrective (PSD); a jaw that opens (down 1 cm and 20 degrees about X a unit
// of jawOpen) at both levels and turns only at the finest, and a head turned by the corrective about Z,
// at the finest alone; a shape for each, the corrective's at the finest alone; and a wrinkle map
// weighed at twice jawOpen. outputPastJoints names a joint's attribute the DNA lacks.
std::vector<std::byte> WriteRig(bool outputPastJoints = false)
{
	auto stream = dna::makeScoped<dna::MemoryStream>();
	{
		auto writer = dna::makeScoped<dna::BinaryStreamWriter>(stream.get());
		writer->setTranslationUnit(dna::TranslationUnit::m);
		writer->setRotationUnit(dna::RotationUnit::degrees);
		writer->setCoordinateSystem({dna::Direction::left, dna::Direction::up, dna::Direction::front});
		writer->setLODCount(2);
		writer->setRawControlName(0, "CTRL_expressions.jawOpen");
		writer->setRawControlName(1, "CTRL_expressions.mouthSmileL");
		writer->setJointName(0, "root");
		writer->setJointName(1, "jaw");
		writer->setJointName(2, "head");
		const std::uint16_t hierarchy[] = {0, 0, 0};
		writer->setJointHierarchy(hierarchy, 3);
		const dna::Vector3 translations[] = {{0, 0, 0}, {0, 0.1f, 0.02f}, {0, 0.2f, 0}};
		const dna::Vector3 rotations[] = {{0, 0, 0}, {0, 0, 0}, {10, 20, 0}};
		writer->setNeutralJointTranslations(translations, 3);
		writer->setNeutralJointRotations(rotations, 3);
		const std::uint16_t allJoints[] = {0, 1, 2};
		writer->setJointIndices(0, allJoints, 3);
		writer->setLODJointMapping(0, 0);
		writer->setLODJointMapping(1, 0);
		writer->setBlendShapeChannelName(0, "jaw_open");
		writer->setBlendShapeChannelName(1, "smile_jaw");
		const std::uint16_t allShapes[] = {0, 1};
		writer->setBlendShapeChannelIndices(0, allShapes, 2);
		writer->setLODBlendShapeChannelMapping(0, 0);
		writer->setLODBlendShapeChannelMapping(1, 0);
		writer->setAnimatedMapName(0, "head_wm1_normal_head_wm1.jawOpen");
		const std::uint16_t allMaps[] = {0};
		writer->setAnimatedMapIndices(0, allMaps, 1);
		writer->setLODAnimatedMapMapping(0, 0);
		writer->setLODAnimatedMapMapping(1, 0);

		writer->setPSDCount(1);
		const std::uint16_t psdRows[] = {2, 2};
		const std::uint16_t psdColumns[] = {0, 1};
		const float psdValues[] = {1, 1};
		writer->setPSDRowIndices(psdRows, 2);
		writer->setPSDColumnIndices(psdColumns, 2);
		writer->setPSDValues(psdValues, 2);

		writer->setJointRowCount(27);
		writer->setJointColumnCount(3);
		const std::uint16_t jawIn[] = {0};
		const std::uint16_t jawOut[] = {10, static_cast<std::uint16_t>(outputPastJoints ? 27 : 12)};
		const float jawValues[] = {-0.01f, 20};
		const std::uint16_t jawLods[] = {2, 1};
		const std::uint16_t jaw[] = {1};
		writer->setJointGroupInputIndices(0, jawIn, 1);
		writer->setJointGroupOutputIndices(0, jawOut, 2);
		writer->setJointGroupValues(0, jawValues, 2);
		writer->setJointGroupLODs(0, jawLods, 2);
		writer->setJointGroupJointIndices(0, jaw, 1);
		const std::uint16_t headIn[] = {2};
		const std::uint16_t headOut[] = {23};
		const float headValues[] = {30};
		const std::uint16_t headLods[] = {1, 0};
		const std::uint16_t head[] = {2};
		writer->setJointGroupInputIndices(1, headIn, 1);
		writer->setJointGroupOutputIndices(1, headOut, 1);
		writer->setJointGroupValues(1, headValues, 1);
		writer->setJointGroupLODs(1, headLods, 2);
		writer->setJointGroupJointIndices(1, head, 1);

		const std::uint16_t shapeIn[] = {0, 2};
		const std::uint16_t shapeOut[] = {0, 1};
		const std::uint16_t shapeLods[] = {2, 1};
		writer->setBlendShapeChannelInputIndices(shapeIn, 2);
		writer->setBlendShapeChannelOutputIndices(shapeOut, 2);
		writer->setBlendShapeChannelLODs(shapeLods, 2);

		const std::uint16_t mapIn[] = {0};
		const std::uint16_t mapOut[] = {0};
		const std::uint16_t mapLods[] = {1, 1};
		const float from[] = {0};
		const float to[] = {1};
		const float slope[] = {2};
		const float cut[] = {0};
		writer->setAnimatedMapInputIndices(mapIn, 1);
		writer->setAnimatedMapOutputIndices(mapOut, 1);
		writer->setAnimatedMapLODs(mapLods, 2);
		writer->setAnimatedMapFromValues(from, 1);
		writer->setAnimatedMapToValues(to, 1);
		writer->setAnimatedMapSlopeValues(slope, 1);
		writer->setAnimatedMapCutValues(cut, 1);
		writer->write();
	}
	// Not dna::Status, which a refused read leaves failed on its thread until the next read.
	std::vector<std::byte> bytes(stream->size());
	REQUIRE(!bytes.empty());
	stream->open();
	stream->read(reinterpret_cast<char *>(bytes.data()), bytes.size());
	return bytes;
}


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
	const auto pRig = Animation::ControlRig::Read(WriteRig(), "face.head.rig");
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
	const auto pRig = Animation::ControlRig::Read(WriteRig(), "face.head.rig");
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
	const auto pRig = Animation::ControlRig::Read(WriteRig(), "face.head.rig");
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
	    Animation::ControlRig::Read(WriteRig(true), "past.head.rig"),
	    doctest::Contains("past.head.rig: it is not a rig RigLogic can evaluate: joint group 0"),
	    std::runtime_error);
}
