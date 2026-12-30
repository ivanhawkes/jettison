#include <jettison/animation/Garments.h>

#include <doctest/doctest.h>
#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <filesystem>
#include <numbers>
#include <span>
#include <string>
#include <vector>

#include <jettison/animation/ClothFile.h>
#include <jettison/animation/Playback.h>
#include <jettison/animation/RigLoader.h>
#include <jettison/core/File.h>
#include <jettison/geometry/Cook.h>
#include <jettison/geometry/GltfFile.h>
#include <jettison/serialise/Archive.h>
#include <jettison/test/Glb.h>

using namespace Jettison;
using namespace Jettison::Animation;

namespace
{
constexpr float kFrame = 1.0f / 60.0f;

// models/person-in-coat.glb, made in Blender (scripts/make-coat.py): the Blender-made person in a long
// coat whose skirt hangs free from the waist. Cooked, as the engine reads it.
const Rig &CoatRig()
{
	static const Rig rig = []
	{
		const std::vector<std::byte> bytes = Core::ReadFile(
		    std::filesystem::path{JETTISON_TEST_CONTENT_DIR} / "models" / "person-in-coat.glb");
		const auto source = Geometry::GltfFile::Parse(bytes, "coat.glb");
		return ReadGltfRig(
		    *Geometry::GltfFile::Parse(Geometry::CookModel(*source, {}, "key"), "coat.glb"));
	}();
	return rig;
}


Cloth Wool()
{
	return ReadCloth(
	    Core::ReadTextFile(std::filesystem::path{JETTISON_ASSET_SOURCE_DIR} / ClothPath("wool")),
	    "wool");
}


// The wearer of the coat, walked about a frame at a time.
struct Wearer
{
	const Rig &rig{CoatRig()};
	Cloth cloth{Wool()};
	AnimationPlayerComponent player{};
	SkeletonComponent skeleton{};
	GarmentsComponent worn{};
	glm::dmat4 world{1.0};

	void Frame(float seconds = kFrame, bool dressed = true)
	{
		PoseRig(rig, &player, nullptr, nullptr, nullptr, seconds, skeleton);
		const std::array<const Cloth *, 1> cloths{dressed ? &cloth : nullptr};
		StepGarments(rig, cloths, world, seconds, skeleton, worn);
	}

	// Turned about its own axis and then gone ahead, each frame.
	void Go(const char *pClip, int frames, double speed, double turn = 0.0)
	{
		player.clipName = pClip;
		for (int frame = 0; frame < frames; ++frame)
		{
			world = glm::rotate(world, turn / frames, glm::dvec3{0, 1, 0});
			world = glm::translate(world, glm::dvec3{0, 0, speed * double{kFrame}});
			Frame();
			Look();
		}
	}

	// Where each of the coat's vertices is drawn, by its joint's matrix.
	std::vector<glm::vec3> Drawn() const
	{
		const Geometry::Garment &shape = rig.garments.at(0).shape;
		const std::vector<glm::mat4> &joints =
		    skeleton.meshes.at(rig.garments.at(0).mesh).jointMatrices;
		REQUIRE(joints.size() == shape.skinJoints + shape.vertices.size());
		std::vector<glm::vec3> drawn;
		for (std::size_t vertex = 0; vertex < shape.vertices.size(); ++vertex)
			drawn.emplace_back(
			    joints[shape.skinJoints + vertex] * glm::vec4{shape.vertices[vertex].position, 1.0f});
		return drawn;
	}

	// The deepest a triangle of the coat has been in a leg, and the most an edge has been stretched.
	float deepest{0.0f};
	float longest{0.0f};

	void Look()
	{
		const RigGarment &garment = rig.garments.at(0);
		const std::vector<glm::vec3> drawn = Drawn();
		const std::vector<glm::mat4> &joints = skeleton.meshes.at(garment.mesh).jointMatrices;
		for (const RigCapsule &capsule : garment.body)
		{
			const glm::vec3 from{joints[capsule.joint] * glm::vec4{capsule.from, 1.0f}};
			const glm::vec3 bone =
			    glm::vec3{joints[capsule.joint] * glm::vec4{capsule.to, 1.0f}} - from;
			for (const auto &[a, b, c] : garment.shape.triangles)
			{
				const glm::vec3 middle = (drawn[a] + drawn[b] + drawn[c]) / 3.0f;
				const float share =
				    glm::clamp(glm::dot(middle - from, bone) / glm::dot(bone, bone), 0.0f, 1.0f);
				deepest =
				    std::max(deepest, capsule.radius - glm::distance(middle, from + share * bone));
			}
		}
		for (const Geometry::GarmentLink &link : garment.shape.links)
			if (link.kind == Geometry::GarmentLinkKind::Edge)
				longest = std::max(longest, glm::distance(drawn[link.a], drawn[link.b]) / link.length);
	}
};


// The furthest any vertex is from where it was.
float Moved(const std::vector<glm::vec3> &before, const std::vector<glm::vec3> &after)
{
	float most = 0.0f;
	for (std::size_t index = 0; index < before.size(); ++index)
		most = std::max(most, glm::distance(before[index], after[index]));
	return most;
}
} // namespace


TEST_CASE("Garments: the body a coat lies on is read from the model, on the bones it is under")
{
	const Rig &rig = CoatRig();
	REQUIRE(rig.garments.size() == 1);
	const RigGarment &garment = rig.garments[0];
	REQUIRE(garment.body.size() == 6);

	// At rest a thigh's is about the bone, 0.475 m long, from the hip to the knee.
	Wearer wearer;
	std::vector<MeshPose> poses;
	rig.EvaluatePose("", 0.0f, poses);
	const auto thigh = std::ranges::find_if(
	    garment.body,
	    [&](const RigCapsule &capsule)
	    {
		    return rig.nodeNames[rig.meshes[garment.mesh].joints[capsule.joint].nodeIndex] == "thigh.L";
	    });
	REQUIRE(thigh != garment.body.end());
	CHECK(thigh->radius == doctest::Approx(0.085f));
	const glm::mat4 &joint = poses[garment.mesh].jointMatrices[thigh->joint];
	const glm::vec3 from{joint * glm::vec4{thigh->from, 1.0f}};
	const glm::vec3 to{joint * glm::vec4{thigh->to, 1.0f}};
	const glm::vec3 hip{0.1f, 0.9f, 0.0f};
	const glm::vec3 knee{0.1f, 0.475f, 0.2121f};
	CHECK(std::min(glm::distance(from, hip), glm::distance(to, hip)) < 0.002f);
	CHECK(std::min(glm::distance(from, knee), glm::distance(to, knee)) < 0.002f);
}


TEST_CASE(
    "Garments: a coat keeps out of the legs through a walk, a run and a sharp turn, and comes to rest")
{
	Wearer wearer;
	wearer.Go("Idle", 30, 0.0);
	wearer.Go("Walk", 90, 1.2);
	wearer.Go("Run", 90, 3.5);
	wearer.Go("Run", 18, 3.5, std::numbers::pi);
	wearer.Go("Run", 60, 3.5);

	// Skinned alone, as it is with no cloth, a leg is 6 cm through it. What is stretched most is an
	// edge or two as he turns.
	CHECK(wearer.deepest < 0.01f);
	CHECK(wearer.longest < 2.5f);
	wearer.Go("Idle", 300, 0.0);
	const std::vector<glm::vec3> settled = wearer.Drawn();
	wearer.Go("Idle", 1, 0.0);
	CHECK(Moved(settled, wearer.Drawn()) / kFrame < 0.15f);

	Wearer skinned;
	skinned.player.clipName = "Run";
	for (int frame = 0; frame < 60; ++frame)
	{
		skinned.Frame(kFrame, false);
		skinned.Look();
	}
	CHECK(skinned.deepest > 0.05f);
}


TEST_CASE("Garments: a wool coat swings once and hangs, and what carries it costs it nothing")
{
	// The mean speed of what hangs lowest, over a tenth of a second.
	const auto hem = [](Wearer &wearer)
	{
		constexpr int kFrames = 6;
		constexpr float kHem = 0.9f;
		const std::vector<glm::vec3> before = wearer.Drawn();
		wearer.Go("Idle", kFrames, 0.0);
		const std::vector<glm::vec3> after = wearer.Drawn();
		const Geometry::Garment &shape = wearer.rig.garments.at(0).shape;
		float sum = 0.0f;
		int count = 0;
		for (std::size_t vertex = 0; vertex < shape.freeVertices; ++vertex)
			if (shape.vertices[vertex].free > kHem)
			{
				sum += glm::distance(before[vertex], after[vertex]);
				++count;
			}
		return sum / (static_cast<float>(count * kFrames) * kFrame);
	};
	Wearer runner;
	runner.Go("Idle", 30, 0.0);
	runner.Go("Run", 120, 3.5);
	runner.Go("Idle", 60, 0.0);
	CHECK(hem(runner) < 0.12f);

	// Carried at one speed with no air to hold it, and nothing to stick to, it hangs as it does on
	// someone who stands.
	Wearer still;
	Wearer carried;
	for (Wearer *pWearer : {&still, &carried})
	{
		pWearer->cloth.damping = 1.0f;
		pWearer->cloth.air = 0.0f;
		pWearer->cloth.friction = 0.0f;
	}
	still.Go("Idle", 240, 0.0);
	carried.Go("Idle", 240, 3.0);
	CHECK(Moved(still.Drawn(), carried.Drawn()) < 0.01f);
}


TEST_CASE("Garments: a finished mesh that follows a coat is posed by its joints, whichever comes first")
{
	const std::vector<std::byte> bytes = Test::GlbWith(
	    Core::ReadFile(
	        std::filesystem::path{JETTISON_TEST_CONTENT_DIR} / "models" / "person-in-coat.glb"),
	    R"("name":"Person","primitives")",
	    R"("extras":{"garment":{"follows":"Coat"}},"name":"Person","primitives")");
	const Rig rig = ReadGltfRig(*Geometry::GltfFile::Parse(bytes, "coat.glb"));
	REQUIRE(rig.garments.size() == 1);
	const std::size_t coat = rig.garments.front().mesh;
	REQUIRE(rig.garments.front().followers == std::vector<std::size_t>{1 - coat});

	Wearer wearer{.rig = rig};
	for (int frame = 0; frame < 3; ++frame)
	{
		wearer.Go("Walk", 10, 1.2);
		const std::vector<glm::mat4> &joints = wearer.skeleton.meshes[coat].jointMatrices;
		CHECK(wearer.skeleton.meshes[1 - coat].jointMatrices == joints);
		CHECK(joints.size() > rig.garments.front().shape.skinJoints);
	}
}


TEST_CASE("Garments: a wearer put somewhere else takes the coat along as it hangs")
{
	Wearer wearer;
	wearer.Go("Walk", 60, 1.2);
	Wearer stayed = wearer;
	const glm::dvec3 far{4.0e6, 20.0, -3.0e6};
	wearer.world = glm::rotate(glm::translate(glm::dmat4{1.0}, far), 2.0, glm::dvec3{0, 1, 0});
	wearer.Frame();
	stayed.Frame();
	CHECK(Moved(stayed.Drawn(), wearer.Drawn()) < 0.03f);
	for (int frame = 0; frame < 60; ++frame)
		wearer.Frame();
	CHECK(Moved(stayed.Drawn(), wearer.Drawn()) < 0.6f);
}


TEST_CASE(
    "Garments: a coat hangs the same to the bit for the same motion, and as the skin has it with no "
    "cloth")
{
	Wearer one;
	Wearer other;
	for (Wearer *pWearer : {&one, &other})
	{
		pWearer->Go("Run", 40, 3.5);
		pWearer->Frame(0.1f);
		pWearer->Frame(0.0f);
	}
	CHECK(one.Drawn() == other.Drawn());

	// A pause moves nothing.
	const std::vector<glm::vec3> before = one.Drawn();
	one.Frame(0.0f);
	CHECK(Moved(before, one.Drawn()) < 1e-6f);

	one.Frame(kFrame, false);
	const RigGarment &garment = one.rig.garments[0];
	const std::vector<glm::mat4> &joints = one.skeleton.meshes[garment.mesh].jointMatrices;
	const std::vector<glm::vec3> drawn = one.Drawn();
	for (std::size_t index = 0; index < garment.shape.vertices.size(); ++index)
	{
		const Geometry::GarmentVertex &vertex = garment.shape.vertices[index];
		glm::vec3 skinned{0.0f};
		for (std::size_t influence = 0; influence < Geometry::kGarmentInfluences; ++influence)
			if (vertex.weights[influence] > 0.0f)
				skinned +=
				    vertex.weights[influence] *
				    glm::vec3{joints[vertex.joints[influence]] * glm::vec4{vertex.position, 1.0f}};
		CHECK(glm::distance(skinned, drawn[index]) < 1e-5f);
	}
}


TEST_CASE("Garments: a heavier cloth and a limper one hang otherwise, and none bursts")
{
	std::vector<std::vector<glm::vec3>> hung;
	for (const std::string name : {"wool", "silk", "leather", "canvas"})
	{
		CAPTURE(name);
		Wearer wearer;
		wearer.cloth = ReadCloth(
		    Core::ReadTextFile(std::filesystem::path{JETTISON_ASSET_SOURCE_DIR} / ClothPath(name)),
		    name);

		// Put on as he runs, a leg already past where the skin has the cloth.
		wearer.Go("Run", 75, 3.5);
		CHECK(wearer.deepest < 0.01f);
		CHECK(wearer.longest < 2.0f);
		for (const std::vector<glm::vec3> &other : hung)
			CHECK(Moved(other, wearer.Drawn()) > 0.01f);
		hung.push_back(wearer.Drawn());
	}
}


TEST_CASE("Cloth: its file is read in the units cloth is sold by, and refused naming what is wrong")
{
	const Cloth wool = ReadCloth("version: 1\nweight: 400\nthickness: 4\n", "wool");
	CHECK(wool.weight == doctest::Approx(0.4f));
	CHECK(wool.thickness == doctest::Approx(0.004f));
	const auto refused = [](const char *pText, const char *pSays)
	{
		CHECK_THROWS_WITH_AS(
		    ReadCloth(pText, "wool"), doctest::Contains(pSays), Serialise::FormatError);
	};
	refused("version: 1\n", "Cloth 'wool': its weight is 0, and is above 0");
	refused("version: 1\nweight: 400\nair: 2\n", "its air is 2, and is from 0 to 1");
	refused("version: 1\nweight: 400\nbendStiffness: -1\n", "its bendStiffness is -1");
	refused("version: 1\nweight: 400\ndamping: 2\n", "its damping is 2, and is from 0 to 1");
	refused("version: 1\nweight: 400\nbend: 1\n", "bend");
}
