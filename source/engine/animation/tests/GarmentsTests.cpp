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
#include <jettison/animation/PlacedRod.h>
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

Rig CookedRig(const char *pName)
{
	const std::vector<std::byte> bytes =
	    Core::ReadFile(std::filesystem::path{JETTISON_TEST_CONTENT_DIR} / "models" / pName);
	const auto source = Geometry::GltfFile::Parse(bytes, "coat.glb");
	return ReadGltfRig(*Geometry::GltfFile::Parse(Geometry::CookModel(*source, {}, "key"), "coat.glb"));
}


// models/person-in-coat.glb, made in Blender (scripts/make-coat.py): the Blender-made person, all
// boxes, in a long coat whose skirt hangs free from the waist. Cooked, as the engine reads it.
const Rig &CoatRig()
{
	static const Rig rig = CookedRig("person-in-coat.glb");
	return rig;
}


// models/rounded-in-coat.glb: the same coat and skeleton, with a body as round as a person's.
const Rig &RoundedRig()
{
	static const Rig rig = CookedRig("rounded-in-coat.glb");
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
	SceneAir air{};

	void Frame(float seconds = kFrame, bool dressed = true)
	{
		PoseRig(rig, &player, nullptr, nullptr, nullptr, seconds, skeleton);
		const std::array<const Cloth *, 1> cloths{dressed ? &cloth : nullptr};
		StepGarments(rig, cloths, world, seconds, skeleton, worn, air);
	}

	// Turned about its own axis and then gone ahead, each frame, for frames of kFrame, or as long in
	// longer ones.
	void Go(const char *pClip, int frames, double speed, double turn = 0.0, int together = 1)
	{
		player.clipName = pClip;
		for (int frame = 0; frame < frames; frame += together)
		{
			world = glm::rotate(world, turn * together / frames, glm::dvec3{0, 1, 0});
			world = glm::translate(world, glm::dvec3{0, 0, speed * double{kFrame} * together});
			Frame(kFrame * static_cast<float>(together));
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

	// The deepest any of the coat's triangles has been in a part of the body, all over each and not at
	// its corners alone; the deepest it has been outside an arm that goes over it; and the most an edge
	// has been stretched.
	float deepest{0.0f};
	float deepestOver{0.0f};
	float longest{0.0f};

	void Look()
	{
		const RigGarment &garment = rig.garments.at(0);
		const std::vector<glm::vec3> drawn = Drawn();
		const std::vector<glm::mat4> &joints = skeleton.meshes.at(garment.mesh).jointMatrices;
		constexpr int kAcross = 4;
		for (const RigRod &each : garment.body)
		{
			const glm::mat4 &joint = joints[each.joint];
			const glm::mat4 toBone = glm::inverse(joint);
			const PlacedRod rod{each.rod};
			float &deep = each.rod.over ? deepestOver : deepest;
			for (const auto &[a, b, c] : garment.shape.triangles)
				for (int one = 0; one <= kAcross; ++one)
					for (int two = 0; one + two <= kAcross; ++two)
					{
						const glm::vec3 place =
						    drawn[a] + (static_cast<float>(one) * (drawn[b] - drawn[a]) +
						                static_cast<float>(two) * (drawn[c] - drawn[a])) /
						                   static_cast<float>(kAcross);
						deep = std::max(
						    deep, -rod.Outside(glm::vec3{toBone * glm::vec4{place, 1.0f}}).first);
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


TEST_CASE("Garments: a rod whose extras are no rod's is refused, naming its node")
{
	const std::vector<std::byte> bytes = Core::ReadFile(
	    std::filesystem::path{JETTISON_TEST_CONTENT_DIR} / "models" / "person-in-coat.glb");
	for (const char *pRod : {R"("over":3)", R"("over":true,"round":1.5)", R"("over":true,"wide":1)"})
	{
		CAPTURE(pRod);
		CHECK_THROWS_WITH_AS(
		    Geometry::GltfFile::Parse(Test::GlbWith(bytes, R"("over":true)", pRod), "coat.glb"),
		    doctest::Contains("'s extras give a rod that is not how round it is"), std::runtime_error);
	}
}


TEST_CASE("Garments: a rod is a limb, a box or between them, and as wide at each end as it says")
{
	const auto outside = [](const Rod &rod, const glm::vec3 &place)
	{ return PlacedRod{rod}.Outside(place); };

	// 10 cm round at its foot and 20 at its top, a metre up.
	const Rod limb{.to = {0.0f, 1.0f, 0.0f}, .radius = {0.1f, 0.2f}};
	CHECK(outside(limb, {0.3f, 0.0f, 0.0f}).first == doctest::Approx(0.2f));
	CHECK(outside(limb, {0.0f, 0.5f, 0.1f}).first == doctest::Approx(-0.05f));
	CHECK(outside(limb, {0.0f, 1.5f, 0.0f}).first == doctest::Approx(0.3f));
	CHECK(outside(limb, {0.0f, 1.5f, 0.0f}).second.y == doctest::Approx(1.0f));

	// A box 40 cm by 20 whose edges are 2 cm round: out of its nearest side from within, and off its
	// corner.
	const Rod box{
	    .to = {0.0f, 1.0f, 0.0f},
	    .section = {glm::vec2{0.18f, 0.08f}, glm::vec2{0.18f, 0.08f}},
	    .radius = {0.02f, 0.02f}};
	CHECK(outside(box, {0.05f, 0.5f, -0.05f}).first == doctest::Approx(-0.05f));
	CHECK(outside(box, {0.05f, 0.5f, -0.05f}).second.z == doctest::Approx(-1.0f));
	CHECK(outside(box, {0.21f, 0.5f, 0.12f}).first == doctest::Approx(0.05f - 0.02f));
	CHECK(outside(box, {0.21f, 0.5f, 0.12f}).second.x == doctest::Approx(0.6f));
}


TEST_CASE("Garments: the body a coat lies on is read from the model, on the bones it is under")
{
	const Rig &rig = CoatRig();
	REQUIRE(rig.garments.size() == 1);
	const RigGarment &garment = rig.garments[0];
	REQUIRE(garment.body.size() == 11);

	// The hands and forearms first, which are not what it lies on but go over it.
	for (std::size_t index = 0; index < garment.body.size(); ++index)
		CHECK(garment.body[index].rod.over == (index < 4));

	// At rest a thigh's is about the bone, 0.475 m long, from the hip to the knee.
	Wearer wearer;
	std::vector<MeshPose> poses;
	rig.EvaluatePose("", 0.0f, poses);
	const auto thigh = std::ranges::find_if(
	    garment.body, [&](const RigRod &rod)
	    { return rig.nodeNames[rig.meshes[garment.mesh].joints[rod.joint].nodeIndex] == "thigh.L"; });
	REQUIRE(thigh != garment.body.end());

	// It is a box of 12 cm, its corners a little round.
	for (const std::size_t end : {0u, 1u})
	{
		CHECK(thigh->rod.radius[end] == doctest::Approx(0.006f).epsilon(0.1));
		for (const glm::length_t way : {0, 1})
			CHECK(
			    thigh->rod.radius[end] + thigh->rod.section[end][way] ==
			    doctest::Approx(0.06f).epsilon(0.05));
	}
	const glm::mat4 &joint = poses[garment.mesh].jointMatrices[thigh->joint];
	const glm::vec3 from{joint * glm::vec4{thigh->rod.from, 1.0f}};
	const glm::vec3 to{joint * glm::vec4{thigh->rod.to, 1.0f}};
	const glm::vec3 hip{0.1f, 0.9f, 0.0f};
	const glm::vec3 knee{0.1f, 0.475f, 0.2121f};
	CHECK(std::min(glm::distance(from, hip), glm::distance(to, hip)) < 0.01f);
	CHECK(std::min(glm::distance(from, knee), glm::distance(to, knee)) < 0.002f);
}


TEST_CASE("Garments: no part of a body goes through a coat, walked, run, turned about in and sat in")
{
	for (const Rig *pRig : {&CoatRig(), &RoundedRig()})
		for (const int together : {1, 2})
		{
			CAPTURE(pRig == &RoundedRig());
			CAPTURE(together);
			Wearer wearer{.rig = *pRig};
			wearer.Go("Idle", 30, 0.0, 0.0, together);
			wearer.Go("Walk", 90, 1.2, 0.0, together);
			wearer.Go("Run", 90, 3.5, 0.0, together);
			CHECK(wearer.deepestOver < 0.001f);
			CHECK(wearer.longest < 2.0f);

			// So sharp a turn swings it over an arm, from which it is soon off again.
			wearer.Go("Run", 18, 3.5, std::numbers::pi, together);
			wearer.Go("Run", 60, 3.5, 0.0, together);
			CHECK(wearer.longest < 6.0f);
			wearer.deepestOver = wearer.longest = 0.0f;
			wearer.Go("Idle", 60, 0.0, 0.0, together);
			CHECK(wearer.deepestOver < 0.001f);
			CHECK(wearer.longest < 2.0f);

			// And from standing to sitting between one frame and the next, which a box's corners cut a
			// little into the cloth on its lap.
			CHECK(wearer.deepest < 0.001f);
			wearer.Go("Sit", 90, 0.0, 0.0, together);
			CHECK(wearer.deepest < (pRig == &RoundedRig() ? 0.001f : 0.003f));
		}
}


TEST_CASE(
    "Garments: a wind from the side blows a coat out, and no leg goes through it, nor an arm through "
    "wool")
{
	constexpr float kFresh = 8.0f;
	for (const bool light : {false, true})
	{
		CAPTURE(light);
		Wearer wearer{.rig = RoundedRig()};
		wearer.Go("Idle", 120, 0.0);
		const std::vector<glm::vec3> hung = wearer.Drawn();
		if (light)
			wearer.cloth.weight /= 4.0f;
		wearer.air = [](const glm::dvec3 &) { return glm::vec3{kFresh, 0.0f, 0.0f}; };
		wearer.Go("Idle", 120, 0.0);
		const std::vector<glm::vec3> blown = wearer.Drawn();
		float aside = 0.0f;
		for (std::size_t vertex = 0; vertex < hung.size(); ++vertex)
			aside = std::max(aside, blown[vertex].x - hung[vertex].x);
		CHECK(aside > (light ? 0.3f : 0.15f));
		wearer.Go("Run", 120, 3.5);
		wearer.Go("Sit", 90, 0.0);
		CHECK(wearer.deepest < 0.001f);
		if (!light)
		{
			CHECK(wearer.deepestOver < 0.02f);
			CHECK(wearer.longest < 2.0f);
		}
	}
}


TEST_CASE("Garments: a coat comes to rest, and skinned alone is far into the legs")
{
	Wearer wearer;
	wearer.Go("Run", 60, 3.5);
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


TEST_CASE("Garments: a coat hangs on one who is set down somewhere else, and does not fly after them")
{
	constexpr int kSettles = 300;
	constexpr int kLooked = 30;
	const glm::dvec4 elsewhere{10.0, 0.0, 3.0, 0.0};
	Wearer standing{.rig = RoundedRig()};
	standing.Go("Idle", kSettles, 0.0);
	const std::vector<glm::vec3> hung = standing.Drawn();
	const auto furthest = [&](Wearer &wearer)
	{
		float most = 0.0f;
		for (int frame = 0; frame < kLooked; ++frame)
		{
			wearer.Frame();
			most = std::max(most, Moved(hung, wearer.Drawn()));
		}
		return most;
	};

	// Carried along at 8 m/s, and set down to stand: as they streamed for the frame they are put there,
	// whose speed after nobody knows yet.
	const auto carried = []
	{
		Wearer wearer{.rig = RoundedRig()};
		for (const double speed : {2.0, 4.0, 6.0})
			wearer.Go("Idle", 20, speed);
		wearer.Go("Idle", 60, 8.0);
		return wearer;
	};
	Wearer down = carried();
	down.world[3] += elsewhere;
	down.Frame();
	CHECK(furthest(down) < 0.1f);

	// Who stops there swings on.
	Wearer stopped = carried();
	stopped.Frame();
	CHECK(furthest(stopped) > 0.4f);

	// A runner who runs on there has the coat as if they had not been put anywhere.
	Wearer runner{.rig = RoundedRig()};
	runner.Go("Run", 90, 3.5);
	Wearer other = runner;
	other.world[3] += elsewhere;
	runner.Go("Run", kLooked, 3.5);
	other.Go("Run", kLooked, 3.5);
	CHECK(Moved(runner.Drawn(), other.Drawn()) < 1e-3f);

	// One far off, whose coat was stepped but now and then, set down a step aside while it waited.
	Wearer far = standing;
	const auto waits = [&]
	{
		PoseRig(far.rig, &far.player, nullptr, nullptr, nullptr, kFrame, far.skeleton);
		SkinGarments(far.rig, far.world, kFrame, far.skeleton, far.worn);
	};
	for (int frame = 0; frame < 20; ++frame)
	{
		if (frame == 10)
			far.world[3].x += 1.5;
		waits();
	}
	CHECK(furthest(far) < 0.05f);
	waits();
	far.world[3].x += 1.5;
	CHECK(furthest(far) < 0.05f);
}


TEST_CASE("Garments: a coat hangs in folds, and is not crumpled by a sharp turn")
{
	Wearer wearer{.rig = RoundedRig()};
	wearer.Go("Run", 90, 3.5);
	wearer.Go("Run", 18, 3.5, std::numbers::pi);
	wearer.Go("Run", 48, 3.5);

	// How much the cloth turns from one triangle to the next, for half of its edges.
	const Geometry::Garment &shape = wearer.rig.garments.at(0).shape;
	const std::vector<glm::vec3> drawn = wearer.Drawn();
	std::vector<float> turned;
	for (const Geometry::GarmentFold &fold : shape.folds)
	{
		const glm::vec3 &from = drawn[fold.vertices[0]];
		const glm::vec3 along = drawn[fold.vertices[1]] - from;
		const glm::vec3 one = glm::cross(along, drawn[fold.vertices[2]] - from);
		const glm::vec3 other = glm::cross(drawn[fold.vertices[3]] - from, along);
		turned.push_back(
		    std::acos(glm::clamp(glm::dot(glm::normalize(one), glm::normalize(other)), -1.0f, 1.0f)));
	}
	std::ranges::nth_element(turned, turned.begin() + static_cast<std::ptrdiff_t>(turned.size() / 2));
	CHECK(turned[turned.size() / 2] < glm::radians(5.0f));
}


TEST_CASE("Garments: a wool coat's swing dies, and what carries it costs it nothing")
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

	// The air it goes through holds it back, and by less than would blow it out behind.
	Wearer blown;
	blown.Go("Idle", 240, 0.0);
	const std::vector<glm::vec3> hung = blown.Drawn();
	blown.Go("Idle", 240, 3.5);
	const std::vector<glm::vec3> trailing = blown.Drawn();
	const Geometry::Garment &coat = blown.rig.garments.at(0).shape;
	float behind = 0.0f;
	for (std::size_t vertex = 0; vertex < coat.freeVertices; ++vertex)
		behind += (hung[vertex].z - trailing[vertex].z) / static_cast<float>(coat.freeVertices);
	CHECK(behind > 0.01f);
	CHECK(behind < 0.1f);

	// To stand in a wind is to go as fast through still air, whichever way he faces.
	Wearer stands;
	stands.world = glm::rotate(glm::dmat4{1.0}, 1.0, glm::dvec3{0, 1, 0});
	stands.Go("Idle", 240, 0.0);
	stands.air = [&](const glm::dvec3 &)
	{ return glm::vec3{stands.world * glm::dvec4{0, 0, -3.5, 0}}; };
	stands.Go("Idle", 240, 0.0);
	CHECK(Moved(trailing, stands.Drawn()) < 0.002f);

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
	still.Go("Idle", 480, 0.0);
	carried.Go("Idle", 480, 1.5);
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


TEST_CASE("Garments: a hop, a snap turn, a stall and a pause each leave a coat hanging as it hung")
{
	Wearer hung{.rig = RoundedRig()};
	hung.Go("Idle", 240, 0.0);
	const auto put = [](double aside, double turn)
	{ return glm::rotate(glm::translate(glm::dmat4{1.0}, {aside, 0, 0}), turn, glm::dvec3{0, 1, 0}); };
	for (const glm::dmat4 &moved :
	     {put(0.2, 0.0), put(3.0, 0.0), put(0.0, std::numbers::pi), put(0.1, 1.5)})
	{
		Wearer wearer = hung;
		Wearer stayed = hung;
		wearer.world = wearer.world * moved;
		for (int frame = 0; frame < 30; ++frame)
		{
			wearer.Frame();
			stayed.Frame();
			CHECK(Moved(stayed.Drawn(), wearer.Drawn()) < 0.001f);
		}
	}

	// One who runs is not blown about by a frame that took longer than is stepped through, whose time
	// he went on through.
	constexpr float kStall = 0.4f;
	constexpr double kSpeed = 3.5;
	Wearer runner{.rig = RoundedRig()};
	runner.Go("Run", 120, kSpeed);
	Wearer paused = runner;
	Wearer stalled = runner;
	stalled.world = glm::translate(stalled.world, glm::dvec3{0, 0, kSpeed * double{kStall}});
	stalled.Frame(kStall);
	CHECK(Moved(runner.Drawn(), stalled.Drawn()) < 0.35f);
	stalled.Go("Run", 60, kSpeed);
	CHECK(stalled.deepest < 0.001f);
	CHECK(stalled.longest < 2.0f);

	for (int frame = 0; frame < 5; ++frame)
		paused.Frame(0.0f);
	runner.Go("Run", 10, kSpeed);
	paused.Go("Run", 10, kSpeed);
	CHECK(paused.Drawn() == runner.Drawn());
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
		CHECK(wearer.longest < 2.5f);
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
