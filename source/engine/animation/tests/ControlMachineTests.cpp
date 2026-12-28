#include <doctest/doctest.h>

#include <entt/entt.hpp>

#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <jettison/animation/Components.h>
#include <jettison/animation/ControlFile.h>
#include <jettison/animation/Playback.h>
#include <jettison/animation/Rig.h>
#include <jettison/cues/Tags.h>
#include <jettison/serialise/Archive.h>

using namespace Jettison::Animation;

namespace
{
constexpr float kFrame = 1.0f / 64.0f;

// A person who stands, turns, jumps, falls and lands, and sits over all of it.
constexpr std::string_view kMoves = R"(version: 1
layers:
  - name: body
rules:
  - {all: [body.seated], layer: body, clip: Sit, fade: 0.25}
  - {layer: body, machine: moves, fade: 0.5}
machines:
  - name: moves
    states:
      - name: ground
        clip: Stand
        ways:
          - {to: jump, all: [body.airborne], above: {rise: 1}, fade: 0.125}
          - {to: fall, all: [body.airborne], after: 0.125, fade: 0.25}
          - {to: turn, above: {turn: 60}, below: {speed: 0.2}}
      - name: jump
        clip: Jump
        loop: false
        ways:
          - {to: land, none: [body.airborne], fade: 0}
          - {to: fall, below: {rise: 0}, fade: 0.25}
      - name: fall
        clip: Fall
        ways:
          - {to: land, none: [body.airborne], fade: 0}
      - name: land
        clip: Land
        loop: false
        ways:
          - {to: ground, above: {speed: 0.5}}
          - {to: ground, at: end}
      - name: turn
        clip: Turn
        ways:
          - {to: ground, below: {turn: 30}}
)";


// A clip that moves the rig's one node along x, from one place to another.
Clip Slide(std::string name, float seconds, float from, float to, std::vector<ClipEvent> events = {})
{
	Track track;
	track.times = {0.0f, seconds};
	track.values = {{from, 0.0f, 0.0f, 0.0f}, {to, 0.0f, 0.0f, 0.0f}};
	return {std::move(name), seconds, {std::move(track)}, std::move(events)};
}


// What the game gives a character, and the character run a frame at a time as the scene's update runs
// it.
struct Mover
{
	Rig rig;
	ControlFile file;
	AnimationControlComponent control;
	entt::registry scene;
	entt::entity entity{scene.create()};
	ValuesComponent values;
	glm::vec3 velocity{0.0f};
	SkeletonComponent skeleton;


	explicit Mover(std::string_view text) : file{ReadControlFile(text, "test.control.yaml")}
	{
		rig.nodes = {{}};
		rig.nodeNames = {"root"};
		rig.clips = {
		    Slide("Stand", 1.0f, 0.0f, 0.0f),
		    Slide("Jump", 0.25f, 1.0f, 2.0f),
		    Slide("Fall", 1.0f, 5.0f, 5.0f),
		    Slide("Land", 0.25f, 3.0f, 3.0f, {{0.125f, "down"}}),
		    Slide("Turn", 1.0f, 7.0f, 7.0f),
		    Slide("Sit", 1.0f, 9.0f, 9.0f),
		    Slide("Strike", 0.5f, 10.0f, 11.0f, {{0.25f, "swung"}})};
	}


	void Frame(float seconds = kFrame, std::uint32_t revision = 1)
	{
		RunControl(
		    file, revision, scene.try_get<Jettison::Cues::TagsComponent>(entity), control, seconds,
		    nullptr, {&values, velocity});
		PoseRig(rig, nullptr, &control, nullptr, nullptr, seconds, skeleton);
	}


	void Run(float seconds)
	{
		for (float run = 0.0f; run < seconds; run += kFrame)
			Frame();
	}


	void Tag(std::string_view tag, bool held)
	{
		if (held)
			Jettison::Cues::HoldTag(scene, entity, tag);
		else
			Jettison::Cues::ReleaseTag(scene, entity, tag);
	}


	const ControlLayer &Layer() const
	{
		return control.layers[0];
	}


	const std::string &State() const
	{
		return control.layers[0].state;
	}


	float X() const
	{
		return skeleton.pose.nodes[0].translation.x;
	}
};
} // namespace


TEST_CASE("Control machine: its states, and the ways between them with what they ask")
{
	const ControlFile file = ReadControlFile(kMoves, "test.control.yaml");
	REQUIRE(file.machines.size() == 1);
	CHECK(file.rules[0].machine == kNoMachine);
	CHECK(file.rules[1].machine == 0);
	const std::vector<ControlState> &states = file.machines[0].states;
	REQUIRE(states.size() == 5);
	CHECK(states[1].name == "jump");
	CHECK(states[1].clip == "Jump");
	CHECK(!states[1].loop);
	REQUIRE(states[0].ways.size() == 3);
	CHECK(states[0].ways[0].to == 1);
	CHECK(states[0].ways[0].fade == 0.125f);
	CHECK(states[0].ways[0].why == "body.airborne, rise above 1");
	CHECK(states[0].ways[1].why == "body.airborne, for 0.125 s");
	CHECK(states[0].ways[2].limits[1].axis == BlendAxis::Speed);
	CHECK(states[3].ways[1].why == "Land ended");
	CHECK(file.values == std::vector<std::string>{"rise", "turn"});
}


TEST_CASE("Control machine: one that could not be played as written is refused, saying where")
{
	const auto machine = [](std::string_view states)
	{ return "version: 1\nmachines: [{name: m, states: [" + std::string{states} + "]}]"; };
	const std::vector<std::pair<std::string, std::string>> cases{
	    {"version: 1\nmachines: [{states: [{name: a}]}]", "machine names must be non-empty and unique"},
	    {"version: 1\nmachines: [{name: m, states: [{name: a}]}, {name: m, states: [{name: a}]}]",
	     "machine names must be non-empty and unique"},
	    {machine(""), "machine 'm' has no state"},
	    {machine("{name: a}, {name: a}"), "machine 'm', state 'a': state names must be"},
	    {machine("{name: a/b}"), "machine 'm', state 'a/b': state names must be"},
	    {machine("{name: a, clip: A, blend: b.yaml}"), "plays more than one of"},
	    {machine("{name: a, blend: ../b}"), "plays blend space '../b', which is not a virtual path"},
	    {machine("{name: a, machine: n}"), "plays machine 'n', which the file does not have"},
	    {machine("{name: a, machine: m}"), "machine 'm' plays itself"},
	    {machine("{name: a, speed: -1}"), "state 'a' plays at a speed that is negative"},
	    {machine("{name: a, ways: [{to: b, after: 1}]}"),
	     "state 'a' has a way to 'b', which is no state"},
	    {machine("{name: a}, {name: b}"), "state 'b' is led to by no way from 'a'"},
	    {machine("{name: a, ways: [{to: a}]}"), "machine 'm', state 'a', way 1 asks nothing"},
	    {machine("{name: a, clip: A, ways: [{to: a, at: end}]}"),
	     "way 1 waits for the end of what has none"},
	    {machine("{name: a, loop: false, ways: [{to: a, at: end}]}"),
	     "waits for the end of what has none"},
	    {machine("{name: a, ways: [{to: a, at: step}]}"),
	     "waits for an event of a state that plays nothing"},
	    {machine("{name: a, clip: A, ways: [{to: a, at: step, after: 1}]}"), "asks an event"},
	    {machine("{name: a, ways: [{to: a, after: -1}]}"), "waits for a time that is negative"},
	    {machine("{name: a, ways: [{to: a, after: 1, fade: -1}]}"),
	     "fades for a time that is negative"},
	    {machine("{name: a, ways: [{to: a, above: {rise: .nan}}]}"),
	     "asks 'rise' to be above a number"},
	    {machine("{name: a, ways: [{to: a, all: [up..on]}]}"), "names 'up..on', which is not a tag"},
	    {"version: 1\nrules: [{machine: m}]", "rule 1 plays machine 'm' on no layer"},
	    {"version: 1\nlayers: [{name: body}]\nrules: [{layer: body, machine: m}]",
	     "rule 1 plays machine 'm', which the file does not have"},
	    {"version: 1\nlayers: [{name: body}]\nrules: [{layer: body, machine: m, clip: A}]",
	     "rule 1 plays both a machine and something else"}};
	for (const auto &[text, expected] : cases)
	{
		CAPTURE(text);
		CHECK_THROWS_WITH_AS(
		    ReadControlFile(text, "bad.control.yaml"),
		    doctest::Contains("Control file 'bad.control.yaml': "), Jettison::Serialise::FormatError);
		CHECK_THROWS_WITH_AS(
		    ReadControlFile(text, "bad.control.yaml"), doctest::Contains(expected.c_str()),
		    Jettison::Serialise::FormatError);
	}

	// Nine machines, each playing the next twice over, come to 512 states.
	std::string doubled = "version: 1\nmachines:\n";
	for (int level = 0; level < 9; ++level)
		doubled += "  - {name: m" + std::to_string(level) + ", states: [{name: a, machine: m" +
		           std::to_string(level + 1) + ", ways: [{to: b, after: 1}]}, {name: b, machine: m" +
		           std::to_string(level + 1) + "}]}\n";
	doubled += "  - {name: m9, states: [{name: a}]}\n";
	CHECK_THROWS_WITH_AS(
	    ReadControlFile(doubled, "bad.control.yaml"),
	    doctest::Contains("machine 'm0' comes to more than 256 states"),
	    Jettison::Serialise::FormatError);
}


TEST_CASE(
    "Control machine: a jump rises, falls and lands, a landing is run through, and a rule sits it")
{
	const auto play = [](std::vector<std::string> &states, std::vector<float> &places)
	{
		Mover mover{kMoves};
		const auto run = [&](float seconds)
		{
			for (float time = 0.0f; time < seconds; time += kFrame)
			{
				mover.Frame();
				places.push_back(mover.X());
				if (states.empty() || states.back() != mover.State())
					states.push_back(mover.State());
			}
		};
		run(0.5f);

		// Up, over and down, and the landing stood up from as its clip ends.
		mover.Tag("body.airborne", true);
		mover.values.values["rise"] = 3.0f;
		run(0.3f);
		mover.values.values["rise"] = -1.0f;
		run(0.3f);
		mover.Tag("body.airborne", false);
		run(0.125f);
		CHECK(mover.State() == "land");
		run(0.25f);

		// In the air for a frame or two, as off a kerb, and then for long enough.
		mover.Tag("body.airborne", true);
		run(0.0625f);
		mover.Tag("body.airborne", false);
		run(0.0625f);
		mover.Tag("body.airborne", true);
		run(0.0625f);
		CHECK(mover.State() == "ground");
		run(0.125f);
		CHECK(mover.State() == "fall");

		// Landed at a run: the landing is left the frame after.
		mover.Tag("body.airborne", false);
		mover.velocity.z = 3.0f;
		run(2.0f * kFrame);
		CHECK(mover.State() == "ground");
		mover.velocity.z = 0.0f;
		mover.values.values["turn"] = 90.0f;
		run(0.25f);
		mover.values.values["turn"] = 45.0f;
		run(0.25f);
		CHECK(mover.State() == "turn");
		mover.values.values["turn"] = 0.0f;
		run(0.25f);

		// A rule over the machine's takes the layer from any state, and the machine starts afresh
		// after.
		mover.values.values["turn"] = 90.0f;
		run(0.25f);
		mover.Tag("body.seated", true);
		run(0.5f);
		CHECK(mover.X() == 9.0f);
		mover.values.values["turn"] = 0.0f;
		mover.Tag("body.seated", false);
		run(0.6f);
		CHECK(mover.X() == 0.0f);

		// What it left is told, the oldest let go.
		REQUIRE(mover.Layer().changes.size() == kControlChanges);
		const ControlChange &sat = mover.Layer().changes[6];
		CHECK(sat.from == "turn");
		CHECK(sat.to == "rule 1");
		CHECK(sat.why.empty());
		const ControlChange &stood = mover.Layer().changes[4];
		CHECK(stood.from == "turn");
		CHECK(stood.why == "turn below 30");
		CHECK(stood.seconds == doctest::Approx(0.5f).epsilon(0.05));
	};
	std::vector<std::string> states;
	std::vector<float> places;
	play(states, places);
	CHECK(
	    states == std::vector<std::string>{
	                  "ground", "jump", "fall", "land", "ground", "fall", "land", "ground", "turn",
	                  "ground", "turn", "", "ground"});
	std::vector<std::string> again;
	std::vector<float> placesAgain;
	play(again, placesAgain);
	CHECK(again == states);
	CHECK(placesAgain == places);
}


TEST_CASE(
    "Control machine: a fade is broken off from the pose shown, or played whole when a way says so")
{
	constexpr std::string_view kText = R"(version: 1
layers: [{name: body}]
rules: [{layer: body, machine: m}]
machines:
  - name: m
    states:
      - name: a
        clip: Stand
        ways:
          - {to: b, all: [go], fade: 1}
          - {to: b, all: [go.whole], fade: 1, whole: true}
      - name: b
        clip: Fall
        ways:
          - {to: a, all: [back], fade: 0.5}
)";
	for (const bool whole : {false, true})
	{
		CAPTURE(whole);
		std::string text{kText};
		if (whole)
			text.replace(text.find("{to: b, all: [go], fade: 1}"), 27, "{to: b, all: [other]}");
		Mover mover{text};
		mover.Frame();
		mover.Tag("go.whole", true);
		mover.Frame(0.25f);
		mover.Frame(0.25f);
		CHECK(mover.X() == doctest::Approx(2.5f));
		mover.Tag("go.whole", false);
		mover.Tag("back", true);
		mover.Frame(0.25f);
		CHECK(mover.State() == (whole ? "b" : "a"));
		CHECK(mover.X() == doctest::Approx(whole ? 3.75f : 1.25f));
		mover.Frame(0.25f);
		CHECK(mover.X() == doctest::Approx(whole ? 5.0f : 0.0f));
		mover.Frame(0.25f);
		CHECK(mover.State() == "a");
	}
}


TEST_CASE(
    "Control machine: a clip's event opens a way the frame after, and a state entered again starts "
    "again")
{
	Mover mover{R"(version: 1
layers: [{name: body}]
rules: [{layer: body, machine: m, weight: 0}]
machines:
  - name: m
    states:
      - name: strike
        clip: Strike
        loop: false
        ways:
          - {to: strike, at: swung, all: [again], fade: 0.25}
          - {to: rest, at: end}
      - {name: rest}
)"};
	mover.Tag("again", true);
	mover.Frame(0.125f);
	mover.Frame(0.1875f);
	CHECK(mover.Layer().layer.player.time == 0.3125f);

	// Heard though the layer weighs nothing, where what listens for clips' events hears none.
	CHECK(mover.Layer().events == std::vector<std::string>{"swung"});
	CHECK(mover.skeleton.events.empty());
	mover.Frame(0.125f);
	CHECK(mover.Layer().layer.player.time == 0.125f);
	CHECK(mover.Layer().layer.player.fadeLeft == 0.125f);
	CHECK(mover.Layer().changes.back().why == "again, event swung");

	// Missed as nothing asked for it then, so the clip plays out.
	mover.Tag("again", false);
	mover.Frame(0.1875f);
	mover.Frame(0.125f);
	mover.Tag("again", true);
	mover.Frame(0.125f);
	CHECK(mover.State() == "strike");
	mover.Frame(0.125f);
	CHECK(mover.State() == "rest");

	// A clip the rig has not is over at once, rather than waited on for ever.
	mover.rig.clips.pop_back();
	mover.control = {};
	mover.Frame();
	mover.Frame();
	CHECK(mover.State() == "rest");
}


TEST_CASE("Control machine: a state's own machine is laid out in it, the state's ways ahead of its own")
{
	Mover mover{R"(version: 1
layers: [{name: body}]
rules: [{layer: body, machine: body}]
machines:
  - name: body
    states:
      - name: ground
        machine: gaits
        ways:
          - {to: fall, all: [airborne], fade: 0}
      - name: fall
        clip: Fall
        ways:
          - {to: ground, none: [airborne], fade: 0}
  - name: gaits
    states:
      - name: stand
        clip: Stand
        ways:
          - {to: turn, any: [turning, airborne], fade: 0}
      - name: turn
        clip: Turn
        ways:
          - {to: stand, none: [turning], fade: 0}
)"};
	const std::vector<ControlState> &states = mover.file.machines[0].states;
	REQUIRE(states.size() == 3);
	CHECK(states[0].name == "ground/stand");
	CHECK(states[1].name == "ground/turn");
	CHECK(states[1].ways[0].outer);
	CHECK(states[1].ways[0].to == 2);
	CHECK(!states[1].ways[1].outer);
	CHECK(states[1].ways[1].to == 0);
	CHECK(states[2].ways[0].to == 0);
	CHECK(mover.file.machines[1].states.size() == 2);
	mover.Frame();
	CHECK(mover.State() == "ground/stand");
	mover.Tag("turning", true);
	mover.Frame();
	CHECK(mover.State() == "ground/turn");
	mover.Tag("airborne", true);
	mover.Frame();
	CHECK(mover.State() == "fall");
	mover.Tag("airborne", false);
	mover.Frame();
	CHECK(mover.State() == "ground/stand");
}


TEST_CASE("Control machine: a file read again keeps the state it is in, unless it has it no longer")
{
	Mover mover{kMoves};
	mover.Frame();
	mover.Tag("body.airborne", true);
	mover.values.values["rise"] = 3.0f;
	mover.Run(0.1875f);
	REQUIRE(mover.State() == "jump");
	const float time = mover.Layer().layer.player.time;
	const std::size_t changes = mover.Layer().changes.size();

	// A state put before it, and what it plays slowed: the clip goes on from where it was.
	std::string edited{kMoves};
	edited.insert(
	    edited.find("      - name: jump"),
	    "      - {name: crouch, clip: Land, ways: [{to: jump, after: 1}]}\n");
	edited.replace(edited.find("to: turn,"), 9, "to: crouch,");
	edited.replace(
	    edited.find("below: {turn: 30}}"), 18, "below: {turn: 30}}\n          - {to: turn, after: 9}");
	edited.replace(edited.find("clip: Jump"), 10, "clip: Jump\n        speed: 0.5");
	edited.replace(
	    edited.find("- {to: ground, at: end}"), 23,
	    "- {to: ground, at: end}\n          - {to: turn, after: 9}");
	mover.file = ReadControlFile(edited, "test.control.yaml");
	mover.Frame(kFrame, 2);
	CHECK(mover.State() == "jump");
	CHECK(mover.Layer().stateIndex == 2);
	CHECK(mover.Layer().layer.player.time == time + (0.5f * kFrame));
	CHECK(mover.Layer().changes.size() == changes);
	mover.Tag("body.airborne", false);
	mover.Frame(kFrame, 2);
	CHECK(mover.State() == "land");

	// Its state gone, it starts again; the machine gone, the layer is let go; and all of it as another
	// file would be, whatever that calls its states.
	std::string renamed{kMoves};
	for (std::size_t at = renamed.find("land"); at != std::string::npos; at = renamed.find("land", at))
		renamed.replace(at, 4, "down");
	mover.file = ReadControlFile(renamed, "test.control.yaml");
	mover.Frame(kFrame, 3);
	CHECK(mover.State() == "ground");
	mover.file = ReadControlFile("version: 1\nlayers: [{name: body}]", "test.control.yaml");
	mover.Frame(kFrame, 4);
	CHECK(mover.State().empty());
	CHECK(mover.Layer().layer.player.clipName.empty());
	CHECK(mover.X() == 0.0f);
}
