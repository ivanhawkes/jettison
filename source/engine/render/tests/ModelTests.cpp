#include "vulkan/Model.h"

#include <glm/gtc/matrix_transform.hpp>

#include <jettison/animation/Components.h>
#include <jettison/animation/ModelFile.h>
#include <jettison/animation/Rig.h>
#include <jettison/animation/RigLoader.h>
#include <jettison/geometry/Cook.h>
#include <jettison/geometry/GltfFile.h>
#include <jettison/geometry/Meshlets.h>
#include <jettison/jobs/IoWorker.h>
#include <jettison/render/Culling.h>
#include <jettison/render/FrameData.h>
#include <jettison/resource/ResourceManager.h>
#include <jettison/vfs/FileSystem.h>

#include <doctest/doctest.h>

#include <unistd.h>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <limits>
#include <memory>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

#include "vulkan/SceneDraws.h"

using namespace Jettison;
using namespace Jettison::Render;

namespace
{
std::vector<std::byte> ReadFile(const std::filesystem::path &path)
{
	std::ifstream stream{path, std::ios::binary};
	REQUIRE(stream);
	const std::vector<char> chars{
	    std::istreambuf_iterator<char>{stream}, std::istreambuf_iterator<char>{}};
	std::vector<std::byte> bytes(chars.size());
	std::memcpy(bytes.data(), chars.data(), chars.size());
	return bytes;
}


std::vector<std::byte> ReadContent(const std::filesystem::path &relative)
{
	return ReadFile(std::filesystem::path{JETTISON_TEST_CONTENT_DIR} / relative);
}


// The model of a file of one mesh.
std::unique_ptr<Model> OnlyMesh(const Geometry::GltfFile &file)
{
	std::unique_ptr<ModelSet> set = ModelSet::FromGltf(file);
	REQUIRE(set->meshes.size() == 1);
	REQUIRE(set->meshes.front() != nullptr);
	return std::move(set->meshes.front());
}


void AppendWord(std::vector<std::byte> &bytes, std::uint32_t word)
{
	for (int shift = 0; shift < 32; shift += 8)
		bytes.push_back(static_cast<std::byte>((word >> shift) & 0xffu));
}


// A GLB of one triangle whose base colour is a KTX 2 image in its binary chunk, named as a cooked
// file names one: through KHR_texture_basisu, with no fallback image.
std::vector<std::byte> MakeKtx2Triangle(const std::vector<std::byte> &image)
{
	const std::vector<float> positions{0, 0, 0, 1, 0, 0, 0, 1, 0};
	const std::size_t positionBytes = positions.size() * sizeof(float);
	std::vector<std::byte> binary(positionBytes);
	std::memcpy(binary.data(), positions.data(), positionBytes);
	binary.insert(binary.end(), image.begin(), image.end());
	std::string json =
	    R"({"asset":{"version":"2.0"},"extensionsUsed":["KHR_texture_basisu"],)"
	    R"("extensionsRequired":["KHR_texture_basisu"],"buffers":[{"byteLength":)" +
	    std::to_string(binary.size()) +
	    R"(}],"bufferViews":[{"buffer":0,"byteLength":36},{"buffer":0,"byteOffset":36,"byteLength":)" +
	    std::to_string(image.size()) +
	    R"(}],"accessors":[{"bufferView":0,"componentType":5126,"count":3,"type":"VEC3",)"
	    R"("min":[0,0,0],"max":[1,1,0]}],"images":[{"bufferView":1,"mimeType":"image/ktx2"}],)"
	    R"("textures":[{"extensions":{"KHR_texture_basisu":{"source":0}}}],)"
	    R"("materials":[{"pbrMetallicRoughness":{"baseColorTexture":{"index":0}}}],)"
	    R"("meshes":[{"primitives":[{"attributes":{"POSITION":0},"material":0}]}],)"
	    R"("nodes":[{"mesh":0}],"scenes":[{"nodes":[0]}],"scene":0})";
	json.resize((json.size() + 3) / 4 * 4, ' ');
	binary.resize((binary.size() + 3) / 4 * 4);

	std::vector<std::byte> glb;
	AppendWord(glb, 0x46546c67); // "glTF"
	AppendWord(glb, 2);
	AppendWord(glb, static_cast<std::uint32_t>(12 + 8 + json.size() + 8 + binary.size()));
	AppendWord(glb, static_cast<std::uint32_t>(json.size()));
	AppendWord(glb, 0x4e4f534a); // "JSON"
	for (const char ch : json)
		glb.push_back(static_cast<std::byte>(ch));
	AppendWord(glb, static_cast<std::uint32_t>(binary.size()));
	AppendWord(glb, 0x004e4942); // "BIN"
	glb.insert(glb.end(), binary.begin(), binary.end());
	return glb;
}
} // namespace


TEST_CASE("Model: a model file is read once for its rig and its geometry, and once again a change")
{
	const std::filesystem::path directory =
	    std::filesystem::temp_directory_path() / ("jettison-model-tests-" + std::to_string(getpid()));
	std::filesystem::remove_all(directory);
	std::filesystem::create_directories(directory / "models");
	for (const char *name : {"arm.glb", "crate.glb"})
		std::filesystem::copy_file(
		    std::filesystem::path{JETTISON_TEST_CONTENT_DIR} / "models" / name,
		    directory / "models" / name);

	{
		Vfs::FileSystem files;
		files.AddMount({"base", directory, false});
		Jobs::IoWorker worker;
		Resource::ResourceManager manager{
		    files, worker, {.hotReload = true, .pollInterval = {}, .settleLoads = true}};
		Animation::RegisterRigLoader(manager);

		// The loader the renderer registers, less its GPU finish and retire.
		manager.RegisterLoader(
		    Resource::DerivedLoader<ModelSet, Animation::ModelFile>{
		        [](const Animation::ModelFile &file, std::string_view)
		        { return ModelSet::FromGltf(file); },
		        {},
		        {}});

		// The arm has a skin and a clip; the crate has neither, and its rig is its one mesh node.
		for (const std::string path : {"models/arm.glb", "models/crate.glb"})
		{
			CAPTURE(path);
			const auto rig = manager.Load<Animation::Rig>(path);
			const auto model = manager.Load<ModelSet>(path);

			// The parse's own slot, which both hold: its revision counts the file's reads.
			const auto parse = manager.Load<Animation::ModelFile>(path);
			manager.Update();
			REQUIRE(manager.TryGet(rig) != nullptr);
			REQUIRE(manager.TryGet(model) != nullptr);
			CHECK_FALSE(manager.TryGet(model)->meshes.front()->m_primitives.empty());
			CHECK(manager.TryGet(rig)->HasSkin() == (path == "models/arm.glb"));
			CHECK(manager.RevisionOf(parse) == 1);

			// Not kept once the rig and the geometry have it.
			CHECK(manager.StatusOf(parse) == Resource::Status::Ready);
			CHECK(manager.TryGet(parse) == nullptr);

			// A change on the disk (J14's hot reload) makes both again from one more read.
			const auto file = directory / path;
			std::filesystem::last_write_time(
			    file, std::filesystem::last_write_time(file) + std::chrono::seconds{1});
			manager.Update();
			manager.Update();
			CHECK(manager.RevisionOf(parse) == 2);
			CHECK(manager.RevisionOf(rig) == 2);
			CHECK(manager.RevisionOf(model) == 2);
			CHECK(manager.TryGet(rig) != nullptr);
			CHECK(manager.TryGet(model) != nullptr);
			manager.Release(parse);
			manager.Release(model);
			manager.Release(rig);
		}

		// Geometry alone, as a model the scene has no rig for: one read too.
		const auto model = manager.Load<ModelSet>("models/crate.glb");
		const auto parse = manager.Load<Animation::ModelFile>("models/crate.glb");
		manager.Update();
		CHECK(manager.TryGet(model) != nullptr);
		CHECK(manager.RevisionOf(parse) == 1);
		manager.Release(parse);
		manager.Release(model);
	}
	std::error_code error;
	std::filesystem::remove_all(directory, error);
}


TEST_CASE("Model: a cooked file's levels of detail, and its materials from the finest level")
{
	for (const char *name : {"arm.glb", "crate.glb"})
	{
		CAPTURE(name);
		const auto bytes = ReadContent(std::filesystem::path{"models"} / name);
		const auto source = Geometry::GltfFile::Parse(bytes, name);
		const auto cooked = Geometry::GltfFile::Parse(Geometry::CookModel(*source, {}, "key"), name);
		const auto uncooked = OnlyMesh(*source);
		const auto model = OnlyMesh(*cooked);

		// A file that was not cooked is one level, exact.
		REQUIRE(uncooked->m_lods.size() == 1);
		CHECK(uncooked->m_lods[0].primitiveCount == uncooked->m_primitives.size());
		CHECK(uncooked->m_lods[0].error == 0.0f);

		const auto levels = cooked->Levels(0);
		REQUIRE(model->m_lods.size() == levels.size());
		for (std::size_t level = 0; level < levels.size(); ++level)
		{
			CHECK(model->m_lods[level].firstPrimitive == levels[level].firstPrimitive);
			CHECK(model->m_lods[level].primitiveCount == levels[level].primitiveCount);
			CHECK(model->m_lods[level].error == levels[level].error);
		}
		CHECK(model->m_lods[0].primitiveCount == uncooked->m_primitives.size());
		for (std::uint32_t primitive = 0; primitive < model->m_primitives.size(); ++primitive)
		{
			const std::uint32_t material = model->MaterialPrimitive(primitive);
			CHECK(
			    model->m_primitives[primitive].baseColorImageData.empty() ==
			    (primitive != material || uncooked->m_primitives[material].baseColorImageData.empty()));
		}

		// Positions are kept as floats, so the bounds are the same.
		CHECK(model->m_bounds.center.x == doctest::Approx(uncooked->m_bounds.center.x));
		CHECK(model->m_bounds.center.y == doctest::Approx(uncooked->m_bounds.center.y));
		CHECK(model->m_bounds.center.z == doctest::Approx(uncooked->m_bounds.center.z));
		CHECK(model->m_bounds.radius == doctest::Approx(uncooked->m_bounds.radius));
	}
}


TEST_CASE(
    "Model: a cooked primitive draws the library material its material binds, and not its own image")
{
	const auto source = Geometry::GltfFile::Parse(ReadContent("models/crate.glb"), "crate.glb");
	const auto cook = [&](const std::string &sides)
	{
		const std::vector<Geometry::LibraryMaterial> library{
		    {sides, {}, {}}, {"materials/props/crate-frame.material.yaml", {}, {}}};
		return Geometry::GltfFile::Parse(
		    Geometry::CookModel(*source, {}, "key", {}, {}, library), "crate.glb");
	};
	const auto model = OnlyMesh(*cook("materials/props/crate-sides.material.yaml"));
	REQUIRE(model->m_lods[0].primitiveCount == 2);
	CHECK(model->m_primitives[0].material == "materials/props/crate-sides.material.yaml");
	CHECK(model->m_primitives[1].material == "materials/props/crate-frame.material.yaml");
	CHECK(model->m_primitives[0].baseColorImageData.empty());
	CHECK(model->m_primitives[1].baseColorImageData.empty());

	// The path is the file's, read before anything follows it.
	CHECK_THROWS_WITH_AS(
	    ModelSet::FromGltf(*cook("../crate-sides.material.yaml")),
	    doctest::Contains("library material '../crate-sides.material.yaml' is not a virtual path"),
	    std::runtime_error);

	// Every mesh of a file binds its own: the cooked figure's three.
	const auto figure = Geometry::GltfFile::Parse(
	    ReadFile(std::filesystem::path{JETTISON_COOKED_CONTENT_DIR} / "models/characters/figure.glb"),
	    "figure.glb");
	const std::unique_ptr<ModelSet> set = ModelSet::FromGltf(*figure);
	REQUIRE(set->meshes.size() == 3);
	const char *bound[] = {
	    "materials/characters/figure-cloth.material.yaml",
	    "materials/characters/figure-skin.material.yaml",
	    "materials/characters/figure-visor.material.yaml"};
	for (std::size_t mesh = 0; mesh < set->meshes.size(); ++mesh)
	{
		REQUIRE(set->meshes[mesh] != nullptr);
		CHECK(set->meshes[mesh]->m_primitives[0].material == bound[mesh]);
	}
}


TEST_CASE("Model: a base colour through KHR_texture_basisu decodes as KTX 2, a PNG through stb_image")
{
	const auto image = ReadContent("textures/trims/panels/panels-emissive.ktx2");
	const auto file = Geometry::GltfFile::Parse(MakeKtx2Triangle(image), "ktx.glb");
	const auto model = OnlyMesh(*file);
	REQUIRE(model->m_primitives.size() == 1);
	const ModelPrimitive &primitive = model->m_primitives[0];
	CHECK(primitive.baseColorKtx2);
	CHECK(primitive.baseColorImageData == image);
	const TextureData decoded = primitive.DecodeBaseColor(TranscodeTarget::Rgba8, "ktx.glb-p0");
	const TextureData expected = DecodeKtx2(image, TranscodeTarget::Rgba8, "panels-emissive.ktx2");
	CHECK(decoded.format == expected.format);
	CHECK(decoded.width == expected.width);
	CHECK(decoded.height == expected.height);
	CHECK(decoded.bytes == expected.bytes);

	const auto arm = OnlyMesh(*Geometry::GltfFile::Parse(ReadContent("models/arm.glb"), "arm.glb"));
	REQUIRE_FALSE(arm->m_primitives[0].baseColorImageData.empty());
	CHECK_FALSE(arm->m_primitives[0].baseColorKtx2);
	CHECK(
	    arm->m_primitives[0].DecodeBaseColor(TranscodeTarget::Rgba8, "arm.glb-p0").format ==
	    TextureFormat::Rgba8Srgb);
}


TEST_CASE("Model: a joint of no weight is pointed at the skin's first, since the shader reads it")
{
	// A triangle skinned to one joint, its first corner naming joint 9 at no weight.
	const std::string text = R"({"asset": {"version": "2.0"}, "nodes": [{"mesh": 0, "skin": 0}],
		"skins": [{"joints": [0]}],
		"buffers": [{"byteLength": 96, "uri": "data:application/octet-stream;base64,)"
	                         "AAAAAAAAAAAAAAAAAACAPwAAAAAAAAAAAAAAAAAAgD8AAAAAAAkAAAAAAAAAAAAAAACAPwAAA"
	                         "AAAAAAAAAAAAAAAgD8AAAAAAAAAAAAAAAAAAIA/AAAAAAAAAAAAAAAA"
	                         R"("}],
		"bufferViews": [{"buffer": 0, "byteLength": 96}],
		"accessors": [
			{"bufferView": 0, "componentType": 5126, "count": 3, "type": "VEC3"},
			{"bufferView": 0, "byteOffset": 36, "componentType": 5121, "count": 3, "type": "VEC4"},
			{"bufferView": 0, "byteOffset": 48, "componentType": 5126, "count": 3, "type": "VEC4"}],
		"meshes": [{"primitives": [{"attributes": {"POSITION": 0, "JOINTS_0": 1, "WEIGHTS_0": 2}}]}]})";
	std::vector<std::byte> bytes(text.size());
	std::memcpy(bytes.data(), text.data(), text.size());
	const auto model = OnlyMesh(*Geometry::GltfFile::Parse(bytes, "skinned.gltf"));
	REQUIRE(model->Vertices().size() == 3);
	for (const Vertex &vertex : model->Vertices())
		CHECK(vertex.joints == glm::uvec4{0});
}


TEST_CASE("Model: a skin a primitive's joints do not fit is refused as the model is read")
{
	// A triangle whose first corner names joint 9 at full weight; the node and attributes vary.
	const auto read = [](std::string_view node, std::string_view attributes)
	{
		const std::string text = std::string{R"({"asset": {"version": "2.0"}, "nodes": [)"} +
		                         std::string{node} +
		                         R"(], "skins": [{"joints": [0]}],
		"buffers": [{"byteLength": 96, "uri": "data:application/octet-stream;base64,AAAAAAAAAAAAAAAAAACAPwAAAAAAAAAAAAAAAAAAgD8AAAAACQAAAAAAAAAAAAAAAACAPwAAAAAAAAAAAAAAAAAAgD8AAAAAAAAAAAAAAAAAAIA/AAAAAAAAAAAAAAAA"}],
		"bufferViews": [{"buffer": 0, "byteLength": 96}],
		"accessors": [
			{"bufferView": 0, "componentType": 5126, "count": 3, "type": "VEC3"},
			{"bufferView": 0, "byteOffset": 36, "componentType": 5121, "count": 3, "type": "VEC4"},
			{"bufferView": 0, "byteOffset": 48, "componentType": 5126, "count": 3, "type": "VEC4"}],
		"meshes": [{"primitives": [{"attributes": {"POSITION": 0)" +
		                         std::string{attributes} + "}}]}]}";
		std::vector<std::byte> bytes(text.size());
		std::memcpy(bytes.data(), text.data(), text.size());
		return ModelSet::FromGltf(*Geometry::GltfFile::Parse(bytes, "skin.gltf"));
	};
	const std::string_view skinned = R"({"mesh": 0, "skin": 0})";
	const std::string_view joints = R"(, "JOINTS_0": 1, "WEIGHTS_0": 2)";
	CHECK_THROWS_WITH(read(skinned, joints), doctest::Contains("exceeds the skin joint count"));
	CHECK_THROWS_WITH(read(R"({"mesh": 0})", joints), doctest::Contains("its node has no skin"));
	CHECK_THROWS_WITH(read(skinned, ""), doctest::Contains("missing JOINTS_0"));
	CHECK_THROWS_WITH(
	    read(R"({"mesh": 0})", R"(, "JOINTS_1": 1, "WEIGHTS_1": 2)"),
	    doctest::Contains("JOINTS_1 requires JOINTS_0"));
}


TEST_CASE("Model: the generated asteroid at the reference views' distances, each at its level")
{
	const auto file = Geometry::GltfFile::Parse(
	    ReadFile(
	        std::filesystem::path{JETTISON_COOKED_CONTENT_DIR} / "models/asteroids/asteroid-large.glb"),
	    "asteroid-large.glb");
	const auto model = OnlyMesh(*file);
	REQUIRE(model->m_lods.size() == 5);

	// The views' camera (scene/asteroid.yaml) in capture.sh's 960 x 540 frame, at the default
	// threshold; each distance is the orbit's, from the asteroid's centre.
	CameraView camera;
	camera.verticalFov = glm::radians(45.0f);
	camera.nearPlane = 0.1f;
	const LodSelection selection = MakeLodSelection(camera, 540.0, double{kDefaultLodThreshold});
	const auto at = [&](double distance)
	{
		return TransformBounds(model->m_bounds, glm::translate(glm::dmat4{1.0}, {0.0, 0.0, -distance}));
	};
	const auto choose = [&](double distance, std::optional<std::uint32_t> previous)
	{ return SelectLod(model->m_lods, 1.0, at(distance), selection, previous); };

	// source/test/frames/views.txt: asteroid-near, asteroid-mid and asteroid-far.
	CHECK(choose(88.0, std::nullopt) == 1u);
	CHECK(choose(165.0, std::nullopt) == 3u);
	CHECK(choose(400.0, std::nullopt) == 4u);

	// Flown in from the far view to past the near one and out again a percent a frame, the level
	// changes a step at a time, once each way at each switch, and further off going out than in.
	std::vector<std::uint32_t> levels;
	std::vector<double> inward;
	std::vector<double> outward;
	std::uint32_t level = choose(400.0, std::nullopt);
	double distance = 400.0;
	for (; distance > 80.0; distance *= 0.99)
	{
		const std::uint32_t next = choose(distance, level);
		if (next != level)
		{
			CHECK(next + 1 == level);
			inward.push_back(distance);
		}
		level = next;
	}
	CHECK(level == 1u);
	for (; distance < 400.0; distance /= 0.99)
	{
		const std::uint32_t next = choose(distance, level);
		if (next != level)
		{
			CHECK(next == level + 1);
			outward.push_back(distance);
		}
		level = next;
	}
	CHECK(level == 4u);
	REQUIRE(inward.size() == 3);
	REQUIRE(outward.size() == 3);
	for (std::size_t step = 0; step < 3; ++step)
		CHECK(outward[2 - step] > inward[step]);

	// Held at a switch's distance, swaying two percent either way, the level stays where it is.
	for (const double held : inward)
	{
		CAPTURE(held);
		const std::uint32_t start = choose(held, std::nullopt);
		std::uint32_t swaying = start;
		for (int frame = 0; frame < 20; ++frame)
			swaying = choose(held * (frame % 2 == 0 ? 1.02 : 0.98), swaying);
		CHECK(swaying == start);
	}
}


TEST_CASE("Model: a file's missing normals are its faces' summed, as the cook makes them")
{
	// A tetrahedron with no normals, each corner shared by three faces at angles.
	const std::string text = R"({"asset": {"version": "2.0"}, "nodes": [{"mesh": 0}],
		"scenes": [{"nodes": [0]}], "scene": 0,
		"buffers": [{"byteLength": 72, "uri": "data:application/octet-stream;base64,)"
	                         "AAAAAAAAAAAAAAAAAACAPwAAAAAAAAAAAAAAAAAAgD8AAAAAAAAAAAAAAAAA"
	                         "AIA/AAACAAEAAAABAAMAAAADAAIAAQACAAMA"
	                         R"("}],
		"bufferViews": [{"buffer": 0, "byteLength": 48}, {"buffer": 0, "byteOffset": 48, "byteLength": 24}],
		"accessors": [
			{"bufferView": 0, "componentType": 5126, "count": 4, "type": "VEC3", "min": [0, 0, 0], "max": [1, 1, 1]},
			{"bufferView": 1, "componentType": 5123, "count": 12, "type": "SCALAR"}],
		"meshes": [{"primitives": [{"attributes": {"POSITION": 0}, "indices": 1}]}]})";
	std::vector<std::byte> bytes(text.size());
	std::memcpy(bytes.data(), text.data(), text.size());
	const auto source = Geometry::GltfFile::Parse(bytes, "tetrahedron.gltf");
	const auto uncooked = OnlyMesh(*source);
	const auto cooked = OnlyMesh(
	    *Geometry::GltfFile::Parse(Geometry::CookModel(*source, {}, "key"), "tetrahedron.glb"));
	REQUIRE(uncooked->Vertices().size() == 4);
	REQUIRE(cooked->Vertices().size() == 4);

	// The origin's three faces sum to the direction away from the other corners.
	const glm::vec3 origin = glm::normalize(glm::vec3{-1.0f});
	for (const Vertex &vertex : uncooked->Vertices())
	{
		CAPTURE(vertex.pos);
		if (vertex.pos == glm::vec3{0.0f})
			CHECK(glm::length(vertex.normal - origin) < 1e-6f);

		// The cook keeps positions as floats and stores normals in 16 bits.
		const auto match = std::ranges::find(cooked->Vertices(), vertex.pos, &Vertex::pos);
		REQUIRE(match != cooked->Vertices().end());
		CHECK(glm::length(match->normal - vertex.normal) < 1e-4f);
	}
}


TEST_CASE("Model: primitives sharing their vertices have normals made across them, cooked or not")
{
	// The tetrahedron split by material in two, its faces two each, over one POSITION accessor, so
	// each corner's faces lie in both.
	const std::string text = R"({"asset": {"version": "2.0"}, "nodes": [{"mesh": 0}],
		"scenes": [{"nodes": [0]}], "scene": 0, "materials": [{}, {}],
		"buffers": [{"byteLength": 72, "uri": "data:application/octet-stream;base64,)"
	                         "AAAAAAAAAAAAAAAAAACAPwAAAAAAAAAAAAAAAAAAgD8AAAAAAAAAAAAAAAAA"
	                         "AIA/AAACAAEAAAABAAMAAAADAAIAAQACAAMA"
	                         R"("}],
		"bufferViews": [{"buffer": 0, "byteLength": 48},
			{"buffer": 0, "byteOffset": 48, "byteLength": 12},
			{"buffer": 0, "byteOffset": 60, "byteLength": 12}],
		"accessors": [
			{"bufferView": 0, "componentType": 5126, "count": 4, "type": "VEC3",
				"min": [0, 0, 0], "max": [1, 1, 1]},
			{"bufferView": 1, "componentType": 5123, "count": 6, "type": "SCALAR"},
			{"bufferView": 2, "componentType": 5123, "count": 6, "type": "SCALAR"}],
		"meshes": [{"primitives": [{"attributes": {"POSITION": 0}, "indices": 1, "material": 0},
			{"attributes": {"POSITION": 0}, "indices": 2, "material": 1}]}]})";
	std::vector<std::byte> bytes(text.size());
	std::memcpy(bytes.data(), text.data(), text.size());
	const auto source = Geometry::GltfFile::Parse(bytes, "split.gltf");
	const auto uncooked = OnlyMesh(*source);
	const auto cooked =
	    OnlyMesh(*Geometry::GltfFile::Parse(Geometry::CookModel(*source, {}, "key"), "split.glb"));
	REQUIRE(uncooked->Vertices().size() == 4);

	// The origin's normal is its three faces', two in one primitive and one in the other.
	const auto origin = std::ranges::find(uncooked->Vertices(), glm::vec3{0.0f}, &Vertex::pos);
	REQUIRE(origin != uncooked->Vertices().end());
	CHECK(glm::length(origin->normal - glm::normalize(glm::vec3{-1.0f})) < 1e-6f);

	// The cook keeps each primitive's vertices apart, and stores normals in 16 bits.
	REQUIRE(cooked->Vertices().size() == 8);
	for (const Vertex &vertex : cooked->Vertices())
	{
		CAPTURE(vertex.pos);
		const auto match = std::ranges::find(uncooked->Vertices(), vertex.pos, &Vertex::pos);
		REQUIRE(match != uncooked->Vertices().end());
		CHECK(glm::length(match->normal - vertex.normal) < 1e-4f);
	}
}


TEST_CASE(
    "Model: a texture coordinate set one primitive lacks reads as zeros there, cooked or not, and the "
    "stream table's alignment is the shader's")
{
	// Two primitives, the first with texture coordinates from 0.25 to 0.75, the second with none.
	const std::string gltf =
	    R"({"asset": {"version": "2.0"}, "buffers": [{"byteLength": 96, )"
	    R"("uri": "data:application/octet-stream;base64,)"
	    R"(AAAAAAAAAAAAAAAAAACAPwAAAAAAAAAAAAAAAAAAgD8AAAAAAAAAQAAAAAAAAAAA)"
	    R"(AABAQAAAAAAAAAAAAAAAQAAAgD8AAAAAAACAPgAAgD4AAEA/AACAPgAAgD4AAEA/"}], )"
	    R"("bufferViews": [{"buffer": 0, "byteOffset": 0, "byteLength": 36}, {"buffer": 0, )"
	    R"("byteOffset": 36, "byteLength": 36}, {"buffer": 0, "byteOffset": 72, )"
	    R"("byteLength": 24}], "accessors": [{"bufferView": 0, "componentType": 5126, )"
	    R"("count": 3, "type": "VEC3"}, {"bufferView": 1, "componentType": 5126, "count": 3, )"
	    R"("type": "VEC3"}, {"bufferView": 2, "componentType": 5126, "count": 3, )"
	    R"("type": "VEC2"}], "meshes": [{"primitives": [{"attributes": {"POSITION": 0, )"
	    R"("TEXCOORD_0": 2}}, {"attributes": {"POSITION": 1}}]}], "nodes": [{"mesh": 0}], )"
	    R"("scenes": [{"nodes": [0]}], "scene": 0})";
	const auto bytes = std::as_bytes(std::span{gltf});
	const auto source = Geometry::GltfFile::Parse(bytes, "missing-uv.gltf");
	const auto cooked =
	    Geometry::GltfFile::Parse(Geometry::CookModel(*source, {}, "key"), "missing-uv.glb");
	for (const auto &model :
	     {Model::FromGltf(*source, 0, 0, "missing-uv.gltf"),
	      Model::FromGltf(*cooked, 0, 0, "missing-uv.glb")})
	{
		REQUIRE(model->TexCoordSets().size() == 1);
		const VertexSetStream &set = model->TexCoordSets()[0];
		REQUIRE(set.values.size() == 12);
		const auto at = [&](std::size_t vertex)
		{
			return glm::vec2{set.dequant.x, set.dequant.y} +
			       (glm::vec2{set.dequant.z, set.dequant.w} *
			        glm::vec2{set.values[vertex * 2], set.values[(vertex * 2) + 1]});
		};
		CHECK(at(0).x == doctest::Approx(0.25f).epsilon(1e-4));
		CHECK(at(1).x == doctest::Approx(0.75f).epsilon(1e-4));
		for (std::size_t vertex = 3; vertex < 6; ++vertex)
			CHECK(at(vertex) == glm::vec2{0.0f});
	}

	CHECK(IsStreamTableAligned(0));
	CHECK(IsStreamTableAligned(kStreamTableAlignment * 3));
	CHECK_FALSE(IsStreamTableAligned(kStreamTableAlignment / 2));
	CHECK_FALSE(IsStreamTableAligned(kStreamTableAlignment + 4));
}


TEST_CASE("Model: the generated figure is a model a mesh, posed by one rig, each skin its own range")
{
	const auto bytes =
	    ReadFile(std::filesystem::path{JETTISON_COOKED_CONTENT_DIR} / "models/characters/figure.glb");
	const auto file = Geometry::GltfFile::Parse(bytes, "figure.glb");
	const std::unique_ptr<ModelSet> set = ModelSet::FromGltf(*file);
	REQUIRE(set->meshes.size() == 3);
	for (const std::unique_ptr<Model> &pModel : set->meshes)
	{
		REQUIRE(pModel != nullptr);
		CHECK(pModel->m_vertexCount == pModel->Vertices().size());
	}
	CHECK(set->Mesh(3) == nullptr);
	CHECK(set->meshes[0]->Name() == "figure.glb#0");

	// The body and the head have skins of their own, two joints and one; the visor has none, and is
	// placed by its node, the neck's child, which the clip moves.
	const Animation::Rig rig = Animation::ReadGltfRig(*file);
	REQUIRE(rig.meshes.size() == 3);
	std::vector<Animation::MeshPose> poses;
	rig.EvaluatePose("Sway", 0.5f, poses);
	REQUIRE(poses.size() == 3);
	std::vector<std::size_t> joints;
	joints.reserve(poses.size());
	for (const Animation::MeshPose &pose : poses)
		joints.push_back(pose.jointMatrices.size());
	std::ranges::sort(joints);
	CHECK(joints == std::vector<std::size_t>{0, 1, 2});

	// A draw for each mesh node, as CollectDraws makes them: the deform pass takes the skinned ones in
	// draw order, each its joints and every vertex of its model, one after another.
	std::vector<SceneDrawCommand> draws;
	for (std::size_t part = 0; part < poses.size(); ++part)
	{
		SceneDrawCommand draw;
		draw.model = set->Mesh(poses[part].mesh);
		draw.part = static_cast<std::uint32_t>(part);
		draw.pose = &poses[part];
		draws.push_back(draw);
	}
	std::vector<DeformRange> ranges;
	std::vector<glm::mat4> palette{glm::mat4{1.0f}};
	const std::uint32_t vertices = PlanDeforms(draws, ranges, palette);
	REQUIRE(ranges.size() == 3);
	std::uint32_t joint = 1;
	std::uint32_t vertex = 0;
	for (std::size_t part = 0; part < draws.size(); ++part)
	{
		CAPTURE(part);
		const DeformRange &range = ranges[part];
		if (poses[part].jointMatrices.empty())
		{
			CHECK(range.vertices == 0);
			CHECK(range.model == nullptr);
			CHECK(PackInstance(draws[part], range, 0, 0).skin.y == 0u);
			continue;
		}
		CHECK(range.model == draws[part].model);
		CHECK(range.firstJoint == joint);
		CHECK(range.firstVertex == vertex);
		CHECK(range.vertices == draws[part].model->m_vertexCount);
		CHECK(palette[range.firstJoint] == poses[part].jointMatrices[0]);
		const GpuInstance instance = PackInstance(draws[part], range, 0, 0);
		CHECK(instance.skin.x == vertex);
		CHECK(instance.skin.y == 1u);
		joint += static_cast<std::uint32_t>(poses[part].jointMatrices.size());
		vertex += range.vertices;
	}
	CHECK(vertices == vertex);
	CHECK(palette.size() == joint);

	// A pose of fewer joints than the model's vertices name, as the rig before a reload leaves for a
	// frame, is drawn at rest rather than read past its palette.
	const auto body = static_cast<std::size_t>(
	    std::ranges::find_if(
	        poses, [](const Animation::MeshPose &pose) { return pose.jointMatrices.size() == 2; }) -
	    poses.begin());
	REQUIRE(body < poses.size());
	Animation::MeshPose shortPose = poses[body];
	REQUIRE(shortPose.jointMatrices.size() == 2);
	shortPose.jointMatrices.pop_back();
	SceneDrawCommand stale = draws[body];
	stale.pose = &shortPose;
	std::vector<glm::mat4> restPalette;
	CHECK(PlanDeforms({stale}, ranges, restPalette) == 0);
	CHECK(ranges[0].vertices == 0);
	CHECK(restPalette.empty());

	// Past what every device dispatches for a draw, or binds for the frame's deformed vertices, a draw
	// is drawn at rest too; one within takes its share.
	const auto owned = std::ranges::find_if(
	    set->meshes,
	    [&](const std::unique_ptr<Model> &pModel) { return pModel.get() == draws[body].model; });
	REQUIRE(owned != set->meshes.end());
	Model &model = **owned;
	model.m_vertexCount = kMaxDeformDrawVertices + 1;
	CHECK(PlanDeforms({draws[body]}, ranges, restPalette) == 0);
	model.m_vertexCount = kMaxDeformDrawVertices;
	restPalette.clear();
	CHECK(PlanDeforms({draws[body], draws[body]}, ranges, restPalette) == kMaxDeformDrawVertices);
	CHECK(ranges[0].vertices == kMaxDeformDrawVertices);
	CHECK(ranges[1].vertices == 0);
	CHECK(std::uint64_t{kMaxDeformedVertices} * sizeof(GpuDeformedVertex) <= kMinStorageBufferRange);
}


TEST_CASE("Model: a frame buffer doubles as it grows, but not past what a storage binding reaches")
{
	CHECK(GrownCapacity(0, 24) == 32);
	CHECK(GrownCapacity(64, 100) == 128);
	CHECK(GrownCapacity(128, 100) == 128);

	// Five million deformed vertices grown from one: doubling would reach 24 x 2^23 bytes, past every
	// device's least range of 2^27, though the bytes asked for fit within it.
	CHECK(GrownCapacity(24, 120'000'000) == kMinStorageBufferRange);
	CHECK(GrownCapacity(24, kMinStorageBufferRange + 1) == std::uint64_t{24} << 23);

	// Past what doubling can reach, the size asked for, not a wrapped one or a loop without end.
	const std::uint64_t most = std::numeric_limits<std::uint64_t>::max();
	CHECK(GrownCapacity(3, most) == most);
}


TEST_CASE("Model: a cooked model draws its meshlets only from the page file of its own mount and cook")
{
	const std::filesystem::path cooked{JETTISON_COOKED_CONTENT_DIR};
	const std::filesystem::path directory = std::filesystem::temp_directory_path() /
	                                        ("jettison-meshlet-pair-tests-" + std::to_string(getpid()));
	std::filesystem::remove_all(directory);
	const auto put =
	    [&](const std::string &mount, const std::string &name, const std::vector<std::byte> &bytes)
	{
		std::filesystem::create_directories(directory / mount / "models");
		std::ofstream stream{directory / mount / "models" / name, std::ios::binary};
		stream.write(
		    reinterpret_cast<const char *>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
	};
	const std::vector<std::byte> glb = ReadFile(cooked / "models/crate.glb");
	const std::vector<std::byte> pages = ReadFile(cooked / "models/crate.meshlets");
	const auto meshlets = [&]
	{
		Vfs::FileSystem files;
		files.AddMount({"base", directory / "base", false});
		files.AddMount({"mod", directory / "mod", false});
		const auto top = files.Read("models/crate.glb");
		REQUIRE(top);
		return ReadModelMeshlets(files, *Geometry::GltfFile::Parse(*top, "models/crate.glb"));
	};

	// The cooked pair in one mount: every page decoded, at its place in the pool.
	put("base", "crate.glb", glb);
	put("base", "crate.meshlets", pages);
	std::filesystem::create_directories(directory / "mod");
	{
		const auto pMeshlets = meshlets();
		REQUIRE(pMeshlets != nullptr);
		CHECK_FALSE(pMeshlets->file.parts.empty());
		CHECK(pMeshlets->file.pageData.empty());
		CHECK(pMeshlets->pages.size() == pMeshlets->file.pages.size() * Geometry::kMeshletPageBytes);
		const Geometry::MeshletFile file = Geometry::ReadMeshletFile(pages, "crate.meshlets");
		const std::vector<std::byte> last =
		    Geometry::DecodeMeshletPage(file, file.pages.size() - 1, "crate");
		CHECK(
		    std::equal(
		        last.begin(), last.end(),
		        pMeshlets->pages.begin() + static_cast<std::ptrdiff_t>(
		                                       (file.pages.size() - 1) * Geometry::kMeshletPageBytes)));
	}

	// A mod's uncooked GLB over the cooked base draws indexed, and so does a mod's cooked one whose
	// page file is the base's alone.
	put("mod", "crate.glb", ReadContent("models/crate.glb"));
	CHECK(meshlets() == nullptr);
	put("mod", "crate.glb", glb);
	CHECK(meshlets() == nullptr);

	// A page file beside it of another cook, or of another model under its key, or cut short.
	Geometry::MeshletFile other = Geometry::ReadMeshletFile(pages, "crate.meshlets");
	other.cookKey += "-other";
	put("mod", "crate.meshlets", Geometry::WriteMeshletFile(other, "crate.meshlets"));
	CHECK(meshlets() == nullptr);
	Geometry::MeshletFile rock = Geometry::ReadMeshletFile(
	    ReadFile(cooked / "models/asteroids/asteroid-small.meshlets"), "asteroid-small.meshlets");
	rock.cookKey = Geometry::GltfFile::Parse(glb, "crate.glb")->CookKey();
	put("mod", "crate.meshlets", Geometry::WriteMeshletFile(rock, "crate.meshlets"));
	CHECK(meshlets() == nullptr);
	put("mod", "crate.meshlets", std::vector<std::byte>(pages.begin(), pages.begin() + 40));
	CHECK(meshlets() == nullptr);

	// The mod's own pair.
	put("mod", "crate.meshlets", pages);
	CHECK(meshlets() != nullptr);
	std::filesystem::remove_all(directory);
}
