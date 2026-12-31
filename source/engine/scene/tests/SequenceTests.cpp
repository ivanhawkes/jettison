#include <jettison/scene/Sequence.h>

#include <doctest/doctest.h>

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <format>
#include <map>
#include <string>
#include <string_view>
#include <vector>

#include <jettison/animation/RigLoader.h>
#include <jettison/core/Bytes.h>
#include <jettison/core/File.h>
#include <jettison/cues/CueQueue.h>
#include <jettison/jobs/IoWorker.h>
#include <jettison/resource/ResourceManager.h>
#include <jettison/scene/Components.h>
#include <jettison/scene/SceneSystems.h>
#include <jettison/scene/Terrain.h>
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
	REQUIRE(sequence.shots[0].aim.size() == 1);
	CHECK(sequence.shots[0].aim[0].value.role == kNoRole);
	CHECK(sequence.shots[0].travel.back().easing == Math::Easing::Linear);
	REQUIRE(sequence.shots[0].fov.size() == 2);
	CHECK(sequence.shots[0].fov[0].value == 60.0f);
	CHECK(sequence.shots[0].fov[1].value == 40.0f);
	CHECK(sequence.shots[0].fov[1].time == 2.0);
	CHECK(sequence.shots[1].aim.at(0).value.role == 1);
	CHECK(sequence.shots[1].travel.back().easing == Math::Easing::InOutCubic);
	CHECK(sequence.shots[1].fov.empty());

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


TEST_CASE("Sequence: a shot holds its exposure over the scene's, by its share of a blend")
{
	const std::string rail = "duration: 4\n    blend: 1\n    rail: [[0, 0, 10]]";
	const Sequence sequence =
	    ReadSequence(OneShot(rail + "\n    exposure: 12.5", "blendOut: 1\n"), "bright");
	REQUIRE(sequence.shots[0].exposure);
	const CameraPose game{{0.0, 0.0, 50.0}, LookRotation(glm::dvec3{0.0, 0.0, -1.0})};
	const auto held = [&](double time) { return SampleSequence(sequence, time, {}, game, 45.0f); };
	CHECK(held(0.0).exposureHeld == doctest::Approx(0.0f));
	CHECK(held(0.5).exposureHeld > 0.0f);
	CHECK(held(0.5).exposureHeld < 1.0f);
	CHECK(held(0.5).exposure == 12.5f);
	CHECK(held(2.0).exposureHeld == 1.0f);
	CHECK(held(2.0).exposure == 12.5f);
	CHECK(held(3.5).exposureHeld < 1.0f);

	CHECK(
	    SampleSequence(ReadSequence(OneShot(rail), "none"), 2.0, {}, game, 45.0f).exposureHeld == 0.0f);
	for (const char *bad : {"100", "bright"})
		CHECK(
		    Refusal(OneShot(rail + "\n    exposure: " + bad)).find("an exposure other than") !=
		    std::string::npos);

	// Or has the scene's adapt as an eye does, and holds none.
	const Sequence eye = ReadSequence(OneShot(rail + "\n    exposure: eye"), "eye");
	CHECK(SampleSequence(eye, 2.0, {}, game, 45.0f).eyeAdapts);
	CHECK(SampleSequence(eye, 2.0, {}, game, 45.0f).exposureHeld == 0.0f);
	CHECK_FALSE(held(2.0).eyeAdapts);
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
	CHECK(sequence.shots[0].focus.front().value.distance == 12.0f);
	CHECK(sequence.shots[0].focus.back().value.distance == 4.0f);
	sequence = ReadSequence(OneShot(rail + "\n    aperture: 4"), "lens");
	CHECK(sequence.shots[0].focus.empty());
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
	CHECK(rolled.shots.front().roll.front().value == 0.0f);
	CHECK(rolled.shots.front().roll.back().value == 90.0f);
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
	CHECK(ReadSequence(OneShot("duration: 2\n    rail: [[0, 0, 10]]"), "none")
	          .shots.front()
	          .roll.empty());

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

	// The blend out goes back the same way, if it names the role; without, through the pad.
	const std::string held =
	    "duration: 2\n    frame: pad\n    rail: [[0, 0, -10]]\n    lookAt: [0, 0, 0]";
	const Sequence straight = ReadSequence(OneShot(held, "blendOut: 1\n"), "straight");
	const Sequence back = ReadSequence(OneShot(held, "blendOut: 1\nblendOutAround: pad\n"), "back");
	CHECK(straight.blendOutAround == kNoRole);
	CHECK(glm::length(SampleSequence(straight, 1.5, roles, game, 45.0f).pose.position) < 1e-9);
	CheckNear(SampleSequence(back, 1.5, roles, game, 45.0f).pose.position, {10.0, 0.0, 0.0}, 1e-6);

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
		const Cues::TagsComponent *pTags = registry.try_get<Cues::TagsComponent>(ship);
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


TEST_CASE(
    "Sequence: a shot's shutter and flares are read, checked and blended, and a cut is told from a "
    "blend")
{
	const std::string rail = "duration: 1\n    rail: [[0, 0, 10]]";
	CHECK(Refusal(OneShot(rail + "\n    shutter: 1.5")).find("from 0 to 1") != std::string::npos);
	CHECK(Refusal(OneShot(rail + "\n    flares: -1")).find("from 0 to 1") != std::string::npos);
	const std::string shots =
	    "version: 1\nshots:\n"
	    "  - duration: 1\n    rail: [[0, 0, 10]]\n    shutter: 0.5\n    flares: 1\n"
	    "  - duration: 1\n    rail: [[0, 0, 20]]\n"
	    "  - duration: 1\n    blend: 0.5\n    rail: [[0, 0, 10]]\n    shutter: 0.25\n";
	const Sequence sequence = ReadSequence(shots, "lens");
	const CameraPose game{{0.0, 0.0, 50.0}, LookRotation(glm::dvec3{0.0, 0.0, -1.0})};
	const auto at = [&](double time) { return SampleSequence(sequence, time, {}, game, 45.0f); };
	CHECK(at(0.5).shutter == 0.5f);
	CHECK(at(0.5).flares == 1.0f);
	CHECK(at(1.5).shutter == 0.0f);
	CHECK(at(1.5).flares == 0.0f);
	CHECK(at(2.25).shutter == doctest::Approx(0.125f));
	CHECK(at(2.75).shutter == 0.25f);

	const Scratch scratch;
	scratch.Put("cinematics/lens.sequence.yaml", shots);
	Vfs::FileSystem files;
	files.AddMount({"base", scratch.Directory()});
	Jobs::IoWorker worker;
	Resource::ResourceManager resources{files, worker, {.hotReload = false, .pollInterval = {}}};
	RegisterSequenceLoader(resources);
	entt::registry registry;
	const entt::entity camera = registry.create();
	registry.emplace<CameraComponent>(camera).position = {0.0, 0.0, 50.0};
	registry.emplace<SequencePlayerComponent>(camera).file = "cinematics/lens.sequence.yaml";
	SequenceSystem system{resources};
	system.Update(registry, 0.1, nullptr);
	worker.WaitIdle();
	resources.Update();

	// The one cut, at 1 s, in the frame that shows the second shot first.
	std::vector<double> cuts;
	for (int frame = 0; frame < 28; ++frame)
	{
		system.Update(registry, 0.1, nullptr);
		const auto &player = registry.get<SequencePlayerComponent>(camera);
		if (player.cut)
			cuts.push_back(player.time);
	}
	REQUIRE(cuts.size() == 1);
	CHECK(cuts[0] == doctest::Approx(1.05).epsilon(0.06));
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


namespace
{
// A sequence of the ground sample's, whose shots show each of the moves.
Sequence GroundSequence(const std::string &name)
{
	const std::string path = "cinematics/" + name + ".sequence.yaml";
	const auto bytes = Core::ReadFile(std::filesystem::path{JETTISON_GROUND_ASSETS_DIR} / path);
	return ReadSequence(Core::AsText(bytes), path);
}


// The transforms of a sequence's roles, each where it is named to be, turned about its up by yaw.
std::vector<glm::dmat4> Placed(
    const Sequence &sequence, const std::map<std::string, glm::dvec3> &places, double yaw = 0.0)
{
	std::vector<glm::dmat4> roles;
	for (const std::string &role : sequence.roles)
		roles.push_back(
		    glm::rotate(
		        glm::translate(glm::dmat4{1.0}, places.at(role)), yaw, glm::dvec3{0.0, 1.0, 0.0}));
	return roles;
}


// Where the roles of the ground sample's moves are, near enough.
const std::map<std::string, glm::dvec3> kGroundPlaces{
    {"walker", {3.0, 0.85, 14.0}},
    {"lander", {-12.0, 1.6, 16.0}},
    {"landing", {3.0, 0.18, 16.2}},
    {"pad", {-12.0, 0.1, 16.0}}};


// Where a point is in the frame, as shares of its width from the left and its height from the top, with
// its depth along the view.
glm::dvec3 InFrame(const SequenceView &view, const glm::dvec3 &point, double aspect = 16.0 / 9.0)
{
	const glm::dvec3 seen = glm::conjugate(view.pose.orientation) * (point - view.pose.position);
	const double half = std::tan(0.5 * glm::radians(static_cast<double>(view.verticalFovDegrees)));
	return {
	    0.5 + 0.5 * seen.x / (-seen.z * half * aspect), 0.5 - 0.5 * seen.y / (-seen.z * half), -seen.z};
}


// How far a camera is turned to the left of -Z and up from the level, in degrees.
glm::dvec2 Turned(const CameraPose &pose)
{
	const glm::dvec3 forward = Forward(pose);
	return {
	    glm::degrees(std::atan2(-forward.x, -forward.z)),
	    glm::degrees(std::asin(std::clamp(forward.y, -1.0, 1.0)))};
}


// How level a camera's view is, as the cosine of its elevation: how much of a roll its side shows.
double Level(const CameraPose &pose)
{
	return std::cos(glm::radians(Turned(pose).y));
}


// A resource manager over the ground sample's content and a scratch directory's.
struct Stage
{
	explicit Stage(const std::filesystem::path &directory)
	{
		files.AddMount({"ground", JETTISON_GROUND_ASSETS_DIR});
		files.AddMount({"base", directory});
		RegisterSequenceLoader(resources);
		Animation::RegisterRigLoader(resources);
		camera = registry.create();
		registry.emplace<CameraComponent>(camera).position = {0.0, 0.0, 50.0};
	}


	void Place(const std::string &id, const glm::dvec3 &place)
	{
		const entt::entity entity = registry.create();
		registry.emplace<SceneEntityId>(entity, id);
		registry.emplace<WorldTransformComponent>(entity).matrix =
		    glm::translate(glm::dmat4{1.0}, place);
	}


	// Plays the sequence up to its first frame, once its files are in.
	SequencePlayerComponent &Play(const std::string &name)
	{
		registry.emplace_or_replace<SequencePlayerComponent>(camera).file =
		    "cinematics/" + name + ".sequence.yaml";
		for (int load = 0; load < 4; ++load)
		{
			system.Update(registry, 0.0, nullptr);
			worker.WaitIdle();
			resources.Update();
		}
		system.Update(registry, 0.0, nullptr);
		return registry.get<SequencePlayerComponent>(camera);
	}

	Vfs::FileSystem files;
	Jobs::IoWorker worker;
	Resource::ResourceManager resources{files, worker, {.hotReload = false, .pollInterval = {}}};
	entt::registry registry;
	entt::entity camera{entt::null};
	SequenceSystem system{resources};
};

const CameraPose kGame{{0.0, 0.0, 50.0}, {1.0, 0.0, 0.0, 0.0}};

// When each of the ground sample's moves starts, in seconds.
constexpr double kTravel = 0.0;
constexpr double kPan = 6.0;
constexpr double kPull = 10.0;
constexpr double kDollyZoom = 15.0;
constexpr double kFraming = 19.0;
constexpr double kHandheld = 23.0;
constexpr double kDrawn = 27.0;
} // namespace


TEST_CASE("Sequence moves: a rail follows a role's place and not its turn, its lag no matter of frames")
{
	const Sequence sequence = GroundSequence("moves");
	const SequenceShot &shot = sequence.shots.at(0);
	REQUIRE(shot.lag == 0.3);
	const glm::dvec3 start = kGroundPlaces.at("walker");

	// Along at 3 m/s and turning as he goes; the camera is where he was 0.3 s ago, once settled.
	const auto follow = [&](int rate, auto placeAt)
	{
		std::vector<SequenceLag> lags;
		SequenceView view;
		for (int frame = 0; frame <= 5 * rate; ++frame)
		{
			const double time = static_cast<double>(frame) / rate;
			auto places = kGroundPlaces;
			places["walker"] = placeAt(time);
			const std::vector<glm::dmat4> roles = Placed(sequence, places, 0.7 * time);
			AdvanceLags(sequence, roles, frame == 0 ? 0.0 : 1.0 / rate, lags);
			view = SampleSequence(sequence, kTravel + time, roles, kGame, 45.0f, {.lags = lags});
			if (frame == 0)
				CheckNear(view.pose.position, start + glm::dvec3{-3.5, 0.6, 1.5});
		}
		return view.pose.position;
	};
	const auto steady = [&](double time) { return start + glm::dvec3{0.0, 0.0, 3.0 * time}; };
	const glm::dvec3 settled = follow(60, steady);
	CheckNear(settled, steady(5.0 - 0.3) + RailPoint(shot, 5.0 / 6.0), 1e-6);

	// Canted by two degrees half way: its right hand up out of the level.
	const CameraPose canted =
	    SampleSequence(sequence, 3.0, Placed(sequence, kGroundPlaces), kGame, 45.0f).pose;
	CHECK(
	    glm::degrees(std::asin((canted.orientation * glm::dvec3{1.0, 0.0, 0.0}).y / Level(canted))) ==
	    doctest::Approx(2.0).epsilon(1e-5));
	for (const int rate : {24, 30, 144, 240})
		CheckNear(follow(rate, steady), settled, 1e-9);

	// Speeding up all the while, at 2 m/s2, it is within a millimetre at any of them.
	const auto quickening = [&](double time) { return start + glm::dvec3{0.0, 0.0, time * time}; };
	for (const int rate : {24, 30, 144})
		CheckNear(follow(rate, quickening), follow(240, quickening), 1e-3);

	// With no lag it is on him exactly, and in the axes of the frame it names: turned a quarter, his
	// trail and the rail are in the station's own.
	const Sequence rigid = ReadSequence(
	    OneShot("duration: 1\n    frame: station\n    follow: ship\n    rail: [1, 0, 0]"), "rigid");
	const std::vector<glm::dmat4> roles{
	    glm::rotate(glm::dmat4{1.0}, glm::half_pi<double>(), glm::dvec3{0.0, 1.0, 0.0}),
	    glm::translate(glm::dmat4{1.0}, glm::dvec3{1.0e8, 5.0, 0.0})};
	REQUIRE(rigid.roles == std::vector<std::string>{"station", "ship"});
	CheckNear(SampleSequence(rigid, 0.5, roles, kGame, 45.0f).pose.position, {1.0e8, 5.0, -1.0}, 1e-6);
}


TEST_CASE("Sequence moves: a pan and a tilt turn the camera where it stands, evenly, in their own time")
{
	const Sequence sequence = GroundSequence("moves");
	const std::vector<glm::dmat4> roles = Placed(sequence, kGroundPlaces);
	const auto at = [&](double time)
	{ return SampleSequence(sequence, kPan + time, roles, kGame, 45.0f).pose; };

	// Held until its first key and after its last, and a hundred degrees in the three seconds between.
	constexpr double kStep = 0.125;
	for (double time = 0.0; time < 4.0; time += kStep)
	{
		CAPTURE(time);
		const double share = std::clamp((time - 0.5) / 3.0, 0.0, 1.0);
		const glm::dvec2 turned = Turned(at(time));
		CHECK(std::abs(turned.x - (60.0 - 100.0 * share)) < 1e-4);
		CHECK(std::abs(turned.y - -6.0 * time / 4.0) < 1e-4);
		CheckNear(at(time).position, {-2.0, 1.7, 22.0});

		// Level all the way: a pan does not roll the horizon.
		CHECK(std::abs((at(time).orientation * glm::dvec3{1.0, 0.0, 0.0}).y) < 1e-9);
	}

	// In a role's frame it turns from that frame's -Z about its up, past a whole turn and over the top.
	const Sequence round = ReadSequence(
	    OneShot(
	        "duration: 1\n    frame: pad\n    rail: [0, 0, 0]\n    easing: linear\n    pan: [0, 720]"),
	    "round");
	const std::vector<glm::dmat4> pad{
	    glm::rotate(glm::dmat4{1.0}, glm::half_pi<double>(), glm::dvec3{0.0, 1.0, 0.0})};
	CheckNear(Forward(SampleSequence(round, 0.0, pad, kGame, 45.0f).pose), {-1.0, 0.0, 0.0});
	CheckNear(Forward(SampleSequence(round, 0.125, pad, kGame, 45.0f).pose), {0.0, 0.0, 1.0});
	CheckNear(Forward(SampleSequence(round, 0.5, pad, kGame, 45.0f).pose), {-1.0, 0.0, 0.0});
	const Sequence over = ReadSequence(
	    OneShot("duration: 1\n    rail: [0, 0, 0]\n    easing: linear\n    tilt: [0, 180]"), "over");
	const CameraPose top = SampleSequence(over, 0.5, {}, kGame, 45.0f).pose;
	CheckNear(Forward(top), {0.0, 1.0, 0.0});
	CheckNear(top.orientation * glm::dvec3{0.0, 1.0, 0.0}, {0.0, 0.0, 1.0});

	// Blended to, it ends on its own turn.
	const Sequence blended = ReadSequence(
	    OneShot("duration: 2\n    blend: 1\n    rail: [0, 0, 0]\n    pan: [90]"), "blended");
	CheckNear(
	    Forward(SampleSequence(blended, 1.0 - 1e-9, {}, kGame, 45.0f).pose), {-1.0, 0.0, 0.0}, 1e-6);
	CheckNear(Forward(SampleSequence(blended, 1.0, {}, kGame, 45.0f).pose), {-1.0, 0.0, 0.0});
}


TEST_CASE("Sequence moves: the rail, the aim, the zoom and the focus each keep their own time")
{
	const Sequence sequence = GroundSequence("moves");
	const std::vector<glm::dmat4> roles = Placed(sequence, kGroundPlaces);
	const auto at = [&](double time)
	{ return SampleSequence(sequence, kPull + time, roles, kGame, 45.0f); };
	const glm::dvec3 lander = kGroundPlaces.at("lander");
	const glm::dvec3 landing = kGroundPlaces.at("landing");

	// The rail is at each point at its time, and waits at the one its keys name twice.
	CheckNear(at(0.0).pose.position, {-5.0, 2.2, 24.0});
	for (const double time : {2.0, 2.4, 3.0})
		CheckNear(at(time).pose.position, {-4.0, 1.8, 21.0}, 1e-6);
	CHECK(glm::length(at(3.5).pose.position - glm::dvec3{-4.0, 1.8, 21.0}) > 0.05);
	CheckNear(at(4.999999).pose.position, {-1.0, 1.6, 20.0}, 1e-6);

	// The aim is on the one, then on the other, and between the two of them half way through the whip.
	for (const double time : {0.0, 1.0, 2.2})
		CheckNear(
		    Forward(at(time).pose),
		    glm::normalize(lander + glm::dvec3{0.0, 0.3, 0.0} - at(time).pose.position), 1e-9);
	for (const double time : {2.8, 4.0, 4.9})
		CheckNear(Forward(at(time).pose), glm::normalize(landing - at(time).pose.position), 1e-9);
	CheckNear(
	    Forward(at(2.5).pose),
	    glm::normalize(0.5 * (lander + glm::dvec3{0.0, 0.3, 0.0} + landing) - at(2.5).pose.position),
	    1e-6);

	// The zoom is over by two seconds, and the focus pulled from one's depth to the other's.
	CHECK(at(0.0).verticalFovDegrees == 35.0f);
	CHECK(at(2.0).verticalFovDegrees == 28.0f);
	CHECK(at(4.5).verticalFovDegrees == 28.0f);
	for (const double time : {0.0, 1.5, 2.2})
		CHECK(at(time).focus == doctest::Approx(InFrame(at(time), lander).z).epsilon(1e-6));
	for (const double time : {3.4, 4.5})
		CHECK(at(time).focus == doctest::Approx(InFrame(at(time), landing).z).epsilon(1e-6));

	// Whichever moves: the lander risen three metres is in focus still.
	auto risen = kGroundPlaces;
	risen["lander"].y += 3.0;
	const SequenceView view =
	    SampleSequence(sequence, kPull + 1.0, Placed(sequence, risen), kGame, 45.0f);
	CHECK(view.focus == doctest::Approx(InFrame(view, risen["lander"]).z).epsilon(1e-6));
	CHECK(view.focus != at(1.0).focus);

	// An aim of three points passes through the middle one at its time.
	const Sequence through = ReadSequence(
	    OneShot(
	        "duration: 4\n    rail: [0, 0, 10]\n    lookAt: [{time: 0, at: [-5, 0, 0]}, {time: 1, at: "
	        "[0, 4, 0]}, {time: 4, at: [5, 0, 0]}]"),
	    "through");
	CheckNear(
	    Forward(SampleSequence(through, 1.0, {}, kGame, 45.0f).pose),
	    glm::normalize(glm::dvec3{0.0, 4.0, -10.0}));

	// A key's own easing is how the time to it is spent, in place of the shot's.
	const Sequence eased = ReadSequence(
	    OneShot(
	        "duration: 2\n    rail: [0, 0, 10]\n    fov: [{time: 0, value: 20}, {time: 1, value: 40, "
	        "easing: linear}, {time: 2, value: 60, easing: inQuad}]"),
	    "eased");
	CHECK(SampleSequence(eased, 0.25, {}, kGame, 45.0f).verticalFovDegrees == doctest::Approx(25.0f));
	CHECK(SampleSequence(eased, 1.5, {}, kGame, 45.0f).verticalFovDegrees == doctest::Approx(45.0f));
}


TEST_CASE("Sequence moves: a dolly zoom keeps its subject the same size to a pixel")
{
	// Two metres up the lander, on a frame of 2160 lines that takes in seven.
	constexpr double kLines = 2160.0;
	const auto lines = [&](const SequenceView &view, const glm::dvec3 &subject, double aspect)
	{
		const glm::dvec3 up = view.pose.orientation * glm::dvec3{0.0, 1.0, 0.0};
		return kLines * (InFrame(view, subject - up, aspect).y - InFrame(view, subject + up, aspect).y);
	};
	const Sequence sequence = GroundSequence("moves");
	auto places = kGroundPlaces;
	float narrowest = 180.0f;
	float widest = 0.0f;
	for (double time = 0.0; time < 4.0; time += 0.1)
	{
		CAPTURE(time);

		// It moves too, and is held none the less.
		places["lander"] = kGroundPlaces.at("lander") + glm::dvec3{0.0, 0.3 * time, 0.2 * time};
		const SequenceView view =
		    SampleSequence(sequence, kDollyZoom + time, Placed(sequence, places), kGame, 45.0f);
		CHECK(std::abs(lines(view, places["lander"], 16.0 / 9.0) - kLines * 2.0 / 7.0) < 0.01);
		narrowest = std::min(narrowest, view.verticalFovDegrees);
		widest = std::max(widest, view.verticalFovDegrees);
	}
	CHECK(widest > 1.8f * narrowest);

	// Held off the centre, it is as large there.
	const Sequence framed = ReadSequence(
	    OneShot(
	        "duration: 1\n    rail: [[0, 1, 20], [0, 1, 5]]\n    lookAt: [0, 2, 0]\n    dollyZoom: 4\n"
	        "    framing: [0.2, 0.7]"),
	    "framed");
	for (double time = 0.0; time < 1.0; time += 0.1)
	{
		CAPTURE(time);
		const SequenceView view = SampleSequence(framed, time, {}, kGame, 45.0f, {.aspect = 2.39});
		CHECK(std::abs(lines(view, {0.0, 2.0, 0.0}, 2.39) - kLines / 2.0) < 0.01);
		CheckNear(
		    InFrame(view, {0.0, 2.0, 0.0}, 2.39), {0.2, 0.7, InFrame(view, {0.0, 2.0, 0.0}, 2.39).z},
		    1e-6);
	}

	// Come up to what it looks at, it opens no wider than a picture.
	const Sequence reached = ReadSequence(
	    OneShot("duration: 1\n    rail: [0, 0, 0]\n    lookAt: [0, 0, 0]\n    dollyZoom: 4"),
	    "reached");
	CHECK(SampleSequence(reached, 0.5, {}, kGame, 45.0f).verticalFovDegrees == doctest::Approx(150.0f));
}


TEST_CASE("Sequence moves: a subject is held where in the frame it is asked, level, whatever the shape")
{
	const Sequence sequence = GroundSequence("moves");
	const std::vector<glm::dmat4> roles = Placed(sequence, kGroundPlaces);
	for (const double aspect : {16.0 / 9.0, 4.0 / 3.0, 0.5})
		for (double time = 0.0; time < 4.0; time += 0.25)
		{
			CAPTURE(aspect);
			CAPTURE(time);
			const SequenceView view =
			    SampleSequence(sequence, kFraming + time, roles, kGame, 45.0f, {.aspect = aspect});
			const glm::dvec3 held = InFrame(view, kGroundPlaces.at("lander"), aspect);
			CHECK(std::abs(held.x - 0.3) < 1e-6);
			CHECK(std::abs(held.y - 0.6) < 1e-6);
			CHECK(std::abs((view.pose.orientation * glm::dvec3{1.0, 0.0, 0.0}).y) < 1e-9);
		}

	// Its focus is pulled by metres, from the shot's first to its second.
	const auto focus = [&](double time)
	{ return SampleSequence(sequence, kFraming + time, roles, kGame, 45.0f).focus; };
	CHECK(focus(0.0) == 11.3f);
	CHECK(focus(2.0) == doctest::Approx(8.85f));
	CHECK(focus(3.999999) == doctest::Approx(6.4f));

	// Rolled, it is held there still.
	const Sequence rolled = ReadSequence(
	    OneShot(
	        "duration: 1\n    rail: [3, 4, 5]\n    lookAt: [0, 0, 0]\n    roll: 30\n    framing: [0.8, "
	        "0.25]"),
	    "rolled");
	const glm::dvec3 held = InFrame(SampleSequence(rolled, 0.5, {}, kGame, 45.0f), glm::dvec3{0.0});
	CHECK(std::abs(held.x - 0.8) < 1e-6);
	CHECK(std::abs(held.y - 0.25) < 1e-6);
}


TEST_CASE("Sequence moves: a hand's sway is its seed's, small, and closes on itself")
{
	const Sequence sequence = GroundSequence("moves");
	const std::vector<glm::dmat4> roles = Placed(sequence, kGroundPlaces);
	Sequence still = sequence;
	still.shots.at(5).handheld.strength = 0.0f;
	Sequence other = sequence;
	other.shots.at(5).handheld.seed = 8;
	const auto sample = [&](const Sequence &from, double time)
	{ return SampleSequence(from, kHandheld + time, roles, kGame, 45.0f).pose; };
	const auto turn = [](const CameraPose &a, const CameraPose &b)
	{ return glm::degrees(std::acos(std::min(1.0, glm::dot(Forward(a), Forward(b))))); };

	double furthest = 0.0;
	double drift = 0.0;
	double apart = 0.0;
	double quickest = 0.0;
	constexpr double kFrame = 1.0 / 60.0;
	for (double time = 0.0; time < 4.0 - kFrame; time += kFrame)
	{
		const CameraPose held = sample(sequence, time);
		CHECK(held.orientation == sample(GroundSequence("moves"), time).orientation);
		furthest = std::max(furthest, turn(held, sample(still, time)));
		drift = std::max(drift, glm::length(held.position - sample(still, time).position));
		apart = std::max(apart, turn(held, sample(other, time)));
		quickest = std::max(quickest, turn(held, sample(sequence, time + kFrame)));
	}
	CHECK(furthest > 0.1);
	CHECK(furthest < 1.0);
	CHECK(drift > 0.002);
	CHECK(drift < 0.03);
	CHECK(apart > 0.1);

	// A steady hand turns by under three degrees a second.
	CHECK(quickest / kFrame < 3.0);

	// The shot's end is its start, so played round it goes on with no step.
	const Sequence alone = ReadSequence(
	    OneShot("duration: 3.7\n    rail: [0, 0, 5]\n    handheld: {strength: 2, speed: 1.5, seed: 3}"),
	    "alone");
	const CameraPose first = SampleSequence(alone, 0.0, {}, kGame, 45.0f, {.ends = false}).pose;
	const CameraPose last = SampleSequence(alone, 3.7, {}, kGame, 45.0f, {.ends = false}).pose;
	CheckNear(first.position, last.position, 1e-9);
	CheckNear(Forward(first), Forward(last), 1e-9);
	CHECK(turn(first, SampleSequence(alone, 1.0, {}, kGame, 45.0f, {.ends = false}).pose) > 0.05);

	// The strength alone is the short way of it.
	CHECK(
	    ReadSequence(OneShot("duration: 1\n    rail: [0, 0, 5]\n    handheld: 0.5"), "short")
	        .shots[0]
	        .handheld.strength == 0.5f);
}


TEST_CASE("Sequence moves: a sequence goes there and back with no step, until it is let end")
{
	const Scratch scratch;
	Stage stage{scratch.Directory()};
	stage.Place("lander", kGroundPlaces.at("lander"));
	stage.Play("moves-back");
	std::vector<SequenceEventFired> events;
	constexpr double kFrame = 0.03;
	const Sequence sequence = GroundSequence("moves-back");
	const std::vector<glm::dmat4> roles = Placed(sequence, kGroundPlaces);

	// Four seconds there and four back, twice and a half round: at each frame it is where the file has
	// it at that time, and it never moves further in one than its rail is flown at.
	double furthest = 0.0;
	double clock = 0.0;
	glm::dvec3 last = stage.registry.get<SequencePlayerComponent>(stage.camera).pose.position;
	while (clock < 20.0)
	{
		stage.system.Update(stage.registry, kFrame, &events);
		clock += kFrame;
		CAPTURE(clock);
		REQUIRE(stage.registry.all_of<SequencePlayerComponent>(stage.camera));
		const auto &player = stage.registry.get<SequencePlayerComponent>(stage.camera);
		const double phase = std::fmod(clock, 8.0);
		const double expected = phase < 4.0 ? phase : 8.0 - phase;
		CHECK(player.time == doctest::Approx(expected).epsilon(1e-6));
		CHECK(player.weight == 1.0f);
		CheckNear(
		    player.pose.position,
		    SampleSequence(sequence, expected, roles, kGame, 45.0f, {.ends = false}).pose.position,
		    1e-5);
		furthest = std::max(furthest, glm::length(player.pose.position - last));
		last = player.pose.position;
	}

	// An easing in and out of a cube is at its quickest three times its mean speed.
	CHECK(furthest < 1.05 * 3.0 * sequence.shots[0].lengths.back() / 4.0 * kFrame);

	// Its event is heard on the way there alone: at 2, 10 and 18 s.
	REQUIRE(events.size() == 3);
	CHECK(events[2].name == "moves.risen");

	// Set to play once, it goes back to its start if it is on its way, there again, and is over.
	auto &player = stage.registry.get<SequencePlayerComponent>(stage.camera);
	player.time = 1.0;
	player.backward = true;
	player.loop = SequenceLoop::Once;
	int frames = 0;
	for (; frames < 400 && stage.registry.all_of<SequencePlayerComponent>(stage.camera); ++frames)
		stage.system.Update(stage.registry, kFrame, &events);
	CHECK(frames == static_cast<int>(std::ceil(5.0 / kFrame)));
	CHECK(events.size() == 4);
}


TEST_CASE("Sequence moves: a player over a terrain says where its camera will be, a cut's place too")
{
	const Scratch scratch;
	scratch.Put(
	    "cinematics/cut.sequence.yaml",
	    "version: 1\nshots:\n  - {duration: 12, rail: [1, 0, 0], lookAt: [1, 0, 9]}\n"
	    "  - {duration: 4, rail: [5000, 0, 0], lookAt: [0, 0, 0]}\n");
	Stage stage{scratch.Directory()};
	SequencePlayerComponent &player = stage.Play("cut");
	const auto at = [&](double time, bool backward, SequenceLoop loop)
	{
		player.time = time;
		player.backward = backward;
		player.loop = loop;
		stage.system.Update(stage.registry, 0.0, nullptr);
		return player.ahead;
	};
	const auto has = [](const std::vector<glm::dvec3> &places, const glm::dvec3 &place)
	{
		return std::ranges::any_of(
		    places, [&](const glm::dvec3 &each) { return glm::distance(each, place) < 1e-6; });
	};
	const glm::dvec3 first{1.0, 0.0, 0.0};
	const glm::dvec3 second{5000.0, 0.0, 0.0};
	CHECK(at(5.0, false, SequenceLoop::Once).empty());
	stage.registry.emplace<TerrainComponent>(stage.registry.create());

	// Ten seconds before the cut, and before the game's camera is back.
	CHECK(at(1.0, false, SequenceLoop::Once).empty());
	CHECK(has(at(2.5, false, SequenceLoop::Once), second));
	CHECK_FALSE(has(at(5.5, false, SequenceLoop::Once), kGame.position));
	CHECK(has(at(6.5, false, SequenceLoop::Once), kGame.position));

	// Round it is at its first shot again, and so it is on its way back, and never the game's.
	CHECK_FALSE(has(at(13.0, false, SequenceLoop::Once), first));
	CHECK(has(at(13.0, false, SequenceLoop::Round), first));
	CHECK(has(at(13.0, false, SequenceLoop::Back), first));
	CHECK(has(at(15.0, true, SequenceLoop::Back), first));
	CHECK_FALSE(has(at(15.0, true, SequenceLoop::Back), kGame.position));

	// Let end on its way back, it plays all of it again before it is over.
	CHECK_FALSE(has(at(1.0, true, SequenceLoop::Once), kGame.position));
}


TEST_CASE("Sequence moves: a sequence played round goes on from its end, its tags held each time")
{
	// A ring round the origin that ends where it starts, begun with a blend from the game's camera; and
	// two shots, whose first is blended to from the last once they have been round.
	const Scratch scratch;
	scratch.Put(
	    "cinematics/ring.sequence.yaml",
	    OneShot(
	        "duration: 2\n    blend: 0.5\n    easing: linear\n    handheld: 1\n"
	        "    rail: [[5, 0, 0], [0, 0, -5], [-5, 0, 0], [0, 0, 5], [5, 0, 0]]",
	        "loop: round\nblendOut: 1\nevents: [{time: 0, name: start}, {time: 2, name: end}]\n"
	        "tags: [{role: face, tag: speech, start: 0.5, end: 1}]\n"));
	scratch.Put(
	    "cinematics/pair.sequence.yaml", "version: 1\nloop: round\nshots:\n"
	                                     "  - duration: 1\n    blend: 1\n    rail: [0, 0, 5]\n"
	                                     "  - duration: 1\n    rail: [0, 0, 9]\n");
	Stage stage{scratch.Directory()};
	stage.Place("face", glm::dvec3{0.0});
	const entt::entity face = FindById(stage.registry, "face");
	stage.Play("ring");
	std::vector<SequenceEventFired> events;
	constexpr double kFrame = 0.02;
	const Sequence ring = ReadSequence(
	    OneShot("duration: 2\n    rail: [[5, 0, 0], [0, 0, -5], [-5, 0, 0], [0, 0, 5], [5, 0, 0]]"),
	    "ring");
	const double evenly = ring.shots[0].lengths.back() / 2.0 * kFrame;
	int held = 0;
	bool holding = false;
	glm::dvec3 last{0.0};
	for (int frame = 1; frame <= 350; ++frame)
	{
		CAPTURE(frame);
		stage.system.Update(stage.registry, kFrame, &events);
		const auto &player = stage.registry.get<SequencePlayerComponent>(stage.camera);
		const auto *pTags = stage.registry.try_get<Cues::TagsComponent>(face);
		const bool now = pTags != nullptr && !pTags->tags.empty();
		held += now && !holding ? 1 : 0;
		holding = now;

		// Once in from the game's camera it is all the sequence's, its last second too. Past the first
		// shot's blend, which later rounds make from the last shot's end, each frame is one along the
		// ring; and in it, and where the ring's ends meet, none is a step.
		if (frame * kFrame >= 2.6 && std::fmod(frame * kFrame, 2.0) > 0.52)
		{
			CHECK(player.weight == 1.0f);
			CHECK(glm::length(player.pose.position - last) == doctest::Approx(evenly).epsilon(0.05));
		}
		if (frame * kFrame > 0.5)
		{
			CHECK(player.weight == 1.0f);
			CHECK(glm::length(player.pose.position - last) < 0.7);
		}
		last = player.pose.position;
	}

	// Seven seconds: three ends, and four starts.
	CHECK(std::ranges::count(events, "start", &SequenceEventFired::name) == 4);
	CHECK(std::ranges::count(events, "end", &SequenceEventFired::name) == 3);
	CHECK(held == 4);

	// The first time round the first shot is blended from the game's camera, 50 m off; the next, from
	// the last shot's end, at 9.
	stage.Play("pair");
	const auto z = [&](double time)
	{
		auto &player = stage.registry.get<SequencePlayerComponent>(stage.camera);
		while (player.time + 1e-9 < time)
			stage.system.Update(stage.registry, 0.05, nullptr);
		return player.pose.position.z;
	};
	CHECK(z(0.5) == doctest::Approx(27.5).epsilon(0.02));
	CHECK(z(1.5) == doctest::Approx(9.0));
	while (stage.registry.get<SequencePlayerComponent>(stage.camera).time > 1.0)
		stage.system.Update(stage.registry, 0.05, nullptr);
	CHECK(z(0.5) == doctest::Approx(7.0).epsilon(0.02));
}


TEST_CASE("Sequence moves: a camera drawn in Blender is a shot, its place, its aim and its lens")
{
	// As scripts/make-test-models.py draws it (DRAWN), about the pad, in the engine's axes.
	const Scratch scratch;
	scratch.Put(
	    "cinematics/two.sequence.yaml", OneShot("duration: 1\n    camera: cinematics/none.glb"));
	Stage stage{scratch.Directory()};
	for (const auto &[id, place] : kGroundPlaces)
		stage.Place(id, place);
	auto &player = stage.Play("moves");
	REQUIRE(player.started);
	const glm::dvec3 pad = kGroundPlaces.at("pad");
	const auto fov = [](double lens)
	{ return 2.0 * glm::degrees(std::atan(36.0 / (16.0 / 9.0) / 2.0 / lens)); };
	struct Drawn
	{
		double time;
		glm::dvec3 place;
		double lens;
	};
	for (const Drawn &drawn :
	     {Drawn{0.0, {7.0, 1.2, -5.0}, 35.0}, Drawn{2.0, {8.0, 2.6, 1.0}, 35.0},
	      Drawn{4.0 - 1e-6, {4.0, 1.6, 6.0}, 70.0}})
	{
		CAPTURE(drawn.time);
		player.time = kDrawn + drawn.time;
		stage.system.Update(stage.registry, 0.0, nullptr);
		CheckNear(player.pose.position, pad + drawn.place, 1e-4);
		CheckNear(Forward(player.pose), glm::normalize(glm::dvec3{0.0, 1.6, 0.0} - drawn.place), 1e-4);
		CHECK(player.verticalFovDegrees == doctest::Approx(fov(drawn.lens)).epsilon(1e-4));
		CHECK(std::abs((player.pose.orientation * glm::dvec3{1.0, 0.0, 0.0}).y) < 1e-4);
	}

	// Its lens lengthens between its keys.
	player.time = kDrawn + 3.0;
	stage.system.Update(stage.registry, 0.0, nullptr);
	CHECK(player.verticalFovDegrees < fov(35.0) - 3.0);
	CHECK(player.verticalFovDegrees > fov(70.0) + 3.0);

	// One whose file is not there is reported, and the camera left to its rigs.
	stage.registry.replace<SequencePlayerComponent>(stage.camera).file = "cinematics/two.sequence.yaml";
	for (int load = 0; load < 4; ++load)
	{
		stage.system.Update(stage.registry, 0.1, nullptr);
		stage.worker.WaitIdle();
		stage.resources.Update();
	}
	CHECK_FALSE(stage.registry.all_of<SequencePlayerComponent>(stage.camera));
}


TEST_CASE("Sequence moves: what a shot cannot be told together, or by its keys, is refused")
{
	const auto refused = [](const std::string &shot, std::string_view why)
	{
		CAPTURE(shot);
		const std::string refusal = Refusal(OneShot("duration: 2\n    " + shot));
		CAPTURE(refusal);
		CHECK((why.empty() ? refusal.empty() : refusal.find(why) != std::string::npos));
	};
	const std::string at = "rail: [0, 0, 0]\n    ";
	refused(at + "fov: 40", "");
	refused(at + "fov: [{time: 0, value: 40}, {time: 2, value: 30}]", "");
	refused(at + "fov: [{time: 0, value: 40}, {time: 0, value: 30}]", "times rise within it");
	refused(at + "fov: [{time: 0, value: 40}, {time: 2.1, value: 30}]", "times rise within it");
	refused(at + "fov: [{time: -1, value: 40}]", "times rise within it");
	refused(at + "fov: [{time: 0, value: 40}, 30]", "times rise within it");
	refused(at + "fov: [{value: 40, easing: linear}, 30]", "times rise within it");
	refused(at + "fov: [{time: 0, value: 190}]", "a field of view of");
	refused("rail: [{time: 0, at: [0, 0, 0]}, [0, 0, 1]]", "a rail whose keys");
	refused("rail: [{time: 1, at: [0, 0, 0]}, {time: 0, at: [0, 0, 1]}]", "a rail whose keys");
	refused("rail: [{time: 0, at: [0, 0, 0]}, {time: 1, at: [0, 0, 0]}]", "");
	refused(at + "lookAt: [[0, 0, 1], [0, 1, 1]]", "");
	refused(at + "lookAt: [[0, 0, 1], [0, 1, 1], [0, 2, 1]]", "looks at");
	refused(at + "pan: [0, .inf]", "a pan of");
	refused(at + "tilt: [0, 1, 2]", "a tilt of");
	refused(at + "pan: 10\n    look: ship", "turned by a pan or a tilt and looks");
	refused(at + "tilt: 10\n    framing: [0.5, 0.5]", "turned by a pan or a tilt and looks");
	refused(at + "pan: 10\n    aperture: 2", "no point it looks at to be focused on");
	refused(at + "pan: 10\n    aperture: 2\n    focus: 3", "");
	refused(at + "dollyZoom: 4\n    fov: 30", "a dolly zoom and a field of view");
	refused(at + "dollyZoom: 0", "a dolly zoom of other than metres");
	refused(at + "framing: [0.5, 1.1]", "a framing of other than");
	refused(at + "framing: [.nan, 0.5]", "a framing of other than");
	refused(at + "lag: 1", "a lag that is not seconds behind a role");
	refused(at + "follow: ship\n    lag: -1", "a lag that is not seconds behind a role");
	refused(at + "handheld: -1", "handheld by a strength");
	refused(at + "handheld: {speed: 0}", "handheld by a strength");
	refused(at + "aperture: 2\n    focus: [{role: ship}, {role: pad}]", "");
	refused(at + "aperture: 2\n    focus: [{value: 3, role: ship}]", "a focus of other");
	refused(at + "aperture: 2\n    focus: [{time: 1}]", "a focus of other");
	refused(at + "camera: cinematics/drawn.glb", "a glTF's camera and a rail");
	refused("camera: cinematics/drawn.glb\n    roll: 3", "a glTF's camera and a rail");
	refused("camera: cinematics/drawn.glb\n    handheld: 1", "");
	CHECK(Refusal(OneShot("duration: 2\n    rail: [0, 0, 0]", "loop: sideways\n")) != "");
}


namespace
{
// Three lamps lit in turn at half a second, and a tube that fails from one second and is not held.
const std::string kLamps = OneShot("duration: 4\n    rail: [0, 0, 5]", R"(lights:
  - roles: [lamp-1, lamp-2, lamp-3]
    delay: 0.25
    brightness: [{time: 0, value: 0}, {time: 0.5, value: 1, easing: step}, {time: 1, value: 1.5}]
    color: [[1, 0.5, 0.25]]
    hold: true
  - roles: [tube]
    flicker: {kind: tube, start: 1, strikes: 3, seed: 5}
events:
  - {time: 0.5, name: clunk, role: lamp-1}
)");


// The stage with its lamps placed, the sequence of that text playing and in.
struct LampStage : Stage
{
	LampStage(const Scratch &scratch, const std::string &text) : Stage{scratch.Directory()}
	{
		scratch.Put("cinematics/lamps.sequence.yaml", text);
		for (const char *pName : {"lamp-1", "lamp-2", "lamp-3", "tube"})
		{
			Place(pName, glm::dvec3{0.0});
			registry.emplace<LightComponent>(FindById(registry, pName)).active = false;
		}
		Play("lamps");
	}

	const LightLevelComponent *Level(const char *pName)
	{
		return registry.try_get<LightLevelComponent>(FindById(registry, pName));
	}

	double Time()
	{
		return registry.get<SequencePlayerComponent>(camera).time;
	}
};
} // namespace


TEST_CASE("Sequence lights: a line lights a bank in turn, and holds it or gives it back at the end")
{
	const Scratch scratch;
	LampStage stage{scratch, kLamps};
	std::vector<SequenceEventFired> events;
	constexpr double kFrame = 1.0 / 60.0;
	std::vector<double> arcs;
	std::array<double, 3> lit{};
	while (stage.registry.all_of<SequencePlayerComponent>(stage.camera))
	{
		stage.system.Update(stage.registry, kFrame, &events);
		if (!stage.registry.all_of<SequencePlayerComponent>(stage.camera))
			break;
		for (std::size_t lamp = 0; lamp < lit.size(); ++lamp)
			if (lit[lamp] == 0.0 &&
			    stage.Level(std::format("lamp-{}", lamp + 1).c_str())->brightness > 0.0f)
				lit[lamp] = stage.Time();
		for (const LightArc &arc : stage.Level("tube")->arcs)
			if (arc.strike)
				arcs.push_back(stage.Time() - arc.age);
	}

	// Each at its own time, in the first frame at or past it, and its event from the lamp in the next
	// at the latest.
	for (std::size_t lamp = 0; lamp < lit.size(); ++lamp)
	{
		const double due = 0.5 + 0.25 * static_cast<double>(lamp);
		CHECK(lit[lamp] >= due - 1e-6);
		CHECK(lit[lamp] < due + kFrame);
	}
	REQUIRE(events.size() == 1);
	CHECK(events[0].entity == FindById(stage.registry, "lamp-1"));

	// The tube's strikes are its flicker's, one more than it goes out, whatever the frames.
	std::vector<double> strikes;
	for (const Math::FlickerArc &arc : Math::ArcsBetween(
	         {.kind = Math::FlickerKind::Tube, .seed = 5, .start = 1.0, .strikes = 3}, 0, 4))
		if (arc.strike)
			strikes.push_back(arc.time);
	REQUIRE(arcs.size() == 4);
	REQUIRE(strikes.size() == 4);
	for (std::size_t strike = 0; strike < arcs.size(); ++strike)
		CHECK(arcs[strike] == doctest::Approx(strikes[strike]).epsilon(1e-6));

	// Over: the bank is held at its last keys, lit though the scene has it off, and the tube is the
	// scene's.
	stage.system.Update(stage.registry, kFrame, &events);
	const entt::entity last = FindById(stage.registry, "lamp-3");
	REQUIRE(stage.Level("lamp-3") != nullptr);
	const LightOutput held =
	    LightOutputAt(stage.registry.get<LightComponent>(last), stage.Level("lamp-3"), {});
	CHECK(held.share == doctest::Approx(1.5f));
	CHECK(held.color == glm::vec3{1.0f, 0.5f, 0.25f});
	CHECK(stage.Level("tube") == nullptr);
	const LightComponent &tube = stage.registry.get<LightComponent>(FindById(stage.registry, "tube"));
	CHECK(LightOutputAt(tube, nullptr, {}).share == 0.0f);
}


TEST_CASE("Sequence lights: stopped on its way, what is not held goes back, and a file is refused")
{
	const Scratch scratch;
	LampStage stage{scratch, kLamps};
	stage.system.Update(stage.registry, 0.05);
	REQUIRE(stage.Level("tube") != nullptr);
	stage.registry.clear<SequencePlayerComponent>();
	stage.system.Update(stage.registry, 0.05);
	CHECK(stage.Level("tube") == nullptr);
	CHECK(stage.Level("lamp-1") != nullptr);

	const auto refused = [](const std::string &light)
	{ return Refusal(OneShot("duration: 2\n    rail: [0, 0, 5]", "lights: [" + light + "]\n")); };
	CHECK(refused("{roles: [a], brightness: [{time: 0, value: 0}, {time: 1, value: 1}]}").empty());
	for (const char *pLight :
	     {"{roles: []}", "{roles: [a, a]}", "{roles: [a]}, {roles: [a]}", "{roles: [a], delay: -1}",
	      "{roles: [a], brightness: [-1]}", "{roles: [a], color: [[1, -1, 1]]}",
	      "{roles: [a], brightness: [{time: 3, value: 1}]}",
	      "{roles: [a], flicker: {kind: tube, strikes: 101}}"})
	{
		CAPTURE(pLight);
		CHECK_FALSE(refused(pLight).empty());
	}
}


TEST_CASE("Sequence lights: keys that are dark both ways stay dark, flashing held down or not")
{
	// Nothing with white, then full with black, every sixth of a second, over between the moments.
	std::string brightness;
	std::string color;
	for (int key = 0; key < 12; ++key)
	{
		const double time = key == 0 ? 0.0 : (2 * key - 1) / 12.0;
		brightness += std::format("{{time: {}, value: {}, easing: step}}, ", time, key % 2);
		color += std::format(
		    "{{time: {}, value: [{}, {}, {}], easing: step}}, ", time, 1 - key % 2, 1 - key % 2,
		    1 - key % 2);
	}
	const Scratch scratch;
	const std::string opposed = OneShot(
	    "duration: 4\n    rail: [0, 0, 5]",
	    std::format(
	        "lights:\n  - roles: [tube]\n    brightness: [{}]\n    color: [{}]\n", brightness, color));
	for (const bool calm : {false, true})
	{
		CAPTURE(calm);
		LampStage stage{scratch, opposed};
		const LightComponent &tube =
		    stage.registry.get<LightComponent>(FindById(stage.registry, "tube"));
		constexpr double kFrame = 1.0 / 60.0;
		double now = 100.0 - kFrame;
		float most = 0.0f;
		for (int frame = 0; frame < 110; ++frame)
		{
			now += kFrame;
			stage.system.Update(
			    stage.registry, kFrame, nullptr, 1.0, calm ? std::optional{now} : std::nullopt);
			const LightOutput output = LightOutputAt(tube, stage.Level("tube"), {now, calm});
			const glm::vec3 emitted = output.color * output.share;
			most = std::max({most, emitted.r, emitted.g, emitted.b});
		}
		CHECK(most == 0.0f);
	}
}


TEST_CASE("Sequence lights: held down, level, colour and animation together flash no more than thrice")
{
	const Scratch scratch;
	for (const double step : {1.0 / 6.0, 0.25, 0.4})
		for (const double period : {1.0 / 6.0, 1.0 / 3.0, 0.7})
		{
			CAPTURE(step);
			CAPTURE(period);
			std::string brightness;
			std::string color;
			for (int key = 0; key * step < 5.0; ++key)
			{
				const double time = key == 0 ? 0.0 : (key - 0.5) * step;
				brightness += std::format("{{time: {}, value: {}, easing: step}}, ", time, key % 2);

				// One channel against the level, one with it, one by thirds.
				color += std::format(
				    "{{time: {}, value: [{}, {}, {}], easing: step}}, ", time, 1 - key % 2, key % 2,
				    key % 3 == 0 ? 1 : 0);
			}
			LampStage stage{
			    scratch, OneShot(
			                 "duration: 6\n    rail: [0, 0, 5]",
			                 std::format(
			                     "lights:\n  - roles: [tube]\n    brightness: [{}]\n    color: [{}]\n",
			                     brightness, color))};
			LightComponent &tube = stage.registry.get<LightComponent>(FindById(stage.registry, "tube"));
			tube.animation = LightAnimation{};
			tube.animation->wave = Math::Wave::Square;
			tube.animation->period = period;
			constexpr double kFrame = 1.0 / 120.0;
			double now = 100.0 - kFrame;
			std::array<float, 3> last{};
			std::array<int, 3> way{};
			std::array<int, 3> turns{};
			for (int frame = 0; frame < 600; ++frame)
			{
				now += kFrame;
				stage.system.Update(stage.registry, kFrame, nullptr, 1.0, now);
				const LightOutput output = LightOutputAt(tube, stage.Level("tube"), {now, true});
				for (std::size_t channel = 0; channel < 3; ++channel)
				{
					const float emitted =
					    output.color[static_cast<glm::length_t>(channel)] * output.share;
					const float change = frame == 0 ? 0.0f : emitted - last[channel];
					const int next = change > 1e-4f ? 1 : change < -1e-4f ? -1 : way[channel];
					turns[channel] += next != way[channel] ? 1 : 0;
					way[channel] = next;
					last[channel] = emitted;
				}
			}
			// Five seconds of six turns at most, two a flash.
			CHECK(std::ranges::max(turns) <= 5 * 6 + 1);
		}
}


TEST_CASE("Sequence lights: with flashing held down a tube turns six times a second at most, arcs kept")
{
	const Scratch scratch;
	const std::string failing = OneShot("duration: 8\n    rail: [0, 0, 5]", R"(lights:
  - roles: [tube]
    flicker: {kind: tube, start: 0, strikes: 20, seed: 5}
)");
	const auto play = [&](bool calm, int &strikes)
	{
		LampStage stage{scratch, failing};
		std::vector<float> shown;
		constexpr double kFrame = 1.0 / 60.0;
		double now = 100.0;
		for (int frame = 0; frame < 300; ++frame)
		{
			now += kFrame;
			stage.system.Update(
			    stage.registry, kFrame, nullptr, 1.0, calm ? std::optional{now} : std::nullopt);
			shown.push_back(stage.Level("tube")->brightness);
			strikes += static_cast<int>(
			    std::ranges::count(stage.Level("tube")->arcs, true, &LightArc::strike));
		}
		int turns = 0;
		int way = 0;
		for (std::size_t frame = 1; frame < shown.size(); ++frame)
		{
			const float step = shown[frame] - shown[frame - 1];
			const int next = step > 1e-4f ? 1 : step < -1e-4f ? -1 : way;
			turns += next != way ? 1 : 0;
			way = next;
		}
		return turns;
	};
	int strikes = 0;
	int calmed = 0;
	CHECK(play(false, strikes) > 40);
	CHECK(play(true, calmed) <= 5 * 6 + 1);
	CHECK(strikes > 5);
	CHECK(calmed == strikes);
}
