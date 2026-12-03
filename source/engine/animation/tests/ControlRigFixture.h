#pragma once

#include <dna/BinaryStreamWriter.h>
#include <doctest/doctest.h>

#include <cstddef>
#include <string>
#include <vector>

// What the animation and scene suites drive a control rig with (docs/characters.md, "RigLogic in the
// engine"): a DNA the suite writes, and a model it drives.
namespace Jettison::Animation::Fixture
{
// A face's rig as the cook writes one, in glTF's axes and metres, rotations in degrees: two controls
// and their product as a corrective (PSD); a jaw that opens (down 1 cm and 20 degrees about X a unit
// of jawOpen) at both levels and turns only at the finest, and a head turned by the corrective about Z,
// at the finest alone; a shape for each, the corrective's at the finest alone; and a wrinkle map
// weighed at twice jawOpen. outputPastJoints names a joint's attribute the DNA lacks; jawOpenDrop is
// the jaw's descent a unit of jawOpen, in metres, which tells two such rigs' poses apart.
inline std::vector<std::byte> WriteControlRig(bool outputPastJoints = false, float jawOpenDrop = 0.01f)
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
		const float jawValues[] = {-jawOpenDrop, 20};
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


// A model for that rig, as glTF text: a triangle, face, whose mesh has the rig's two shapes and the
// channel ctrl.CTRL_expressions.jawOpen, zeros with no view, and a wrinkle region named for the rig's
// map, driven by smile_jaw at a gain of 0.5; and the joints root, jaw and head, the last two under the
// first, at rest where the rig's neutral has them but not turned. Its clip, talk, keys the channel from
// 0 to 1 over a second.
inline std::string ControlRigModel()
{
	return R"({"asset":{"version":"2.0"},"buffers":[{"byteLength":68,"uri":"data:application/octet-stream;base64,AAAAAAAAAAAAAAAAAACAPwAAAAAAAAAAAAAAAAAAgD8AAAAAAAAAAAAAgD8AAAAAAAAAAAAAAAAAAAAAAAAAAAAAgD8="}],)"
	       R"("bufferViews":[{"buffer":0,"byteLength":36},{"buffer":0,"byteOffset":36,"byteLength":8},)"
	       R"({"buffer":0,"byteOffset":44,"byteLength":24}],)"
	       R"("accessors":[{"bufferView":0,"componentType":5126,"count":3,"type":"VEC3"},)"
	       R"({"bufferView":1,"componentType":5126,"count":2,"type":"SCALAR"},)"
	       R"({"bufferView":2,"componentType":5126,"count":6,"type":"SCALAR"},)"
	       R"({"componentType":5126,"count":3,"type":"VEC3"}],)"
	       R"("meshes":[{"primitives":[{"attributes":{"POSITION":0},)"
	       R"("targets":[{"POSITION":0},{"POSITION":0},{"POSITION":3}]}],)"
	       R"("extras":{"targetNames":["jaw_open","smile_jaw","ctrl.CTRL_expressions.jawOpen"],)"
	       R"("wrinkleRegions":[{"name":"head_wm1_normal_head_wm1.jawOpen","drivers":{"smile_jaw":0.5}}]}}],)"
	       R"("nodes":[{"mesh":0,"name":"face"},{"name":"root","children":[2,3]},)"
	       R"({"name":"jaw","translation":[0,0.1,0.02]},{"name":"head","translation":[0,0.2,0]}],)"
	       R"("scenes":[{"nodes":[0,1]}],"scene":0,"animations":[)"
	       R"({"name":"talk","samplers":[{"input":1,"output":2}],)"
	       R"("channels":[{"sampler":0,"target":{"node":0,"path":"weights"}}]}]})";
}
} // namespace Jettison::Animation::Fixture
