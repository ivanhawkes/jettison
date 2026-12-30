#include "vulkan/Model.h"

#include <glm/gtc/matrix_transform.hpp>

#include <jettison/animation/Components.h>
#include <jettison/animation/Rig.h>
#include <jettison/animation/RigLoader.h>
#include <jettison/core/Bytes.h>
#include <jettison/core/File.h>
#include <jettison/geometry/Cook.h>
#include <jettison/geometry/GltfFile.h>
#include <jettison/geometry/Meshlets.h>
#include <jettison/geometry/Tree.h>
#include <jettison/jobs/IoWorker.h>
#include <jettison/render/Culling.h>
#include <jettison/render/FrameData.h>
#include <jettison/render/MeshletCull.h>
#include <jettison/resource/ResourceManager.h>
#include <jettison/vfs/FileSystem.h>

#include <jettison/test/Checks.h>
#include <jettison/test/Glb.h>
#include <jettison/test/Scratch.h>
#include <jettison/test/TreeSource.h>

#include <doctest/doctest.h>
#include <fastgltf/core.hpp>
#include <fastgltf/glm_element_traits.hpp>
#include <fastgltf/tools.hpp>

#include <unistd.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <limits>
#include <memory>
#include <ranges>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

#include "vulkan/PlantRenderer.h"
#include "vulkan/SceneDraws.h"

using namespace Jettison;
using namespace Jettison::Render;

namespace
{
std::vector<std::byte> ReadContent(const std::filesystem::path &relative)
{
	return Core::ReadFile(std::filesystem::path{JETTISON_TEST_CONTENT_DIR} / relative);
}


template <typename T> T At(const std::vector<std::byte> &bytes, std::size_t offset)
{
	REQUIRE(offset + sizeof(T) <= bytes.size());
	T value{};
	std::memcpy(&value, bytes.data() + offset, sizeof value);
	return value;
}


// A triangle by its corners' positions, turned to start at its least corner, so the same triangle
// read from two lists compares equal and keeps its winding.
using Corners = std::array<glm::vec3, 3>;

Corners Canonical(Corners corners)
{
	const auto less = [](const glm::vec3 &a, const glm::vec3 &b)
	{ return std::tie(a.x, a.y, a.z) < std::tie(b.x, b.y, b.z); };
	const auto first = std::ranges::min_element(corners, less);
	std::ranges::rotate(corners, first);
	return corners;
}


bool CornersLess(const Corners &a, const Corners &b)
{
	for (std::size_t corner = 0; corner < a.size(); ++corner)
	{
		const auto left = std::tie(a[corner].x, a[corner].y, a[corner].z);
		const auto right = std::tie(b[corner].x, b[corner].y, b[corner].z);
		if (left != right)
			return left < right;
	}
	return false;
}


// The model of a file of one mesh.
std::unique_ptr<Model> OnlyMesh(const Geometry::GltfFile &file)
{
	std::unique_ptr<ModelSet> set = ModelSet::FromGltf(file);
	REQUIRE(set->meshes.size() == 1);
	REQUIRE(set->meshes.front() != nullptr);
	return std::move(set->meshes.front());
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
	Core::AppendLittleEndian(glb, 0x46546c67, 4); // "glTF"
	Core::AppendLittleEndian(glb, 2, 4);
	Core::AppendLittleEndian(
	    glb, static_cast<std::uint32_t>(12 + 8 + json.size() + 8 + binary.size()), 4);
	Core::AppendLittleEndian(glb, static_cast<std::uint32_t>(json.size()), 4);
	Core::AppendLittleEndian(glb, 0x4e4f534a, 4); // "JSON"
	for (const char ch : json)
		glb.push_back(static_cast<std::byte>(ch));
	Core::AppendLittleEndian(glb, static_cast<std::uint32_t>(binary.size()), 4);
	Core::AppendLittleEndian(glb, 0x004e4942, 4); // "BIN"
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
		    Resource::DerivedLoader<ModelSet, Geometry::GltfFile>{
		        [](const Geometry::GltfFile &file, std::string_view)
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
			const auto parse = manager.Load<Geometry::GltfFile>(path);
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
		const auto parse = manager.Load<Geometry::GltfFile>("models/crate.glb");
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
		    {sides, {}, {}, {}}, {"materials/props/crate-frame.material.yaml", {}, {}, {}}};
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

	// Every mesh of a file binds its own: the cooked figure's three, each the copy its glTF's colours
	// filled beside it.
	const auto figure = Geometry::GltfFile::Parse(
	    Core::ReadFile(
	        std::filesystem::path{JETTISON_COOKED_CONTENT_DIR} / "models/characters/figure.glb"),
	    "figure.glb");
	const std::unique_ptr<ModelSet> set = ModelSet::FromGltf(*figure);
	REQUIRE(set->meshes.size() == 3);
	const char *bound[] = {
	    "models/characters/figure--figure-cloth.material.yaml",
	    "models/characters/figure--figure-skin.material.yaml",
	    "models/characters/figure--figure-visor.material.yaml"};
	for (std::size_t mesh = 0; mesh < set->meshes.size(); ++mesh)
	{
		REQUIRE(set->meshes[mesh] != nullptr);
		CHECK(set->meshes[mesh]->m_primitives[0].material == bound[mesh]);
	}
}


TEST_CASE(
    "Model: what hangs free of a garment is posed by a joint of its own, and the rest by the skin")
{
	const auto file = Geometry::GltfFile::Parse(
	    Core::ReadFile(
	        std::filesystem::path{JETTISON_COOKED_CONTENT_DIR} / "models/person-in-coat.glb"),
	    "person-in-coat.glb");
	const std::unique_ptr<ModelSet> set = ModelSet::FromGltf(*file);
	std::size_t garments = 0;
	for (std::size_t mesh = 0; mesh < set->meshes.size(); ++mesh)
	{
		const Geometry::Garment *pGarment = file->GarmentOf(mesh);
		const Model &model = *set->meshes[mesh];
		const std::size_t skin = 18;
		CHECK(model.m_skinJoints == skin + (pGarment != nullptr ? pGarment->vertices.size() : 0));
		if (pGarment == nullptr)
			continue;
		++garments;
		std::size_t own = 0;
		for (const Vertex &vertex : model.Vertices())
		{
			const auto joint = pGarment->JointAt(vertex.pos);
			if (joint)
			{
				++own;
				CHECK(vertex.joints == glm::uvec4{*joint, 0, 0, 0});
				CHECK(vertex.weights == glm::vec4{1.0f, 0.0f, 0.0f, 0.0f});
			}
			else
				CHECK(glm::all(glm::lessThan(vertex.joints, glm::uvec4{skin})));
		}
		CHECK(own >= pGarment->freeVertices);
	}
	CHECK(garments == 1);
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


TEST_CASE("Model: a primitive's tangents are read into its vertices, zero where it has none")
{
	// A triangle of three positions and, in the second case, a tangent each (xyz and the sign).
	const auto read = [](std::string_view attributes)
	{
		const std::string text = std::string{R"({"asset": {"version": "2.0"}, "nodes": [{"mesh": 0}],
			"buffers": [{"byteLength": 84, "uri": "data:application/octet-stream;base64,)"} +
		                         "AAAAAAAAAAAAAAAAAACAPwAAAAAAAAAAAAAAAAAAgD8AAAAAAACAPwAAAAAAAAAAAACAP"
		                         "wAAAAAAAIA/AAAAAAAAgL8AAAAAAAAAAAAAgD8AAIA/" +
		                         R"("}],
			"bufferViews": [{"buffer": 0, "byteLength": 84}],
			"accessors": [
				{"bufferView": 0, "componentType": 5126, "count": 3, "type": "VEC3"},
				{"bufferView": 0, "byteOffset": 36, "componentType": 5126, "count": 3, "type": "VEC4"}],
			"meshes": [{"primitives": [{"attributes": {)" +
		                         std::string{attributes} + "}}]}]}";
		std::vector<std::byte> bytes(text.size());
		std::memcpy(bytes.data(), text.data(), text.size());
		return OnlyMesh(*Geometry::GltfFile::Parse(bytes, "tangents.gltf"));
	};
	const auto tangented = read(R"("POSITION": 0, "TANGENT": 1)");
	REQUIRE(tangented->Vertices().size() == 3);
	CHECK(tangented->Vertices()[0].tangent == glm::vec4{1.0f, 0.0f, 0.0f, 1.0f});
	CHECK(tangented->Vertices()[1].tangent == glm::vec4{0.0f, 1.0f, 0.0f, -1.0f});
	CHECK(tangented->Vertices()[2].tangent == glm::vec4{0.0f, 0.0f, 1.0f, 1.0f});
	const auto plain = read(R"("POSITION": 0)");
	REQUIRE(plain->Vertices().size() == 3);
	for (const Vertex &vertex : plain->Vertices())
		CHECK(vertex.tangent == glm::vec4{0.0f});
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
	    Core::ReadFile(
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

TEST_CASE("Model: its levels laid out coarsest first, each count of them a run from the start")
{
	const auto file = Geometry::GltfFile::Parse(
	    Core::ReadFile(
	        std::filesystem::path{JETTISON_COOKED_CONTENT_DIR} / "models/asteroids/asteroid-large.glb"),
	    "asteroid-large.glb");
	const auto model = OnlyMesh(*file);
	REQUIRE(model->m_lods.size() == 5);
	const std::vector<std::uint64_t> &bytes = model->LevelBytes();
	REQUIRE(bytes.size() == 5);

	// Each level's indices follow the coarser ones', so its first is where theirs end.
	std::uint32_t next = 0;
	for (const ModelLod &lod : std::views::reverse(model->m_lods))
		for (std::uint32_t primitive = 0; primitive < lod.primitiveCount; ++primitive)
		{
			const ModelPrimitive &laid = model->m_primitives[lod.firstPrimitive + primitive];
			CHECK(laid.firstIndex == next);
			next += laid.indexCount;
		}

	// The levels share their vertices, which the coarser name few of: the coarsest's buffers are a
	// small part of the whole, and every count of levels takes more than the one before.
	CHECK(bytes.front() * 8 < bytes.back());
	CHECK(std::ranges::is_sorted(bytes));
	CHECK(std::ranges::adjacent_find(bytes) == bytes.end());

	// The whole is every vertex, index and set: what the buffers held before the levels were split.
	const std::uint64_t vertices = std::uint64_t{sizeof(Vertex)} * model->Vertices().size();
	CHECK(bytes.back() > vertices + (std::uint64_t{next} * sizeof(std::uint32_t)));
	CHECK(model->LevelsLoaded() == 0);

	// A shape's levels are their own vertices, the coarsest's first.
	const auto at = [](float x, float y, float z)
	{
		Vertex vertex{};
		vertex.pos = {x, y, z};
		return vertex;
	};
	std::vector<Model::MeshLevel> levels(2);
	levels[0].vertices = {
	    at(0.0f, 0.0f, 0.0f), at(1.0f, 0.0f, 0.0f), at(0.0f, 1.0f, 0.0f), at(1.0f, 1.0f, 0.0f)};
	levels[0].texCoords.resize(4);
	levels[0].indices = {0, 1, 2, 2, 1, 3};
	levels[1].vertices = {at(2.0f, 0.0f, 0.0f), at(0.0f, 2.0f, 0.0f), at(0.0f, 0.0f, 2.0f)};
	levels[1].texCoords.resize(3);
	levels[1].indices = {2, 0, 1};
	levels[1].error = 0.5f;
	const auto shape = Model::FromMeshes(std::move(levels), glm::vec3{1.0f}, "shape");
	REQUIRE(shape->Vertices().size() == 7);
	CHECK(shape->Vertices()[0].pos == glm::vec3{0.0f, 0.0f, 2.0f});
	CHECK(shape->Vertices()[1].pos == glm::vec3{2.0f, 0.0f, 0.0f});
	CHECK(shape->Vertices()[3].pos == glm::vec3{0.0f, 0.0f, 0.0f});
	CHECK(shape->m_primitives[1].firstIndex == 0);
	CHECK(shape->m_primitives[0].firstIndex == 3);
	CHECK(shape->TexCoordSets().front().values.size() == 14);
}


TEST_CASE("Model: a set's density is the fewest coordinates a unit spans as a device reads them")
{
	const auto at = [](float x, float y)
	{
		Vertex vertex{};
		vertex.pos = {x, y, 0.0f};
		return vertex;
	};

	// A 2 by 1 quad its coordinates span 0 to 1 each way: half a coordinate a unit along x, one along
	// y, read by the half. Then a sliver, which says nothing of the surface.
	std::vector<Model::MeshLevel> levels(1);
	levels[0].vertices = {at(0.0f, 0.0f), at(2.0f, 0.0f), at(2.0f, 1.0f), at(0.0f, 1.0f),
	                      at(0.0f, 0.0f), at(4.0f, 0.0f), at(2.0f, 1e-7f)};
	levels[0].texCoords = {{0.0f, 0.0f}, {1.0f, 0.0f}, {1.0f, 1.0f},  {0.0f, 1.0f},
	                       {0.0f, 0.0f}, {0.0f, 0.0f}, {0.0f, 0.001f}};
	levels[0].indices = {0, 1, 2, 0, 2, 3, 4, 5, 6};
	const auto quad = Model::FromMeshes(std::move(levels), glm::vec3{1.0f}, "quad");
	REQUIRE(quad->m_texCoordDensity.size() == 1);
	CHECK(quad->m_texCoordDensity[0] == doctest::Approx(0.5f));

	// Coordinates squashed to a line are read by its length over the anisotropy; and ones that meet at
	// a point by the finest level.
	const auto single = [&](std::vector<glm::vec2> texCoords)
	{
		std::vector<Model::MeshLevel> one(1);
		one[0].vertices = {at(0.0f, 0.0f), at(1.0f, 0.0f), at(0.0f, 1.0f)};
		one[0].texCoords = std::move(texCoords);
		one[0].indices = {0, 1, 2};
		return Model::FromMeshes(std::move(one), glm::vec3{1.0f}, "triangle")->m_texCoordDensity[0];
	};
	CHECK(
	    single({{0.0f, 0.0f}, {1.0f, 0.0f}, {0.0f, 0.0f}}) ==
	    doctest::Approx(1.0f / (std::sqrt(2.0f) * kMaterialAnisotropy)));
	CHECK(single({{0.5f, 0.5f}, {0.5f, 0.5f}, {0.5f, 0.5f}}) == 0.0f);
}


TEST_CASE("PlanDeforms: past the most, the farthest deform coarser levels, then are drawn at rest")
{
	// A shape of two levels, laid out coarsest first: its finest level names all seven vertices, its
	// coarsest the first three.
	const auto at = [](float x, float y, float z)
	{
		Vertex vertex{};
		vertex.pos = {x, y, z};
		return vertex;
	};
	std::vector<Model::MeshLevel> levels(2);
	levels[0].vertices = {
	    at(0.0f, 0.0f, 0.0f), at(1.0f, 0.0f, 0.0f), at(0.0f, 1.0f, 0.0f), at(1.0f, 1.0f, 0.0f)};
	levels[0].texCoords.resize(4);
	levels[0].indices = {0, 1, 2, 2, 1, 3};
	levels[1].vertices = {at(2.0f, 0.0f, 0.0f), at(0.0f, 2.0f, 0.0f), at(0.0f, 0.0f, 2.0f)};
	levels[1].texCoords.resize(3);
	levels[1].indices = {2, 0, 1};
	levels[1].error = 0.5f;
	const auto shape = Model::FromMeshes(std::move(levels), glm::vec3{1.0f}, "shape");
	shape->m_skinJoints = 1;
	REQUIRE(shape->DrawnVertices(0) == 7);
	REQUIRE(shape->DrawnVertices(1) == 3);

	// Three skinned draws of it, 10, 20 and 30 m away, the farthest first in draw order.
	Animation::MeshPose pose;
	pose.jointMatrices = {glm::mat4{1.0f}};
	std::vector<SceneDrawCommand> draws(3);
	for (std::size_t index = 0; index < draws.size(); ++index)
	{
		draws[index].model = shape.get();
		draws[index].pose = &pose;
		draws[index].bounds.centre = {0.0, 0.0, 30.0 - (10.0 * static_cast<double>(index))};
	}
	std::vector<DeformRange> ranges;
	std::vector<glm::mat4> palette;
	std::vector<std::uint32_t> lods;
	const auto plan = [&](std::uint32_t most)
	{
		lods.assign(draws.size(), 0);
		palette.clear();
		return PlanDeforms(draws, lods, most, ranges, palette);
	};

	// Room for each at its level.
	CHECK(plan(21) == 21);
	CHECK(lods == std::vector<std::uint32_t>{0, 0, 0});
	CHECK(
	    std::ranges::none_of(
	        ranges, [](const DeformRange &range) { return range.giveWay != DeformGiveWay::None; }));

	// The farthest goes coarser, its level with it, and keeps its place.
	CHECK(plan(17) == 17);
	CHECK(lods == std::vector<std::uint32_t>{1, 0, 0});
	CHECK(ranges[0].giveWay == DeformGiveWay::Coarser);
	CHECK(ranges[0].vertices == 3);
	CHECK(ranges[1].firstVertex == 3);
	CHECK(ranges[2].firstVertex == 10);

	// Each goes coarser before any is drawn at rest.
	CHECK(plan(9) == 9);
	CHECK(lods == std::vector<std::uint32_t>{1, 1, 1});

	// Then the farthest is drawn at rest, holding no vertices or joints.
	CHECK(plan(6) == 6);
	CHECK(ranges[0].giveWay == DeformGiveWay::Rest);
	CHECK(ranges[0].vertices == 0);
	CHECK(ranges[0].model == nullptr);
	CHECK(ranges[1].firstVertex == 0);
	CHECK(ranges[1].firstJoint == 0);
	CHECK(ranges[2].firstVertex == 3);
	CHECK(palette.size() == 2);

	// With no room, every one.
	CHECK(plan(0) == 0);
	CHECK(
	    std::ranges::all_of(
	        ranges, [](const DeformRange &range) { return range.giveWay == DeformGiveWay::Rest; }));
	CHECK(palette.empty());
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
	// each corner's faces lie in both, and the second names its attributes in another order.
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
			{"bufferView": 2, "componentType": 5123, "count": 6, "type": "SCALAR"},
			{"bufferView": 0, "componentType": 5126, "count": 4, "type": "VEC2"}],
		"meshes": [{"primitives": [
			{"attributes": {"POSITION": 0, "TEXCOORD_0": 3}, "indices": 1, "material": 0},
			{"attributes": {"TEXCOORD_0": 3, "POSITION": 0}, "indices": 2, "material": 1}]}]})";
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
	const auto bytes = Core::ReadFile(
	    std::filesystem::path{JETTISON_COOKED_CONTENT_DIR} / "models/characters/figure.glb");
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
	const auto plan = [&](const std::vector<SceneDrawCommand> &planned, std::vector<glm::mat4> &joints)
	{
		std::vector<std::uint32_t> lods(planned.size(), 0);
		return PlanDeforms(planned, lods, kMaxDeformedVertices, ranges, joints);
	};
	const std::uint32_t vertices = plan(draws, palette);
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
			CHECK(PackInstance(draws[part], range, 0, 0, 1.0f).skin.y == 0u);
			continue;
		}
		CHECK(range.model == draws[part].model);
		CHECK(range.firstJoint == joint);
		CHECK(range.firstVertex == vertex);
		CHECK(range.vertices == draws[part].model->m_vertexCount);
		CHECK(palette[range.firstJoint] == poses[part].jointMatrices[0]);
		const GpuInstance instance = PackInstance(draws[part], range, 0, 0, 1.0f);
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
	CHECK(plan({stale}, restPalette) == 0);
	CHECK(ranges[0].vertices == 0);
	CHECK(restPalette.empty());

	// Past what every device dispatches for a draw a draw is drawn at rest too, and past what it binds
	// for the frame's deformed vertices the later of two as far gives way, as to the budget; one within
	// takes its share.
	const auto owned = std::ranges::find_if(
	    set->meshes,
	    [&](const std::unique_ptr<Model> &pModel) { return pModel.get() == draws[body].model; });
	REQUIRE(owned != set->meshes.end());
	Model &model = **owned;
	model.m_vertexCount = kMaxDeformDrawVertices + 1;
	CHECK(plan({draws[body]}, restPalette) == 0);
	CHECK(ranges[0].giveWay == DeformGiveWay::None);
	// A draw the dispatch reaches but the buffer does not hold gives way as well.
	model.m_vertexCount = kMaxDeformDrawVertices;
	restPalette.clear();
	CHECK(plan({draws[body]}, restPalette) <= kMaxDeformedVertices);
	CHECK(ranges[0].giveWay != DeformGiveWay::None);
	model.m_vertexCount = kMaxDeformedVertices / 5 * 3;
	restPalette.clear();
	CHECK(plan({draws[body], draws[body]}, restPalette) <= kMaxDeformedVertices);
	CHECK(ranges[0].vertices == kMaxDeformedVertices / 5 * 3);
	CHECK(ranges[1].giveWay != DeformGiveWay::None);
	CHECK(std::uint64_t{kMaxDeformedVertices} * sizeof(GpuDeformedVertex) <= kMinStorageBufferRange);
}


TEST_CASE(
    "Model: the generated figure of authored levels is three meshes, each of fewer joints and shapes")
{
	const auto bytes = Core::ReadFile(
	    std::filesystem::path{JETTISON_COOKED_CONTENT_DIR} / "models/characters/figure-levels.glb");
	const auto file = Geometry::GltfFile::Parse(bytes, "figure-levels.glb");
	const std::unique_ptr<ModelSet> set = ModelSet::FromGltf(*file);
	REQUIRE(set->meshes.size() == 3);

	// One group of the three body nodes, finest first, each a mesh of one level that strays further.
	const auto groups = file->LevelGroups();
	REQUIRE(groups.size() == 1);
	CHECK(groups[0].name == "body");
	REQUIRE(groups[0].errors.size() == 3);
	CHECK(groups[0].errors[0] == 0.0f);
	CHECK(groups[0].errors[1] > 0.0f);
	CHECK(groups[0].errors[2] > groups[0].errors[1]);
	CHECK(groups[0].errors[2] < 1.0f);
	std::vector<std::size_t> shapes;
	std::vector<std::size_t> vertices;
	for (std::size_t level = 0; level < 3; ++level)
	{
		const std::size_t mesh = *file->Asset().nodes[groups[0].nodes[level]].meshIndex;
		CHECK(file->Levels(mesh).size() == 1);
		shapes.push_back(file->TargetNames(mesh).size());
		vertices.push_back(set->meshes[mesh]->m_vertexCount);
	}
	CHECK(shapes == std::vector<std::size_t>{2, 1, 0});
	CHECK(vertices[0] > vertices[1]);
	CHECK(vertices[1] > vertices[2]);

	// Each level's skin holds one joint fewer.
	const Animation::Rig rig = Animation::ReadGltfRig(*file);
	std::vector<Animation::MeshPose> poses;
	rig.EvaluatePose("Sway", 0.5f, poses);
	REQUIRE(poses.size() == 3);
	std::vector<std::size_t> joints;
	joints.reserve(poses.size());
	for (const Animation::MeshPose &pose : poses)
		joints.push_back(pose.jointMatrices.size());
	std::ranges::sort(joints);
	CHECK(joints == std::vector<std::size_t>{1, 2, 3});
}


TEST_CASE(
    "Model: a plant is drawn by its file's authored levels, and by its first mesh where it has none")
{
	const auto bytes = Core::ReadFile(
	    std::filesystem::path{JETTISON_COOKED_CONTENT_DIR} / "models/characters/figure-levels.glb");
	const std::unique_ptr<ModelSet> set =
	    ModelSet::FromGltf(*Geometry::GltfFile::Parse(bytes, "figure-levels.glb"));
	const auto levels = PlantModelLevels(*set);
	REQUIRE(std::ranges::none_of(levels, [](const Model *pModel) { return pModel == nullptr; }));
	CHECK(levels[0]->m_groupLevel == 0);
	CHECK(levels[1]->m_groupLevel == 1);
	CHECK(levels[2]->m_groupLevel == 2);
	CHECK(levels[3] == levels[2]);

	// Meshes of no group, which all say group 0 and level 0.
	for (const std::unique_ptr<Model> &pMesh : set->meshes)
	{
		if (pMesh == nullptr)
			continue;
		pMesh->m_levelGroup = 0;
		pMesh->m_groupLevel = 0;
		pMesh->m_groupLods.clear();
	}
	for (const Model *pModel : PlantModelLevels(*set))
		CHECK(pModel == set->Mesh(0));
}


TEST_CASE("Model: an entity's authored levels draw one at a time, each at the distance it is picked at")
{
	const auto bytes = Core::ReadFile(
	    std::filesystem::path{JETTISON_COOKED_CONTENT_DIR} / "models/characters/figure-levels.glb");
	const auto file = Geometry::GltfFile::Parse(bytes, "figure-levels.glb");
	const std::unique_ptr<ModelSet> set = ModelSet::FromGltf(*file);
	const Animation::Rig rig = Animation::ReadGltfRig(*file);
	std::vector<Animation::MeshPose> poses;
	rig.EvaluatePose("Sway", 0.5f, poses);
	REQUIRE(poses.size() == 3);
	const std::span<const float> errors = file->LevelGroups()[0].errors;

	// The figure's three body nodes as CollectDraws makes them, a surface distance off along -Z, after
	// a draw of the same entity with no model (which the selection passes by) and before another
	// entity's; a pixel a milliradian.
	const LodSelection selection{1000.0, 1.0, 0.1};
	const auto drawsAt = [&](double distance)
	{
		std::vector<SceneDrawCommand> draws;
		draws.reserve(poses.size() + 2);
		SceneDrawCommand bare;
		bare.entity = entt::entity{1};
		draws.push_back(bare);
		for (std::size_t part = 0; part < poses.size(); ++part)
		{
			SceneDrawCommand draw;
			draw.model = set->Mesh(poses[part].mesh);
			draw.entity = entt::entity{1};
			draw.part = static_cast<std::uint32_t>(part);
			draw.pose = &poses[part];
			draw.scale = 1.0;
			const auto radius = double{draw.model->m_bounds.radius};
			draw.bounds = {glm::dvec3{0.0, 0.0, -(distance + radius)}, radius};
			draws.push_back(draw);
		}
		SceneDrawCommand other;
		other.entity = entt::entity{2};
		draws.push_back(other);
		return draws;
	};
	const auto drawnLevel = [&](std::vector<SceneDrawCommand> draws, std::span<const GroupLevel> last,
	                            std::vector<GroupLevel> &chosen)
	{
		SelectAuthoredLevels(draws, selection, last, chosen);
		REQUIRE(draws.size() == 3);
		CHECK(draws[0].model == nullptr);
		CHECK(draws[1].part == kLevelGroupPart);
		CHECK(draws[2].entity == entt::entity{2});
		REQUIRE(chosen.size() == 1);
		return draws[1].model->m_groupLevel;
	};

	// Each level from the distance its error covers a pixel at, the finest nearer than the first.
	std::vector<GroupLevel> chosen;
	const double first = double{errors[1]} * selection.pixelsPerRadian;
	const double second = double{errors[2]} * selection.pixelsPerRadian;
	CHECK(drawnLevel(drawsAt(first * 0.9), {}, chosen) == 0);
	CHECK(drawnLevel(drawsAt(first * 1.1), {}, chosen) == 1);
	CHECK(drawnLevel(drawsAt(second * 1.1), {}, chosen) == 2);
	CHECK(chosen[0].level == 2);

	// Inside the hysteresis band a group keeps the level it had: level 1 a little nearer than its
	// switch, where a group seen for the first time takes level 0.
	const std::vector<GroupLevel> last{{chosen[0].key, 1}};
	CHECK(drawnLevel(drawsAt(first * 0.9), last, chosen) == 1);
	CHECK(drawnLevel(drawsAt(first * 0.9), {}, chosen) == 0);

	// A level whose draw is missing (its node scaled to nothing) gives way to the nearest finer one
	// drawn, not the finest; and where none finer is drawn, to the finest drawn.
	const auto without = [&](double distance, std::uint32_t level)
	{
		std::vector<SceneDrawCommand> draws = drawsAt(distance);
		std::erase_if(
		    draws, [&](const SceneDrawCommand &draw)
		    { return draw.model != nullptr && draw.model->m_groupLevel == level; });
		SelectAuthoredLevels(draws, selection, {}, chosen);
		REQUIRE(draws.size() == 3);
		return draws[1].model->m_groupLevel;
	};
	CHECK(without(first * 1.1, 1) == 0);
	CHECK(chosen[0].level == 1);
	CHECK(without(second * 1.1, 2) == 1);
	CHECK(without(first * 0.9, 0) == 1);

	// Debris, the last of the draws, is of no group whatever its model is, and closes up with the rest.
	std::vector<SceneDrawCommand> thrown = drawsAt(first * 1.1);
	for (const std::uint32_t serial : {7u, 8u})
	{
		SceneDrawCommand piece;
		piece.model = set->Mesh(poses[0].mesh);
		piece.entity = entt::entity{3};
		piece.part = serial;
		piece.debris = true;
		thrown.push_back(piece);
	}
	SelectAuthoredLevels(thrown, selection, {}, chosen);
	REQUIRE(thrown.size() == 5);
	CHECK(chosen.size() == 1);
	CHECK(thrown[2].entity == entt::entity{2});
	CHECK(thrown[3].part == 7);
	CHECK(thrown[4].part == 8);

	// The level its control rigs take is the one drawn: here the group's, which is level 1.
	std::vector<SceneDrawCommand> drawn = drawsAt(first * 1.1);
	SelectAuthoredLevels(drawn, selection, {}, chosen);
	std::vector<EntityLevel> levels;
	FinestDrawnLevels(drawn, levels);
	REQUIRE(levels.size() == 1);
	CHECK(levels[0].entity == entt::entity{1});
	CHECK(levels[0].level == 1);

	// Two still things of one holder have each a level of its own, by its own distance, under keys
	// apart.
	std::vector<SceneDrawCommand> things;
	for (const double distance : {first * 0.9, second * 1.1})
	{
		const std::size_t thing = things.empty() ? 0 : 1;
		for (SceneDrawCommand draw : drawsAt(distance))
			if (draw.model != nullptr)
			{
				draw.part = StillPart(thing, draw.part);
				things.push_back(draw);
			}
	}
	SelectAuthoredLevels(things, selection, {}, chosen);
	REQUIRE(things.size() == 2);
	CHECK(things[0].model->m_groupLevel == 0);
	CHECK(things[1].model->m_groupLevel == 2);
	CHECK(ThingOf(things[0].part) == StillPart(0, 0));
	CHECK(ThingOf(things[1].part) == StillPart(1, 0));
	REQUIRE(chosen.size() == 2);
	CHECK(chosen[0].key == DrawKey(things[0]));
	CHECK(chosen[1].key == DrawKey(things[1]));
	CHECK(chosen[0].key != chosen[1].key);
	FinestDrawnLevels(things, levels);
	CHECK(levels.empty());

	// With two groups drawn, the finer's; by entity, the draws of a lower-numbered one coming later.
	std::vector<SceneDrawCommand> groups = drawsAt(first);
	std::erase_if(groups, [](const SceneDrawCommand &draw) { return draw.model == nullptr; });
	std::ranges::sort(
	    groups, {}, [](const SceneDrawCommand &draw) { return draw.model->m_groupLevel; });
	REQUIRE(groups.size() == 3);
	for (SceneDrawCommand &draw : groups)
		draw.part |= kLevelGroupPart;
	groups[0] = groups[2];
	groups[2].entity = entt::entity{0};
	FinestDrawnLevels(groups, levels);
	REQUIRE(levels.size() == 2);
	CHECK(levels[0].entity == entt::entity{0});
	CHECK(levels[0].level == 2);
	CHECK(levels[1].entity == entt::entity{1});
	CHECK(levels[1].level == 1);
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
	const std::vector<std::byte> glb = Core::ReadFile(cooked / "models/crate.glb");
	const std::vector<std::byte> pages = Core::ReadFile(cooked / "models/crate.meshlets");
	const auto meshlets = [&]
	{
		Vfs::FileSystem files;
		files.AddMount({"base", directory / "base", false});
		files.AddMount({"mod", directory / "mod", false});
		const auto top = files.Read("models/crate.glb");
		REQUIRE(top);
		return ReadModelMeshlets(files, *Geometry::GltfFile::Parse(*top, "models/crate.glb"));
	};

	// The cooked pair in one mount: its pinned pages decoded, and where the rest are read from.
	put("base", "crate.glb", glb);
	put("base", "crate.meshlets", pages);
	std::filesystem::create_directories(directory / "mod");
	{
		const auto pMeshlets = meshlets();
		REQUIRE(pMeshlets != nullptr);
		CHECK_FALSE(pMeshlets->pFile->parts.empty());
		CHECK(pMeshlets->pFile->pageData.empty());
		CHECK(pMeshlets->path == "models/crate.meshlets");
		CHECK(pMeshlets->info.mount == 0);
		const Geometry::MeshletFile file = Geometry::ReadMeshletFile(pages, "crate.meshlets");
		CHECK(pMeshlets->dataOffset == pages.size() - file.pageData.size());
		REQUIRE(pMeshlets->decoded.size() == file.pages.size());
		bool anyPinned = false;
		for (std::size_t page = 0; page < file.pages.size(); ++page)
		{
			CAPTURE(page);
			const bool pinned = IsPinnedMeshletPage(file, page);
			anyPinned = anyPinned || pinned;
			if (pinned)
				CHECK(pMeshlets->decoded[page] == Geometry::DecodeMeshletPage(file, page, "crate"));
			else
				CHECK(pMeshlets->decoded[page].empty());

			// A page read by its range decodes as the whole file's does.
			const Geometry::MeshletPage &entry = file.pages[page];
			const auto first =
			    pages.begin() + static_cast<std::ptrdiff_t>(pMeshlets->dataOffset + entry.offset);
			CHECK(
			    Geometry::DecodeMeshletPage(
			        file, page, std::vector<std::byte>(first, first + entry.size), "crate") ==
			    Geometry::DecodeMeshletPage(file, page, "crate"));
		}
		CHECK(anyPinned);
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
	    Core::ReadFile(cooked / "models/asteroids/asteroid-small.meshlets"), "asteroid-small.meshlets");
	rock.cookKey = Geometry::GltfFile::Parse(glb, "crate.glb")->CookKey();
	put("mod", "crate.meshlets", Geometry::WriteMeshletFile(rock, "crate.meshlets"));
	CHECK(meshlets() == nullptr);
	put("mod", "crate.meshlets", std::vector<std::byte>(pages.begin(), pages.begin() + 40));
	CHECK(meshlets() == nullptr);

	// A page file that cannot be read (a directory in its place) leaves the GLB to draw indexed.
	std::filesystem::remove(directory / "mod" / "models" / "crate.meshlets");
	std::filesystem::create_directories(directory / "mod" / "models" / "crate.meshlets");
	CHECK(meshlets() == nullptr);
	std::filesystem::remove_all(directory / "mod" / "models" / "crate.meshlets");

	// The mod's own pair.
	put("mod", "crate.meshlets", pages);
	CHECK(meshlets() != nullptr);
	std::filesystem::remove_all(directory);
}


TEST_CASE("Model: a cooked model's cut-outs are baked for it alone, by its own mount and cook")
{
	const std::filesystem::path cooked{JETTISON_COOKED_CONTENT_DIR};
	const Jettison::Test::Scratch scratch{"opacity-pair"};
	const std::string glbPath = "models/characters/hair-cards.glb";
	const std::string opacityPath = "models/characters/hair-cards.opacity";
	const std::vector<std::byte> glb = Core::ReadFile(cooked / glbPath);
	const std::vector<std::byte> bakes = Core::ReadFile(cooked / opacityPath);
	scratch.Put("base/" + glbPath, glb);
	scratch.Put("base/" + opacityPath, bakes);
	std::filesystem::create_directories(scratch.Path("mod"));
	const auto read = [&]
	{
		Vfs::FileSystem files;
		files.AddMount({"base", scratch.Path("base"), false});
		files.AddMount({"mod", scratch.Path("mod"), false});
		const auto file = Geometry::GltfFile::Parse(*files.Read(glbPath), glbPath);
		const std::unique_ptr<ModelSet> set = ModelSet::FromGltf(*file);
		ReadModelOpacity(files, *file, *set);
		std::vector<Geometry::OpacityPart> parts;
		for (const std::unique_ptr<Model> &model : set->meshes)
			if (model)
				parts.insert(parts.end(), model->m_opacity.begin(), model->m_opacity.end());
		return parts;
	};
	const Geometry::OpacityFile file = Geometry::ReadOpacityFile(bakes, opacityPath);
	const std::vector<Geometry::OpacityPart> base = read();
	REQUIRE_FALSE(base.empty());
	CHECK(base[0].indices == file.parts.at(0).indices);
	CHECK(base[0].cutOut == CutOutIn(file.parts[0].cutOut, 0));

	// A mod's own model has none of the base's, and its own by its own mount.
	scratch.Put("mod/" + glbPath, glb);
	CHECK(read().empty());
	scratch.Put("mod/" + opacityPath, bakes);
	REQUIRE(read().size() == base.size());
	CHECK(read()[0].cutOut == CutOutIn(file.parts[0].cutOut, 1));

	// One of another cook, of another model under its key, and one cut short.
	Geometry::OpacityFile other = file;
	other.cookKey += "-other";
	scratch.Put("mod/" + opacityPath, Geometry::WriteOpacityFile(other));
	CHECK(read().empty());
	other = file;
	other.parts[0].indices.pop_back();
	scratch.Put("mod/" + opacityPath, Geometry::WriteOpacityFile(other));
	CHECK(read().empty());
	scratch.Put("mod/" + opacityPath, std::vector<std::byte>(bakes.begin(), bakes.begin() + 40));
	CHECK(read().empty());
}


TEST_CASE("Model: a cooked model's page file is read as its head and its pinned pages, never whole")
{
	const std::filesystem::path cooked{JETTISON_COOKED_CONTENT_DIR};
	Vfs::FileSystem files;
	files.AddMount({"base", cooked, false});
	bool anyUnpinned = false;
	std::size_t models = 0;
	for (const std::string &path : files.Enumerate("models"))
	{
		if (!path.ends_with(".meshlets"))
			continue;
		CAPTURE(path);
		const std::string glbPath = path.substr(0, path.size() - 8) + "glb";
		const std::optional<std::vector<std::byte>> glb = files.Read(glbPath);
		REQUIRE(glb);
		const auto model = Geometry::GltfFile::Parse(*glb, glbPath);

		// What the load may read: the head, and the pinned pages (each once).
		const std::vector<std::byte> bytes = Core::ReadFile(cooked / path);
		const Geometry::MeshletFile file = Geometry::ReadMeshletFile(bytes, path);
		std::uint64_t expected = bytes.size() - file.pageData.size();
		for (std::size_t page = 0; page < file.pages.size(); ++page)
			if (IsPinnedMeshletPage(file, page))
				expected += file.pages[page].size;
			else
				anyUnpinned = true;

		const std::uint64_t before = files.BytesRead();
		const auto pMeshlets = ReadModelMeshlets(files, *model);
		REQUIRE(pMeshlets != nullptr);
		CHECK(files.BytesRead() - before == expected);
		CHECK(pMeshlets->dataOffset == bytes.size() - file.pageData.size());
		++models;
	}
	CHECK(models > 1);

	// The streamed pages are in the files, so some of them read less than the whole file.
	CHECK(anyUnpinned);
}


TEST_CASE("Model: a page file replaced since its model was read is refused, not read against its head")
{
	const std::filesystem::path cooked{JETTISON_COOKED_CONTENT_DIR};
	const Jettison::Test::Scratch scratch{"meshlet-recook"};
	const std::vector<std::byte> pages = Core::ReadFile(cooked / "models/crate.meshlets");
	scratch.Put("base/models/crate.glb", Core::ReadFile(cooked / "models/crate.glb"));
	scratch.Put("base/models/crate.meshlets", pages);
	Vfs::FileSystem files;
	files.AddMount({"base", scratch.Path("base"), false});
	const auto glb = Geometry::GltfFile::Parse(*files.Read("models/crate.glb"), "models/crate.glb");
	const auto pMeshlets = ReadModelMeshlets(files, *glb);
	REQUIRE(pMeshlets != nullptr);
	const MeshletGeometry geometry = PackMeshlets(*pMeshlets, *glb, 0);
	REQUIRE(geometry.source != nullptr);
	CHECK_FALSE(ReadMeshletPageSlot(files, *geometry.source, 0).empty());

	// The cook publishes a page file whole, by renaming a new one over it: the same bytes, here.
	scratch.Put("base/models/crate.meshlets.new", pages);
	std::filesystem::rename(
	    scratch.Path("base/models/crate.meshlets.new"), scratch.Path("base/models/crate.meshlets"));
	CHECK(
	    Jettison::Test::Contains(
	        Jettison::Test::Refusal([&] { ReadMeshletPageSlot(files, *geometry.source, 0); }),
	        "has changed since its model was read"));
}


TEST_CASE("Model: each mesh of a model file packs its own parts' tables, and shares the file's head")
{
	const std::filesystem::path cooked{JETTISON_COOKED_CONTENT_DIR};
	Vfs::FileSystem files;
	files.AddMount({"base", cooked, false});
	std::size_t meshesInOne = 0;
	for (const std::string &path : files.Enumerate("models"))
	{
		if (!path.ends_with(".meshlets"))
			continue;
		CAPTURE(path);
		const std::string glbPath = path.substr(0, path.size() - 8) + "glb";
		const auto glb = Geometry::GltfFile::Parse(*files.Read(glbPath), glbPath);
		const auto pMeshlets = ReadModelMeshlets(files, *glb);
		REQUIRE(pMeshlets != nullptr);
		const Geometry::MeshletFile &file = *pMeshlets->pFile;
		const MeshletCullTables whole = MakeMeshletCullTables(file);
		std::size_t meshes = 0;
		for (std::size_t mesh = 0; mesh < glb->Asset().meshes.size(); ++mesh)
		{
			const MeshletGeometry geometry = PackMeshlets(*pMeshlets, *glb, mesh);
			if (geometry.bytes.empty())
				continue;
			++meshes;
			CHECK(geometry.source->pFile == pMeshlets->pFile);

			// Its cull entries are its parts' meshlets', in the file's order, and its groups theirs.
			std::size_t at = 0;
			std::size_t groupAt = 0;
			for (const Geometry::MeshletPart &part : file.parts)
			{
				if (part.mesh != mesh)
					continue;
				for (std::uint32_t index = 0; index < part.meshletCount; ++index)
					CHECK(
					    geometry.map.tables->meshlets.at(at++).sphere ==
					    whole.meshlets[part.firstMeshlet + index].sphere);
				for (std::uint32_t index = 0; index < part.groupCount; ++index)
					CHECK(
					    geometry.map.tables->groups.at(groupAt++).sphere ==
					    whole.groups[part.firstGroup + index].sphere);
			}
			CHECK(at == geometry.map.tables->meshlets.size());
			CHECK(groupAt == geometry.map.tables->groups.size());
		}
		meshesInOne = std::max(meshesInOne, meshes);
	}
	CHECK(meshesInOne > 1);
}


TEST_CASE("a model's meshlets packed for the meshlet stages draw its finest level's triangles")
{
	const std::filesystem::path cooked{JETTISON_COOKED_CONTENT_DIR};
	const std::vector<std::byte> glbBytes =
	    Core::ReadFile(cooked / "models/asteroids/asteroid-small.glb");
	const auto pGlb = Geometry::GltfFile::Parse(glbBytes, "asteroid-small.glb");
	REQUIRE(pGlb);
	ModelMeshlets meshlets;
	meshlets.pFile = std::make_shared<const Geometry::MeshletFile>(Geometry::ReadMeshletFile(
	    Core::ReadFile(cooked / "models/asteroids/asteroid-small.meshlets"),
	    "asteroid-small.meshlets"));
	const Geometry::MeshletFile &file = *meshlets.pFile;

	// The meshlets with their file changed.
	const auto changed = [&](const auto &change)
	{
		Geometry::MeshletFile copy = file;
		change(copy);
		ModelMeshlets with = meshlets;
		with.pFile = std::make_shared<const Geometry::MeshletFile>(std::move(copy));
		return with;
	};
	DecodeMeshletPages(meshlets, "asteroid-small.meshlets", true);
	const MeshletGeometry geometry = PackMeshlets(meshlets, *pGlb, 0);
	const fastgltf::Asset &asset = pGlb->Asset();
	const std::uint32_t finest = pGlb->Levels(0).front().primitiveCount;
	REQUIRE(geometry.primitives.size() == finest);
	const std::vector<std::byte> &bytes = geometry.bytes;
	const auto header = At<GpuMeshletHeader>(bytes, 0);
	CHECK(header.meshletCount == file.meshlets.size());
	CHECK(header.pageCount == geometry.pages.size());
	CHECK(header.pageCount == file.pages.size());
	std::uint32_t groups = 0;
	for (const Geometry::MeshletPart &part : file.parts)
		groups += part.groupCount;

	// The page table, then the feedback: a word a page and a group.
	CHECK(header.feedbackOffset >= header.pageOffset + (header.pageCount * sizeof(GpuMeshletPage)));
	CHECK(
	    bytes.size() == header.feedbackOffset + ((header.pageCount + groups) * sizeof(std::uint32_t)));
	for (const std::vector<std::byte> &page : geometry.pages)
		CHECK(page.size() <= kMeshletSlotBytes);

	// The map: each meshlet's page its draw entry's, and the pages pinned that the file pins; and
	// each page's head, what its slot holds before its data.
	REQUIRE(geometry.map.tables != nullptr);
	REQUIRE(geometry.map.meshletPages.size() == header.meshletCount);
	REQUIRE(geometry.map.pinned.size() == header.pageCount);
	REQUIRE(geometry.source != nullptr);
	CHECK(geometry.source->heads.size() == header.pageCount);
	for (std::uint32_t meshlet = 0; meshlet < header.meshletCount; ++meshlet)
		CHECK(
		    geometry.map.meshletPages[meshlet] ==
		    At<GpuMeshletDraw>(bytes, header.drawOffset + (meshlet * sizeof(GpuMeshletDraw))).page);
	for (std::uint32_t page = 0; page < header.pageCount; ++page)
	{
		CAPTURE(page);
		CHECK(geometry.map.pinned[page] == IsPinnedMeshletPage(file, page));
		const std::vector<std::byte> &head = geometry.source->heads[page];
		CHECK(std::equal(head.begin(), head.end(), geometry.pages[page].begin()));
		CHECK(geometry.pages[page].size() == head.size() + geometry.source->dataBytes[page]);
	}

	// Packed with its pinned pages alone decoded, the others are left to read; with none, the
	// pinned ones it cannot place are refused.
	ModelMeshlets pinnedOnly = meshlets;
	DecodeMeshletPages(pinnedOnly, "asteroid-small.meshlets");
	const MeshletGeometry streamed = PackMeshlets(pinnedOnly, *pGlb, 0);
	CHECK(streamed.bytes == geometry.bytes);
	for (std::uint32_t page = 0; page < header.pageCount; ++page)
		CHECK(
		    streamed.pages[page] ==
		    (geometry.map.pinned[page] ? geometry.pages[page] : std::vector<std::byte>{}));
	ModelMeshlets none = meshlets;
	none.decoded.assign(file.pages.size(), {});
	CHECK_THROWS_WITH_AS(
	    PackMeshlets(none, *pGlb, 0), doctest::Contains("pinned page"), std::runtime_error);

	for (std::uint32_t primitive = 0; primitive < finest; ++primitive)
	{
		CAPTURE(primitive);

		// The finest level's triangles as the GLB has them, and as the stages read the meshlets of
		// that level from the buffer: through each one's draw entry, its page's table and its bytes.
		const fastgltf::Primitive &source = asset.meshes[0].primitives[primitive];
		const auto &positionAccessor = asset.accessors[source.findAttribute("POSITION")->accessorIndex];
		std::vector<glm::vec3> positions(positionAccessor.count);
		fastgltf::iterateAccessorWithIndex<glm::vec3>(
		    asset, positionAccessor,
		    [&](glm::vec3 value, std::size_t index) { positions[index] = value; });
		std::vector<std::uint32_t> indices;
		fastgltf::iterateAccessor<std::uint32_t>(
		    asset, asset.accessors[*source.indicesAccessor],
		    [&](std::uint32_t index) { indices.push_back(index); });
		std::vector<Corners> expected;
		for (std::size_t index = 0; index + 2 < indices.size(); index += 3)
			expected.push_back(Canonical(
			    {positions[indices[index]], positions[indices[index + 1]],
			     positions[indices[index + 2]]}));

		std::vector<Corners> packed;
		const MeshletRange range = geometry.primitives[primitive];
		for (std::uint32_t meshlet = range.firstMeshlet;
		     meshlet < range.firstMeshlet + range.meshletCount; ++meshlet)
		{
			const auto cull =
			    At<GpuMeshletCull>(bytes, header.cullOffset + (meshlet * sizeof(GpuMeshletCull)));
			CHECK(cull.group < groups);
			CHECK((cull.refined == kMeshletNoGroup || cull.refined < groups));
			if (cull.refined != kMeshletNoGroup)
				continue;
			const auto draw =
			    At<GpuMeshletDraw>(bytes, header.drawOffset + (meshlet * sizeof(GpuMeshletDraw)));
			REQUIRE(draw.page < geometry.pages.size());
			const std::vector<std::byte> &page = geometry.pages[draw.page];
			const auto position =
			    At<GpuVertexStream>(page, kMeshletPositionStream * sizeof(GpuVertexStream));
			const auto normal =
			    At<GpuVertexStream>(page, kMeshletNormalStream * sizeof(GpuVertexStream));
			const auto tangent =
			    At<GpuVertexStream>(page, kMeshletTangentStream * sizeof(GpuVertexStream));
			CHECK(position.type == VertexSetStream::Type::Float);
			CHECK(normal.type == VertexSetStream::Type::Snorm16);

			// The cook made the asteroid's tangents, four components in the page.
			CHECK(tangent.type == VertexSetStream::Type::Snorm16);
			CHECK(tangent.components == 4);
			const std::uint32_t vertices = draw.counts & 0xffffu;
			const std::uint32_t triangles = draw.counts >> 16u;
			for (std::uint32_t triangle = 0; triangle < triangles; ++triangle)
			{
				Corners corners{};
				for (std::uint32_t corner = 0; corner < 3; ++corner)
				{
					const auto local = std::to_integer<std::uint32_t>(
					    At<std::byte>(page, draw.triangles + (triangle * 3) + corner));
					REQUIRE(local < vertices);
					corners.at(corner) = At<glm::vec3>(
					    page, position.offset + ((draw.firstVertex + local) * position.stride));
				}
				packed.push_back(Canonical(corners));
			}
		}
		std::ranges::sort(expected, CornersLess);
		std::ranges::sort(packed, CornersLess);
		CHECK(packed.size() == expected.size());
		CHECK(packed == expected);
	}

	// Meshlets past what the mesh stage draws, and a mesh with none.
	const ModelMeshlets larger = changed([](Geometry::MeshletFile &copy)
	                                     { copy.settings.maxVertices = kMeshletMaxVertices * 2; });
	CHECK_THROWS_WITH_AS(
	    PackMeshlets(larger, *pGlb, 0), doctest::Contains("asteroid-small.glb"), std::runtime_error);
	CHECK(PackMeshlets(meshlets, *pGlb, 1).bytes.empty());

	// A set's stream wider than the stages read it (a float9 texture coordinate set) is not drawn.
	const ModelMeshlets wide = changed(
	    [](Geometry::MeshletFile &copy)
	    {
		    for (Geometry::MeshletStream &stream : copy.streams)
			    if (stream.name == "TEXCOORD_0")
				    stream.components = 9;
	    });
	CHECK_THROWS_WITH_AS(
	    PackMeshlets(wide, *pGlb, 0), doctest::Contains("TEXCOORD_0"), std::runtime_error);

	// A page that decodes to less than its meshlets hold is refused, not read past.
	ModelMeshlets cut = meshlets;
	cut.decoded[0].pop_back();
	CHECK_THROWS_WITH_AS(PackMeshlets(cut, *pGlb, 0), doctest::Contains("page 0"), std::runtime_error);
}


TEST_CASE(
    "Models: a tree far off has its parts, each once, with its places and how large its triangles are")
{
	const auto source = Geometry::GltfFile::Parse(Test::MakeTree("far-branch"), "tree.glb");
	const auto raw = Geometry::GltfFile::Parse(Geometry::WriteTree(*source), "tree.glb");
	const auto cooked = Geometry::GltfFile::Parse(Geometry::CookModel(*raw, {}, "key"), "tree.glb");
	const std::unique_ptr<ModelSet> pSet = ModelSet::FromGltf(*cooked);
	REQUIRE(pSet->meshes.size() == 3);
	const Model &far = *pSet->meshes.front();
	REQUIRE(far.m_parts.size() == 2);
	CHECK(far.m_places.size() == 1);
	const Model &branch = *far.m_parts[1];
	REQUIRE(branch.m_places.size() == 2);
	CHECK(branch.m_places[1].at.y == doctest::Approx(Test::kTreeBoneHeight));
	CHECK(branch.m_places[1].scale == doctest::Approx(2.0f));

	CHECK(far.m_pictures == "tree--pictures.material.yaml");

	// Two triangles of half a square metre and one of two.
	CHECK(far.m_grain == doctest::Approx(std::sqrt(2.0f)));
}


TEST_CASE("Model: a finished mesh is bound to the cloth it follows, which is itself not drawn")
{
	const std::vector<std::byte> bytes = Test::GlbWith(
	    Core::ReadFile(
	        std::filesystem::path{JETTISON_TEST_CONTENT_DIR} / "models" / "person-in-coat.glb"),
	    R"("name":"Person","primitives")",
	    R"("extras":{"garment":{"follows":"Coat"}},"name":"Person","primitives")");
	const auto file = Geometry::GltfFile::Parse(bytes, "coat.glb");
	const std::unique_ptr<ModelSet> set = ModelSet::FromGltf(*file);
	CHECK(set->Mesh(0) == nullptr);
	const Model *pPerson = set->Mesh(1);
	REQUIRE(pPerson != nullptr);
	const Geometry::Garment &coat = *file->GarmentOf(0);
	CHECK(pPerson->m_clothJoints == coat.vertices.size());
	CHECK(pPerson->m_clothReach == coat.mark.reach);
	CHECK(pPerson->m_skinJoints == coat.skinJoints + coat.vertices.size());

	// The knees, under the skirt, go with the cloth, and the head, over the held collar, with its bone.
	std::size_t cloth = 0;
	for (const Vertex &vertex : pPerson->Vertices())
	{
		const bool isCloth = vertex.joints.x >= coat.skinJoints;
		if (vertex.pos.y > 1.45f)
			CHECK_FALSE(isCloth);
		if (vertex.pos.y > 0.45f && vertex.pos.y < 0.6f)
			CHECK(isCloth);
		if (!isCloth)
			continue;
		++cloth;
		CHECK(vertex.weights.x + vertex.weights.y + vertex.weights.z == doctest::Approx(1.0f));
		CHECK(std::max({vertex.joints.x, vertex.joints.y, vertex.joints.z}) < pPerson->m_skinJoints);
	}
	CHECK(cloth > 0);
}
