#include <jettison/scene/Sequence.h>

#include <doctest/doctest.h>

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>

#include <format>
#include <string>
#include <vector>

#include <jettison/cues/CueQueue.h>
#include <jettison/jobs/IoWorker.h>
#include <jettison/resource/ResourceManager.h>
#include <jettison/scene/Components.h>
#include <jettison/scene/SceneSystems.h>
#include <jettison/serialise/Archive.h>
#include <jettison/test/Checks.h>
#include <jettison/test/Scratch.h>
#include <jettison/vfs/FileSystem.h>

#include "Rail.h"

using namespace Jettison;
using namespace Jettison::Scene;

namespace
{
struct Scratch : Test::Scratch
{
	Scratch() : Test::Scratch{"sequence-tests"}
	{
	}
};


// Two shots round a pad, the first blended in from the game's camera, the second cut to and looking
// at the ship, and the camera handed back over the last second.
constexpr const char *kDock = R"(version: 1
letterbox: 0.1
blendOut: 1
fadeColor: [0, 0, 0]
fade:
  - {time: 1.5, amount: 0}
  - {time: 2, amount: 1}
  - {time: 2.5, amount: 0}
shots:
  - duration: 2
    blend: 1
    frame: pad
    rail: [[10, 2, 0], [0, 2, -10]]
    easing: linear
    lookAt: [0, 0, 0]
    fov: [60, 40]
  - duration: 3
    frame: pad
    rail: [[0, 20, 0]]
    look: ship
    lookAt: [0, 1, 0]
events:
  - {time: 2, name: cut}
  - {time: 0.5, name: early}
tags:
  - {role: ship, tag: face.mood.angry, start: 1, end: 3}
)";


std::string Refusal(const std::string &text)
{
	return Test::Refusal<Serialise::FormatError>(
	    [&] { (void)ReadSequence(text, "cinematics/test.sequence.yaml"); });
}


// A sequence of one shot in the system's frame, from the text of the shot's fields.
std::string OneShot(const std::string &shot, const std::string &rest = {})
{
	return "version: 1\n" + rest + "shots:\n  - " + shot + "\n";
}


glm::dvec3 Forward(const CameraPose &pose)
{
	return pose.orientation * glm::dvec3{0.0, 0.0, -1.0};
}


void CheckNear(const glm::dvec3 &a, const glm::dvec3 &b, double within = 1e-9)
{
	CHECK(glm::length(a - b) < within);
}
} // namespace


TEST_CASE("Sequence: a file's shots, roles and timeline are read as written")
{
	const Sequence sequence = ReadSequence(kDock, "cinematics/dock.sequence.yaml");
	CHECK(sequence.roles == std::vector<std::string>{"pad", "ship"});
	REQUIRE(sequence.shots.size() == 2);
	CHECK(sequence.duration == 5.0);
	CHECK(sequence.blendOut == 1.0);
	CHECK(sequence.letterbox == 0.1f);
	CHECK(sequence.shots[0].frame == 0);
	CHECK(sequence.shots[0].look == kNoRole);
	CHECK(sequence.shots[0].easing == Math::Easing::Linear);
	CHECK(sequence.shots[0].fovFrom == 60.0f);
	CHECK(sequence.shots[0].fovTo == 40.0f);
	CHECK(sequence.shots[1].look == 1);
	CHECK(sequence.shots[1].easing == Math::Easing::InOutCubic);
	CHECK(sequence.shots[1].fovFrom == 0.0f);

	// The events in time order.
	REQUIRE(sequence.events.size() == 2);
	CHECK(sequence.events[0].name == "early");
	CHECK(sequence.events[1].name == "cut");

	// The tag track's role is one the shots name.
	REQUIRE(sequence.tags.size() == 1);
	CHECK(sequence.tags[0].role == 1);
	CHECK(sequence.tags[0].tag == "face.mood.angry");
	CHECK(sequence.tags[0].start == 1.0);
	CHECK(sequence.tags[0].end == 3.0);
}


TEST_CASE("Sequence: what a sequence cannot be is refused, naming the file")
{
	const std::string rail = "duration: 2\n    rail: [[0, 0, 0]]";
	CHECK(Refusal(OneShot(rail)).empty());
	CHECK(Refusal("version: 1\nshots: []\n").find("it has no shots") != std::string::npos);
	CHECK(Refusal(OneShot("rail: [[0, 0, 0]]")).find("shot 1 has no duration") != std::string::npos);
	CHECK(
	    Refusal(OneShot("duration: 2\n    blend: 3\n    rail: [[0, 0, 0]]"))
	        .find("blends in for longer than it lasts") != std::string::npos);
	CHECK(Refusal(OneShot("duration: 2")).find("shot 1 has no rail") != std::string::npos);
	CHECK(
	    Refusal(OneShot("duration: 2\n    rail: [[0, 0, 0], [1, 0, 0], [1, 0, 0]]"))
	        .find("rail point 3 twice in a row") != std::string::npos);
	CHECK(
	    Refusal(OneShot(rail + "\n    fov: [40, 30, 20]")).find("field of view") != std::string::npos);
	CHECK(Refusal(OneShot(rail + "\n    fov: [180]")).find("field of view") != std::string::npos);
	CHECK(Refusal(OneShot(rail + "\n    roll: [0, 10, 20]")).find("a roll of") != std::string::npos);
	CHECK(Refusal(OneShot(rail + "\n    roll: [181]")).find("a roll of") != std::string::npos);
	CHECK(Refusal(OneShot(rail + "\n    roll: [-180, 180]")).empty());
	CHECK(Refusal(OneShot(rail, "blendOut: 3\n")).find("blend out is longer") != std::string::npos);
	CHECK(Refusal(OneShot(rail, "letterbox: 0.5\n")).find("letterbox") != std::string::npos);
	CHECK(Refusal(OneShot(rail, "fadeColor: [-1, 0, 0]\n")).find("not a colour") != std::string::npos);
	CHECK(
	    Refusal(OneShot(rail, "fade: [{time: 1, amount: 0}, {time: 1, amount: 1}]\n"))
	        .find("fade's times are not rising") != std::string::npos);
	CHECK(
	    Refusal(OneShot(rail, "fade: [{time: 3, amount: 0}]\n"))
	        .find("fade's times are not rising within it") != std::string::npos);
	CHECK(
	    Refusal(OneShot(rail, "fade: [{time: 1, amount: 2}]\n")).find("amount other than") !=
	    std::string::npos);
	CHECK(
	    Refusal(OneShot(rail, "events: [{time: 1, name: ''}]\n")).find("event of no name") !=
	    std::string::npos);
	CHECK(
	    Refusal(OneShot(rail, "events: [{time: 2.5, name: late}]\n"))
	        .find("event 'late' is not within it") != std::string::npos);
	CHECK(
	    Refusal(OneShot(rail, "tags: [{role: face, tag: face..mood, start: 0, end: 1}]\n"))
	        .find("tag track 'face..mood' on role 'face' has no role or is not a tag") !=
	    std::string::npos);
	CHECK(
	    Refusal(OneShot(rail, "tags: [{tag: speech, start: 0, end: 1}]\n")).find("has no role") !=
	    std::string::npos);
	CHECK(
	    Refusal(OneShot(rail, "tags: [{role: face, tag: speech, start: 1, end: 2.5}]\n"))
	        .find("tag track 'speech' is not a span within it") != std::string::npos);
	CHECK(
	    Refusal(OneShot(rail, "tags: [{role: face, tag: speech, start: 1, end: 1}]\n"))
	        .find("is not a span within it") != std::string::npos);
	CHECK(Refusal(OneShot(rail)).empty());
	CHECK(
	    Refusal(OneShot("duration: 2\n    rail: [[0, 0, 0]]", "letterbox: 0.6\n"))
	        .find("Sequence 'cinematics/test.sequence.yaml'") != std::string::npos);
	CHECK_THROWS_AS(
	    ReadSequence(OneShot(rail + "\n    easing: sideways"), "cinematics/test.sequence.yaml"),
	    Serialise::FormatError);

	// What the archive refuses names the file too, as a check of its own does.
	CHECK(
	    Refusal(OneShot(rail + "\n    easing: sideways"))
	        .find("Sequence 'cinematics/test.sequence.yaml'") != std::string::npos);
	CHECK(
	    Refusal("version: 7\nshots: []\n").find("Sequence 'cinematics/test.sequence.yaml'") !=
	    std::string::npos);
}


TEST_CASE("Sequence: its own grade is read, checked, and blended in and out with the camera's weight")
{
	// Left out, none; a table alone is at full strength.
	CHECK(ReadSequence(kDock, "dock").gradeLut.empty());
	const std::string shot = "duration: 4\n    blend: 1\n    rail: [[0, 0, 10]]";
	Sequence sequence =
	    ReadSequence(OneShot(shot, "blendOut: 1\ngrade: {lut: grades/warm.cube}\n"), "graded");
	CHECK(sequence.gradeLut == "grades/warm.cube");
	CHECK(sequence.gradeStrength == 1.0f);
	sequence =
	    ReadSequence(OneShot(shot, "grade:\n  lut: grades/warm.cube\n  strength: 0.4\n"), "graded");
	CHECK(sequence.gradeStrength == 0.4f);

	CHECK(
	    Refusal(OneShot(shot, "grade: {strength: 1}\n")).find("its grade names a table") !=
	    std::string::npos);
	CHECK(
	    Refusal(OneShot(shot, "grade: {lut: a.cube, strength: 1.5}\n"))
	        .find("strength is from 0 to 1") != std::string::npos);
	CHECK(
	    Refusal(OneShot(shot, "grade: {lut: a.cube, strength: -0.1}\n")).find("its grade") !=
	    std::string::npos);

	// The player carries the grade for the shell to show, by the weight: in over the first shot's
	// blend, whole between, and out over the blend out.
	const Scratch scratch;
	scratch.Put(
	    "cinematics/graded.sequence.yaml",
	    OneShot(shot, "blendOut: 1\ngrade: {lut: grades/warm.cube, strength: 0.6}\n"));
	{
		Vfs::FileSystem files;
		files.AddMount({"base", scratch.Directory()});
		Jobs::IoWorker worker;
		Resource::ResourceManager resources{files, worker, {.hotReload = false, .pollInterval = {}}};
		RegisterSequenceLoader(resources);
		entt::registry registry;
		const entt::entity camera = registry.create();
		registry.emplace<CameraComponent>(camera);
		registry.emplace<SequencePlayerComponent>(camera).file = "cinematics/graded.sequence.yaml";
		SequenceSystem system{resources};
		system.Update(registry, 0.1, nullptr);
		worker.WaitIdle();
		resources.Update();

		// The first update shows the start, then a tenth of a second a step.
		const auto advance = [&](int steps)
		{
			for (int step = 0; step < steps; ++step)
				system.Update(registry, 0.1, nullptr);
		};
		advance(1);
		const auto &player = registry.get<SequencePlayerComponent>(camera);
		CHECK(player.gradeLut == "grades/warm.cube");
		CHECK(player.gradeStrength == 0.6f);
		CHECK(player.weight == 0.0f);
		advance(5);
		CHECK(player.weight == doctest::Approx(0.5f).epsilon(0.01));
		advance(10);
		CHECK(player.weight == 1.0f);
		advance(10);
		CHECK(player.time == doctest::Approx(2.5).epsilon(0.01));
		CHECK(player.weight == 1.0f);
		advance(10);
		CHECK(player.time == doctest::Approx(3.5).epsilon(0.01));
		CHECK(player.weight == doctest::Approx(0.5f).epsilon(0.01));
	}
}


TEST_CASE("Sequence: a shot has hair at its best through its blends, and no other does")
{
	const Sequence sequence = ReadSequence(
	    OneShot(
	        "duration: 4\n    blend: 1\n    rail: [[0, 0, 10]]\n    cinematicHair: true",
	        "blendOut: 1\n"),
	    "close-up");
	const CameraPose game{{0.0, 0.0, 50.0}, LookRotation(glm::dvec3{0.0, 0.0, -1.0})};
	for (const double time : {0.0, 0.5, 2.0, 3.5})
		CHECK(SampleSequence(sequence, time, {}, game, 45.0f).cinematicHair);
	CHECK_FALSE(SampleSequence(sequence, 4.0, {}, game, 45.0f).cinematicHair);
	const Sequence plain = ReadSequence(OneShot("duration: 4\n    rail: [[0, 0, 10]]"), "plain");
	CHECK_FALSE(SampleSequence(plain, 2.0, {}, game, 45.0f).cinematicHair);
}


TEST_CASE(
    "Sequence: a shot's depth of field is read, checked, and focused and blended as the camera is")
{
	const std::string rail = "duration: 2\n    rail: [[0, 0, 10]]";
	Sequence sequence = ReadSequence(OneShot(rail + "\n    aperture: 2.8\n    focus: [12, 4]"), "lens");
	CHECK(sequence.shots[0].fNumber == 2.8f);
	CHECK(sequence.shots[0].focusFrom == 12.0f);
	CHECK(sequence.shots[0].focusTo == 4.0f);
	sequence = ReadSequence(OneShot(rail + "\n    aperture: 4"), "lens");
	CHECK(sequence.shots[0].focusFrom == 0.0f);
	CHECK(ReadSequence(kDock, "dock").shots[0].fNumber == 0.0f);

	CHECK(
	    Refusal(OneShot(rail + "\n    aperture: -1")).find("an aperture that is not") !=
	    std::string::npos);
	CHECK(
	    Refusal(OneShot(rail + "\n    aperture: 2\n    focus: [1, 2, 3]")).find("a focus of other") !=
	    std::string::npos);
	CHECK(
	    Refusal(OneShot(rail + "\n    aperture: 2\n    focus: [0]")).find("a focus of other") !=
	    std::string::npos);
	CHECK(
	    Refusal(OneShot(rail + "\n    focus: [5]")).find("a focus but no aperture") !=
	    std::string::npos);

	// A lens no real camera has is refused, f/1e-7 focused at 0.625 m and f/2e-38 at 3e38 m among
	// them, whose circles a float does not work out; the range's own ends are accepted.
	const auto refusedFor = [&](const std::string &lens)
	{ return Refusal(OneShot(rail + "\n    " + lens)); };
	CHECK(
	    refusedFor("aperture: 1e-7\n    focus: [0.625]").find("an aperture that is not") !=
	    std::string::npos);
	CHECK(
	    refusedFor("aperture: 2e-38\n    focus: [3e38]").find("an aperture that is not") !=
	    std::string::npos);
	CHECK(refusedFor("aperture: 0.69").find("an aperture that is not") != std::string::npos);
	CHECK(refusedFor("aperture: 65").find("an aperture that is not") != std::string::npos);
	CHECK(refusedFor("aperture: 2\n    focus: [3e38]").find("a focus of other") != std::string::npos);
	CHECK(refusedFor("aperture: 2\n    focus: [2e9]").find("a focus of other") != std::string::npos);
	CHECK(refusedFor("aperture: 2\n    focus: [0.017]").find("a focus of other") != std::string::npos);
	CHECK(refusedFor("aperture: 0.7\n    focus: [0.018, 1e9]").empty());
	CHECK(refusedFor("aperture: 64").empty());

	// The game's camera has none; a shot with one blends it in as the camera, and out over the blend
	// out. The focus runs from the shot's first distance to its second, as the field of view does.
	const CameraPose game{{0.0, 0.0, 50.0}, LookRotation(glm::dvec3{0.0, 0.0, -1.0})};
	const Sequence focused = ReadSequence(
	    OneShot(
	        "duration: 4\n    blend: 1\n    rail: [[0, 0, 10]]\n    easing: linear\n    aperture: 2\n"
	        "    focus: [10, 2]",
	        "blendOut: 1\n"),
	    "focused");
	SequenceView view = SampleSequence(focused, 0.0, {}, game, 45.0f);
	CHECK(view.depthOfField == 0.0f);
	view = SampleSequence(focused, 0.5, {}, game, 45.0f);
	CHECK(view.depthOfField == doctest::Approx(view.weight));
	CHECK(view.depthOfField == doctest::Approx(0.5f));
	CHECK(view.fNumber == 2.0f);
	view = SampleSequence(focused, 2.0, {}, game, 45.0f);
	CHECK(view.depthOfField == 1.0f);
	CHECK(view.focus == doctest::Approx(6.0f));
	view = SampleSequence(focused, 3.5, {}, game, 45.0f);
	CHECK(view.depthOfField == doctest::Approx(0.5f));
	CHECK(view.focus == doctest::Approx(3.0f));
	CHECK(SampleSequence(focused, 4.0, {}, game, 45.0f).depthOfField == 0.0f);

	// Left out, the focus is the distance to what the shot looks at.
	const Sequence looking = ReadSequence(
	    OneShot("duration: 2\n    rail: [[0, 3, 4]]\n    lookAt: [0, 0, 0]\n    aperture: 1.4"),
	    "looking");
	view = SampleSequence(looking, 1.0, {}, game, 45.0f);
	CHECK(view.focus == doctest::Approx(5.0f));
	CHECK(view.fNumber == 1.4f);

	// Between a shot with none and one with a lens, that lens, shown by the share of the blend; between
	// two lenses, the mix of the two.
	const Sequence pulled = ReadSequence(
	    "version: 1\nshots:\n"
	    "  - duration: 1\n    rail: [[0, 0, 10]]\n"
	    "  - duration: 2\n    blend: 1\n    rail: [[0, 0, 10]]\n    aperture: 2\n    focus: [8]\n"
	    "  - duration: 2\n    blend: 1\n    rail: [[0, 0, 10]]\n    aperture: 4\n    focus: [4]\n",
	    "pulled");
	view = SampleSequence(pulled, 1.5, {}, game, 45.0f);
	CHECK(view.depthOfField == doctest::Approx(0.5f));
	CHECK(view.focus == 8.0f);
	CHECK(view.fNumber == 2.0f);
	view = SampleSequence(pulled, 3.5, {}, game, 45.0f);
	CHECK(view.depthOfField == 1.0f);
	CHECK(view.focus == doctest::Approx(6.0f));
	CHECK(view.fNumber == doctest::Approx(3.0f));
}


TEST_CASE("Sequence: a long focus pull held at its end as the next shot blends in ends at its focus")
{
	// From 100,000 km to a metre, where from + (to - from) in a float gives 0, which is no lens.
	const Sequence pulled = ReadSequence(
	    "version: 1\nshots:\n"
	    "  - duration: 1\n    rail: [[0, 0, 10]]\n    aperture: 2\n    focus: [100000000, 1]\n"
	    "  - duration: 2\n    blend: 1\n    rail: [[0, 0, 10]]\n    aperture: 2\n    focus: [1, "
	    "100000000]\n",
	    "pulled");
	const CameraPose game{};
	SequenceView view = SampleSequence(pulled, 1.0, {}, game, 45.0f);
	CHECK(view.focus == 1.0f);
	CHECK(view.depthOfField == 1.0f);

	// And a blend between two lenses at its end is the second's.
	const Sequence blended = ReadSequence(
	    "version: 1\nshots:\n"
	    "  - duration: 1\n    rail: [[0, 0, 10]]\n    aperture: 2\n    focus: [100000000]\n"
	    "  - duration: 2\n    blend: 1\n    rail: [[0, 0, 10]]\n    aperture: 2\n    focus: [1]\n",
	    "blended");
	view = SampleSequence(blended, 2.0 - 1.0e-9, {}, game, 45.0f);
	CHECK(view.focus > 0.0f);
}


TEST_CASE("Sequence: a rail is flown at an even speed through its points")
{
	// Three points on a line, unevenly spaced: the middle is a quarter of the way along. Between its
	// samples the spline's parameter stands in for its length, which on 20 m is a quarter of a
	// millimetre out at most.
	const Sequence straight =
	    ReadSequence(OneShot("duration: 1\n    rail: [[0, 0, 0], [5, 0, 0], [20, 0, 0]]"), "straight");
	const SequenceShot &line = straight.shots.front();
	CHECK(line.lengths.back() == doctest::Approx(20.0));
	for (const double share : {0.0, 0.1, 0.25, 0.5, 0.8, 1.0})
		CheckNear(RailPoint(line, share), {20.0 * share, 0.0, 0.0}, 3e-4);

	// Round a corner: the rail passes through every point, never further from the next than the
	// points are, and covers equal lengths in equal shares.
	const Sequence corner = ReadSequence(
	    OneShot("duration: 1\n    rail: [[0, 0, 0], [10, 0, 0], [10, 0, -10], [0, 3, -12]]"), "corner");
	const SequenceShot &curve = corner.shots.front();
	for (const glm::dvec3 &point : curve.rail)
	{
		double nearest = 1e9;
		for (int sample = 0; sample <= 4000; ++sample)
			nearest = std::min(nearest, glm::length(RailPoint(curve, sample / 4000.0) - point));
		CHECK(nearest < 0.01);
	}
	CheckNear(RailPoint(curve, 0.0), curve.rail.front());
	CheckNear(RailPoint(curve, 1.0), curve.rail.back(), 1e-9);
	constexpr int kSteps = 100;
	const double step = curve.lengths.back() / kSteps;
	for (int index = 0; index < kSteps; ++index)
	{
		const double covered = glm::length(
		    RailPoint(curve, (index + 1) / double{kSteps}) - RailPoint(curve, index / double{kSteps}));
		CHECK(covered == doctest::Approx(step).epsilon(0.01));
	}

	// A rail of one point holds the camera there.
	const Sequence held = ReadSequence(OneShot("duration: 1\n    rail: [[1, 2, 3]]"), "held");
	CheckNear(RailPoint(held.shots.front(), 0.7), {1.0, 2.0, 3.0});
}


TEST_CASE(
    "Sequence: a shot rolls its camera about its view, anticlockwise as it sees, and a blend "
    "keeps the roll")
{
	const CameraPose game{{0.0, 0.0, 10.0}, LookRotation(glm::dvec3{0.0, 0.0, -1.0})};
	const auto up = [](const CameraPose &pose) { return pose.orientation * glm::dvec3{0.0, 1.0, 0.0}; };

	// Looking down -Z from a point, its up turns from +Y towards -X over the shot.
	const Sequence rolled = ReadSequence(
	    OneShot("duration: 2\n    rail: [[0, 0, 10]]\n    easing: linear\n    roll: [0, 90]"),
	    "rolled");
	CHECK(rolled.shots.front().rollFrom == 0.0f);
	CHECK(rolled.shots.front().rollTo == 90.0f);
	CheckNear(up(SampleSequence(rolled, 0.0, {}, game, 45.0f).pose), {0.0, 1.0, 0.0}, 1e-6);
	const double half = std::sqrt(0.5);
	CheckNear(up(SampleSequence(rolled, 1.0, {}, game, 45.0f).pose), {-half, half, 0.0}, 1e-6);
	const CameraPose end = SampleSequence(rolled, 1.999999, {}, game, 45.0f).pose;
	CheckNear(up(end), {-1.0, 0.0, 0.0}, 1e-5);
	CheckNear(Forward(end), {0.0, 0.0, -1.0}, 1e-9);

	// One angle holds it; none is no roll.
	const Sequence held =
	    ReadSequence(OneShot("duration: 2\n    rail: [[0, 0, 10]]\n    roll: [-90]"), "held");
	CheckNear(up(SampleSequence(held, 1.0, {}, game, 45.0f).pose), {1.0, 0.0, 0.0}, 1e-6);
	CHECK(
	    ReadSequence(OneShot("duration: 2\n    rail: [[0, 0, 10]]"), "none").shots.front().rollTo ==
	    0.0f);

	// A shot blended to from a rolled one starts from its roll and turns to its own.
	const Sequence cut = ReadSequence(
	    "version: 1\nshots:\n  - duration: 1\n    rail: [[0, 0, 10]]\n    roll: [90]\n"
	    "  - duration: 2\n    blend: 1\n    rail: [[0, 0, 10]]\n",
	    "cut");
	CheckNear(up(SampleSequence(cut, 1.0, {}, game, 45.0f).pose), {-1.0, 0.0, 0.0}, 1e-6);
	CheckNear(up(SampleSequence(cut, 1.5, {}, game, 45.0f).pose), {-half, half, 0.0}, 1e-6);
	CheckNear(up(SampleSequence(cut, 2.0, {}, game, 45.0f).pose), {0.0, 1.0, 0.0}, 1e-6);
}


TEST_CASE("Sequence: a blend between views that are opposite, one rolled, keeps a camera")
{
	const CameraPose game{{0.0, 0.0, 10.0}, LookRotation(glm::dvec3{0.0, 0.0, -1.0})};

	// Both at the origin, looking at points either side of it, the second rolled upside down: half
	// way between, the camera looks along -Z, where the up of a slerp between them lies along the view.
	const Sequence opposite = ReadSequence(
	    "version: 1\nshots:\n"
	    "  - duration: 1\n    rail: [[0, 0, 0]]\n    lookAt: [0, 0, -2]\n"
	    "  - duration: 2\n    blend: 1\n    rail: [[0, 0, 0]]\n    lookAt: [0, 0, 1]\n    roll: "
	    "[180]\n",
	    "opposite");
	for (double time = 1.4; time < 1.6; time += 0.01)
	{
		const glm::dquat orientation = SampleSequence(opposite, time, {}, game, 45.0f).pose.orientation;
		CAPTURE(time);
		REQUIRE(std::isfinite(orientation.w + orientation.x + orientation.y + orientation.z));
		CHECK(glm::length(orientation) == doctest::Approx(1.0));
	}

	// The roll is half turned there, about the view.
	const CameraPose middle = SampleSequence(opposite, 1.5, {}, game, 45.0f).pose;
	CheckNear(Forward(middle), {0.0, 0.0, -1.0}, 1e-6);
	CheckNear(middle.orientation * glm::dvec3{0.0, 1.0, 0.0}, {-1.0, 0.0, 0.0}, 1e-6);
}


TEST_CASE("Sequence: a blend that swings round a role keeps off it, where a line goes through it")
{
	// The game's camera 10 m along the pad's +Z, looking at it, and the shot's rail 10 m along its -Z,
	// looking back: the line between them goes through the pad.
	const std::vector<glm::dmat4> roles{glm::dmat4{1.0}};
	const CameraPose game{{0.0, 0.0, 10.0}, LookRotation(glm::dvec3{0.0, 0.0, -1.0})};
	const std::string shot =
	    "duration: 2\n    blend: 1\n    frame: pad\n    rail: [[0, 0, -10]]\n    lookAt: [0, 0, 0]";
	const Sequence line = ReadSequence(OneShot(shot), "line");
	const Sequence round = ReadSequence(OneShot(shot + "\n    around: pad"), "round");
	CHECK(round.shots[0].around == 0);
	CHECK(line.shots[0].around == kNoRole);
	CHECK(glm::length(SampleSequence(line, 0.5, roles, game, 45.0f).pose.position) < 1e-9);

	// Round the pad the camera stays 10 m off it, half way swung round its up to its side, looking at
	// it, and ends on the rail.
	for (double time = 0.0; time <= 1.0; time += 0.125)
	{
		CAPTURE(time);
		CHECK(
		    glm::length(SampleSequence(round, time, roles, game, 45.0f).pose.position) ==
		    doctest::Approx(10.0));
	}
	const CameraPose middle = SampleSequence(round, 0.5, roles, game, 45.0f).pose;
	CheckNear(middle.position, {10.0, 0.0, 0.0}, 1e-6);
	CheckNear(Forward(middle), {-1.0, 0.0, 0.0}, 1e-6);
	CheckNear(SampleSequence(round, 1.0, roles, game, 45.0f).pose.position, {0.0, 0.0, -10.0}, 1e-6);

	// From 10 m to 20 m off it, a quarter turn apart, the distance goes between theirs.
	const Sequence wider = ReadSequence(
	    OneShot(
	        "duration: 2\n    blend: 1\n    frame: pad\n    around: pad\n"
	        "    rail: [[20, 0, 0]]\n    lookAt: [0, 0, 0]"),
	    "wider");
	const glm::dvec3 between = SampleSequence(wider, 0.5, roles, game, 45.0f).pose.position;
	CHECK(glm::length(between) == doctest::Approx(15.0));
	CheckNear(glm::normalize(between), glm::normalize(glm::dvec3{1.0, 0.0, 1.0}), 1e-6);
}


TEST_CASE("Sequence: a camera at the very point it looks at keeps a direction to look in")
{
	// From 10 m before the pad to 10 m behind it, looking at it throughout: blended there, where it
	// goes on looking as it did, and flown there on the rail, where it looks as the pad does.
	const std::vector<glm::dmat4> roles{glm::dmat4{1.0}};
	const CameraPose game{{0.0, 0.0, 10.0}, LookRotation(glm::dvec3{0.0, 0.0, -1.0})};
	const Sequence blended = ReadSequence(
	    OneShot(
	        "duration: 2\n    blend: 1\n    frame: pad\n    rail: [[0, 0, -10]]\n"
	        "    lookAt: [0, 0, 0]"),
	    "blended");
	const Sequence flown = ReadSequence(
	    OneShot(
	        "duration: 1\n    frame: pad\n    rail: [[0, 0, 10], [0, 0, -10]]\n"
	        "    easing: linear\n    lookAt: [0, 0, 0]"),
	    "flown");
	for (const Sequence *pSequence : {&blended, &flown})
	{
		const CameraPose pose = SampleSequence(*pSequence, 0.5, roles, game, 45.0f).pose;
		CheckNear(pose.position, glm::dvec3{0.0});
		CHECK(glm::length(pose.orientation) == doctest::Approx(1.0));
		CheckNear(Forward(pose), {0.0, 0.0, -1.0});
	}
}


TEST_CASE("Sequence: an easing that goes past its end takes no lens past the ends of its zoom")
{
	for (const std::string easing : {"outElastic", "outBack"})
	{
		CAPTURE(easing);
		const Sequence sequence = ReadSequence(
		    OneShot(
		        std::format(
		            "duration: 1\n    rail: [[0, 0, 10]]\n    easing: {}\n    fov: [70, 15]\n"
		            "    aperture: 2\n    focus: [10, 1]",
		            easing)),
		    "zoom");
		for (double time = 0.0; time < 1.0; time += 0.01)
		{
			CAPTURE(time);
			const SequenceView view = SampleSequence(sequence, time, {}, {}, 45.0f);
			CHECK(view.verticalFovDegrees >= 15.0f);
			CHECK(view.verticalFovDegrees <= 70.0f);
			CHECK(view.focus >= 1.0f);
			CHECK(view.focus <= 10.0f);
		}
	}
}


TEST_CASE("Sequence: the game's camera blends in and out, shots cut and blend, and the bars follow")
{
	const Sequence sequence = ReadSequence(kDock, "cinematics/dock.sequence.yaml");

	// The pad at rest at the origin, the ship 2 m along its -Z.
	const std::vector<glm::dmat4> roles{
	    glm::dmat4{1.0}, glm::translate(glm::dmat4{1.0}, glm::dvec3{0.0, 0.0, -2.0})};
	const CameraPose game{{50.0, 50.0, 50.0}, LookRotation(glm::dvec3{-1.0, -1.0, -1.0})};

	// At the start it is the game's camera, all of it.
	SequenceView view = SampleSequence(sequence, 0.0, roles, game, 45.0f);
	CheckNear(view.pose.position, game.position);
	CHECK(view.weight == 0.0f);
	CHECK(view.letterbox == 0.0f);
	CHECK(view.verticalFovDegrees == 45.0f);

	// Half-way through the blend, half of each: the bars at half their height.
	view = SampleSequence(sequence, 0.5, roles, game, 45.0f);
	CHECK(view.weight == doctest::Approx(0.5f));
	CHECK(view.letterbox == doctest::Approx(0.05f));

	// Past it, the shot's own: on the rail, linear, looking at the pad, its field of view narrowing.
	view = SampleSequence(sequence, 1.5, roles, game, 45.0f);
	CHECK(view.weight == 1.0f);
	CHECK(view.letterbox == 0.1f);
	const glm::dvec3 onRail = RailPoint(sequence.shots[0], 0.75);
	CheckNear(view.pose.position, onRail);
	CheckNear(Forward(view.pose), glm::normalize(-onRail));
	CHECK(view.verticalFovDegrees == doctest::Approx(45.0f));

	// The second shot is cut to: overhead, looking down at the ship's point a metre above it, with
	// the game's field of view, since it sets none.
	view = SampleSequence(sequence, 2.0, roles, game, 45.0f);
	CheckNear(view.pose.position, {0.0, 20.0, 0.0});
	CheckNear(Forward(view.pose), glm::normalize(glm::dvec3{0.0, -19.0, -2.0}));
	CHECK(view.verticalFovDegrees == 45.0f);

	// The fade's keys, linear between them.
	CHECK(SampleSequence(sequence, 1.75, roles, game, 45.0f).fade == doctest::Approx(0.5f));
	CHECK(SampleSequence(sequence, 2.0, roles, game, 45.0f).fade == 1.0f);
	CHECK(SampleSequence(sequence, 3.0, roles, game, 45.0f).fade == 0.0f);

	// Handed back over the last second: half-way at 4.5 s, and the game's camera exactly at the end.
	view = SampleSequence(sequence, 4.5, roles, game, 45.0f);
	CHECK(view.weight == doctest::Approx(0.5f));
	CheckNear(view.pose.position, (game.position + glm::dvec3{0.0, 20.0, 0.0}) * 0.5, 1e-9);
	view = SampleSequence(sequence, 5.0, roles, game, 45.0f);
	CHECK(view.weight == 0.0f);
	CHECK(view.pose.position == game.position);
	CHECK(view.pose.orientation == game.orientation);

	// A shot blended to rather than cut to starts from where the one before ended.
	const Sequence blended = ReadSequence(
	    OneShot(
	        "duration: 1\n    rail: [[0, 0, 10]]\n  - duration: 2\n    blend: 1\n    rail: [[10, 0, "
	        "0]]"),
	    "blended");
	const CameraPose held = SampleSequence(blended, 0.99, {}, game, 45.0f).pose;
	CheckNear(SampleSequence(blended, 1.0, {}, game, 45.0f).pose.position, held.position);
	CheckNear(SampleSequence(blended, 1.5, {}, game, 45.0f).pose.position, glm::dvec3{5.0, 0.0, 5.0});
	CheckNear(SampleSequence(blended, 2.0, {}, game, 45.0f).pose.position, {10.0, 0.0, 0.0});
}


TEST_CASE("Sequence: a rail in a moving frame rides it, far from the origin, and looks at another")
{
	const Sequence sequence = ReadSequence(kDock, "cinematics/dock.sequence.yaml");

	// The pad on a station 1e8 m out, turned a quarter about +Y and scaled, as a station drawn by a
	// model may be: the scale is not the rail's.
	const glm::dvec3 station{1.0e8, -3.0e6, 4.0e7};
	const glm::dmat4 pad = glm::scale(
	    glm::rotate(
	        glm::translate(glm::dmat4{1.0}, station), glm::half_pi<double>(),
	        glm::dvec3{0.0, 1.0, 0.0}),
	    glm::dvec3{12.0});
	const glm::dmat4 ship = glm::translate(glm::dmat4{1.0}, station + glm::dvec3{0.0, 0.0, 30.0});
	const std::vector<glm::dmat4> roles{pad, ship};
	const CameraPose game{station, {1.0, 0.0, 0.0, 0.0}};
	const SequenceView view = SampleSequence(sequence, 1.5, roles, game, 45.0f);

	// The rail's point turned a quarter about +Y: x to -z, z to x.
	const glm::dvec3 point = RailPoint(sequence.shots[0], 0.75);
	CheckNear(view.pose.position, station + glm::dvec3{point.z, point.y, -point.x}, 1e-6);

	// Overhead, 20 m above the pad, looking at the ship 30 m along +Z of it.
	const SequenceView overhead = SampleSequence(sequence, 3.0, roles, game, 45.0f);
	CheckNear(overhead.pose.position, station + glm::dvec3{0.0, 20.0, 0.0}, 1e-6);
	CheckNear(Forward(overhead.pose), glm::normalize(glm::dvec3{0.0, -19.0, 30.0}), 1e-9);
}


TEST_CASE("Sequence: a player plays its file over the camera's rig, hears its events once, and ends")
{
	const Scratch scratch;
	scratch.Put("cinematics/dock.sequence.yaml", kDock);
	{
		Vfs::FileSystem files;
		files.AddMount({"base", scratch.Directory()});
		Jobs::IoWorker worker;
		Resource::ResourceManager resources{files, worker, {.hotReload = false, .pollInterval = {}}};
		RegisterSequenceLoader(resources);

		entt::registry registry;
		const entt::entity pad = registry.create();
		registry.emplace<WorldTransformComponent>(pad);
		const entt::entity ship = registry.create();
		registry.emplace<WorldTransformComponent>(
		    ship, glm::translate(glm::dmat4{1.0}, glm::dvec3{0.0, 0.0, -2.0}));
		const entt::entity camera = registry.create();
		registry.emplace<CameraComponent>(camera).verticalFovDegrees = 50.0f;
		const CameraPose game{{50.0, 50.0, 50.0}, LookRotation(glm::dvec3{-1.0})};
		const auto rig = [&]
		{ registry.emplace_or_replace<CameraPoseComponent>(camera, game.position, game.orientation); };
		auto &player = registry.emplace<SequencePlayerComponent>(camera);
		player.file = "cinematics/dock.sequence.yaml";
		player.roles = {{"pad", pad}, {"ship", ship}};

		SequenceSystem system{resources};
		std::vector<SequenceEventFired> events;

		// The tag its track holds, taken once and let go once over the frames.
		Cues::CueQueue cues;
		Cues::SendTagsTo(registry, &cues);
		std::vector<std::string> told;
		cues.Listen("tag", [&](const Cues::Cue &cue) { told.emplace_back(cue.name); });

		// Until it is in, the player waits, and the camera is the rig's.
		rig();
		system.Update(registry, 0.1, &events);
		CHECK(registry.get<SequencePlayerComponent>(camera).time == 0.0);
		CHECK(registry.get<CameraPoseComponent>(camera).position == game.position);
		worker.WaitIdle();
		resources.Update();

		// Its first frame is its start; each after it a tenth of a second on, the rig's pose under it.
		for (int frame = 0; frame <= 15; ++frame)
		{
			rig();
			system.Update(registry, 0.1, &events);
		}
		CHECK(registry.get<SequencePlayerComponent>(camera).time == doctest::Approx(1.5));
		const auto &playing = registry.get<SequencePlayerComponent>(camera);
		CheckNear(playing.pose.position, RailPoint(ReadSequence(kDock, "dock").shots[0], 0.75), 1e-5);
		CHECK(playing.verticalFovDegrees == doctest::Approx(45.0f));
		CHECK(registry.get<SequencePlayerComponent>(camera).letterbox == 0.1f);
		REQUIRE(events.size() == 1);
		CHECK(events[0].camera == camera);
		CHECK(events[0].name == "early");

		// 1.5 s in, within its tag track's span, the ship holds the track's tag.
		const Cues::TagsComponent *pTags =
		    registry.try_get<Cues::TagsComponent>(ship);
		REQUIRE(pTags != nullptr);
		CHECK(Cues::HasTag(*pTags, Core::StringId{"face.mood.angry"}));

		// To its end: the cut heard once, the camera the rig's again with its own field of view, and
		// the player gone.
		for (int frame = 0; frame < 60 && registry.all_of<SequencePlayerComponent>(camera); ++frame)
		{
			rig();
			system.Update(registry, 0.1, &events);
		}
		CHECK_FALSE(registry.all_of<SequencePlayerComponent>(camera));
		REQUIRE(events.size() == 2);
		CHECK(events[1].name == "cut");
		CHECK(registry.get<CameraPoseComponent>(camera).position == game.position);
		CHECK(registry.get<CameraPoseComponent>(camera).verticalFovDegrees == 0.0f);
		CHECK(registry.get<Cues::TagsComponent>(ship).tags.empty());
		cues.Deliver();
		CHECK(
		    told ==
		    std::vector<std::string>{"tag.held.face.mood.angry", "tag.released.face.mood.angry"});
		Cues::SendTagsTo(registry, nullptr);

		// A role bound to no entity yet is waited for before the start, and stops it once it is gone.
		auto &waiting = registry.emplace<SequencePlayerComponent>(camera);
		waiting.file = "cinematics/dock.sequence.yaml";
		waiting.roles = {{"pad", pad}, {"ship", entt::null}};
		for (int frame = 0; frame < 3; ++frame)
			system.Update(registry, 0.1, &events);
		CHECK_FALSE(registry.get<SequencePlayerComponent>(camera).started);
		registry.get<SequencePlayerComponent>(camera).roles["ship"] = ship;
		system.Update(registry, 0.1, &events);
		system.Update(registry, 0.1, &events);
		CHECK(registry.get<SequencePlayerComponent>(camera).time == doctest::Approx(0.1));
		registry.destroy(ship);
		system.Update(registry, 0.1, &events);
		CHECK_FALSE(registry.all_of<SequencePlayerComponent>(camera));

		// A role not bound at all, or a file that is not there, stops a player at once, leaving the
		// camera to its rig.
		auto &unbound = registry.emplace<SequencePlayerComponent>(camera);
		unbound.file = "cinematics/dock.sequence.yaml";
		unbound.roles = {{"pad", pad}};
		rig();
		system.Update(registry, 0.1, &events);
		CHECK_FALSE(registry.all_of<SequencePlayerComponent>(camera));

		// A role the game leaves unbound is the scene's entity of that id.
		const entt::entity named = registry.create();
		registry.emplace<SceneEntityId>(named, std::string{"ship"});
		registry.emplace<WorldTransformComponent>(named);
		auto &fallback = registry.emplace<SequencePlayerComponent>(camera);
		fallback.file = "cinematics/dock.sequence.yaml";
		fallback.roles = {{"pad", pad}};
		system.Update(registry, 0.1, &events);
		system.Update(registry, 0.1, &events);
		CHECK(registry.get<SequencePlayerComponent>(camera).time == doctest::Approx(0.1));
		registry.remove<SequencePlayerComponent>(camera);
		rig();

		registry.emplace<SequencePlayerComponent>(camera).file = "cinematics/none.sequence.yaml";
		system.Update(registry, 0.1, &events);
		worker.WaitIdle();
		resources.Update();
		system.Update(registry, 0.1, &events);
		CHECK_FALSE(registry.all_of<SequencePlayerComponent>(camera));
		CHECK(registry.get<CameraPoseComponent>(camera).position == game.position);
	}
}


TEST_CASE(
    "Sequence: a player ends at its end whether its length rounds up or down, its ends heard once")
{
	const Scratch scratch;

	// 1.3 s is a little under as a float, and 1.1 s a little over.
	for (const std::string duration : {"1.3", "1.1"})
	{
		CAPTURE(duration);
		const std::string path = "cinematics/ends-" + duration + ".sequence.yaml";
		scratch.Put(
		    path, std::format(
		              "{}events:\n  - {{time: 0, name: start}}\n  - {{time: {}, name: end}}\n",
		              OneShot(std::format("duration: {}\n    rail: [[0, 0, 0]]", duration)), duration));
		Vfs::FileSystem files;
		files.AddMount({"base", scratch.Directory()});
		Jobs::IoWorker worker;
		Resource::ResourceManager resources{files, worker, {.hotReload = false, .pollInterval = {}}};
		RegisterSequenceLoader(resources);

		entt::registry registry;
		const entt::entity camera = registry.create();
		registry.emplace<CameraComponent>(camera);
		registry.emplace<SequencePlayerComponent>(camera).file = path;
		SequenceSystem system{resources};
		std::vector<SequenceEventFired> events;
		system.Update(registry, 0.1, &events);
		worker.WaitIdle();
		resources.Update();
		for (int frame = 0; frame < 40 && registry.all_of<SequencePlayerComponent>(camera); ++frame)
			system.Update(registry, 0.1, &events);
		CHECK_FALSE(registry.all_of<SequencePlayerComponent>(camera));
		REQUIRE(events.size() == 2);
		CHECK(events[0].name == "start");
		CHECK(events[1].name == "end");
	}
}


TEST_CASE(
    "Sequence: a camera no rig moves is handed back as authored, at the end or when the player goes")
{
	const Scratch scratch;
	scratch.Put(
	    "cinematics/fixed.sequence.yaml",
	    OneShot("duration: 1\n    rail: [[0, 0, 10]]", "blendOut: 0.5\n"));
	{
		Vfs::FileSystem files;
		files.AddMount({"base", scratch.Directory()});
		Jobs::IoWorker worker;
		Resource::ResourceManager resources{files, worker, {.hotReload = false, .pollInterval = {}}};
		RegisterSequenceLoader(resources);

		entt::registry registry;
		const entt::entity camera = registry.create();
		registry.emplace<CameraComponent>(camera).position = {0.0, 0.0, 50.0};
		const auto play = [&]
		{
			registry.emplace_or_replace<SequencePlayerComponent>(camera).file =
			    "cinematics/fixed.sequence.yaml";
		};
		SequenceSystem system{resources};
		play();
		system.Update(registry, 0.1, nullptr);
		worker.WaitIdle();
		resources.Update();
		// Over the blend out it heads back to the camera as authored, not to the shot.
		double last = 0.0;
		for (int frame = 0; frame < 40 && registry.all_of<SequencePlayerComponent>(camera); ++frame)
		{
			system.Update(registry, 0.1, nullptr);
			if (const auto *pPlayer = registry.try_get<SequencePlayerComponent>(camera))
				last = pPlayer->pose.position.z;
		}
		CHECK(last > 45.0);
		CHECK_FALSE(registry.all_of<SequencePlayerComponent>(camera));
		CHECK_FALSE(registry.all_of<CameraPoseComponent>(camera));

		// Taken off mid-shot, by the game or the console's stop.
		play();
		for (int frame = 0; frame < 4; ++frame)
			system.Update(registry, 0.1, nullptr);
		registry.remove<SequencePlayerComponent>(camera);
		CHECK_FALSE(registry.all_of<CameraPoseComponent>(camera));

		// Over a rig that moves, each frame's pose is blended with where the rig has the camera then.
		const Sequence sequence =
		    ReadSequence(OneShot("duration: 1\n    rail: [[0, 0, 10]]", "blendOut: 0.5\n"), "fixed");
		play();
		for (int frame = 0; frame < 9; ++frame)
		{
			const CameraPose rig{{0.0, 0.0, 50.0 + frame}, {1.0, 0.0, 0.0, 0.0}};
			registry.emplace_or_replace<CameraPoseComponent>(camera, rig.position, rig.orientation);
			system.Update(registry, 0.1, nullptr);
			const auto &player = registry.get<SequencePlayerComponent>(camera);
			CAPTURE(player.time);
			CheckNear(
			    player.pose.position,
			    SampleSequence(sequence, player.time, {}, rig, 45.0f).pose.position);
		}
		CHECK(registry.get<CameraPoseComponent>(camera).position.z == 58.0);
	}
}


TEST_CASE("Sequence: a player starts from, shows and hands back the zoom the camera's rig has")
{
	const Scratch scratch;
	scratch.Put(
	    "cinematics/zoom.sequence.yaml",
	    OneShot("duration: 2\n    blend: 0.5\n    rail: [[0, 0, 10]]", "blendOut: 0.5\n"));
	Vfs::FileSystem files;
	files.AddMount({"base", scratch.Directory()});
	Jobs::IoWorker worker;
	Resource::ResourceManager resources{files, worker, {.hotReload = false, .pollInterval = {}}};
	RegisterSequenceLoader(resources);
	entt::registry registry;
	const entt::entity camera = registry.create();
	registry.emplace<CameraComponent>(camera).verticalFovDegrees = 50.0f;
	auto &rig = registry.emplace<CameraPoseComponent>(camera);
	rig.verticalFovDegrees = 75.0f;
	registry.emplace<SequencePlayerComponent>(camera).file = "cinematics/zoom.sequence.yaml";
	SequenceSystem system{resources};
	system.Update(registry, 0.1, nullptr);
	worker.WaitIdle();
	resources.Update();

	// The shot sets no field of view, so the rig's is shown all through, as it changes.
	int frames = 0;
	for (system.Update(registry, 0.1, nullptr); registry.all_of<SequencePlayerComponent>(camera);
	     system.Update(registry, 0.1, nullptr))
	{
		CHECK(
		    registry.get<SequencePlayerComponent>(camera).verticalFovDegrees ==
		    doctest::Approx(rig.verticalFovDegrees));
		rig.verticalFovDegrees -= 1.0f;
		++frames;
	}
	CHECK(frames >= 19);
}
