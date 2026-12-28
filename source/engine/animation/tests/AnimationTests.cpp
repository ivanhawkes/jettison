#include <jettison/animation/BlendSpace.h>
#include <jettison/animation/ClipFile.h>
#include <jettison/animation/ControlFile.h>
#include <jettison/animation/Playback.h>
#include <jettison/animation/Pose.h>
#include <jettison/animation/Rig.h>
#include <jettison/animation/RigLoader.h>

#include <doctest/doctest.h>
#include <fastgltf/base64.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <format>
#include <limits>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <jettison/core/File.h>
#include <jettison/geometry/Cook.h>
#include <jettison/geometry/GltfFile.h>
#include <jettison/jobs/IoWorker.h>
#include <jettison/resource/ResourceManager.h>
#include <jettison/serialise/Archive.h>
#include <jettison/vfs/FileSystem.h>

#include "Sync.h"

using namespace Jettison::Animation;

namespace
{
// A root, and a child one metre up the Y axis carrying the one joint, with a clip that slides the
// child from x = 0 to x = 2 over two seconds.
Rig MakeSlidingRig()
{
	Rig rig;
	rig.nodes.push_back({});
	RigNode child;
	child.parent = 0;
	child.translation = {0.0f, 1.0f, 0.0f};
	rig.nodes.push_back(child);
	rig.meshes.push_back({0, 0, {{1, glm::mat4{1.0f}}}, {}, {}, {}});

	Track slide;
	slide.nodeIndex = 1;
	slide.path = TrackPath::Translation;
	slide.times = {0.0f, 2.0f};
	slide.values = {{0.0f, 1.0f, 0.0f, 0.0f}, {2.0f, 1.0f, 0.0f, 0.0f}};
	rig.clips.push_back({"slide", 2.0f, {slide}, {}});
	return rig;
}


// A clip of one second with events at its start, its middle and its end, and no tracks: the events
// alone are what is played.
Clip MakeEventClip()
{
	Clip clip;
	clip.name = "events";
	clip.duration = 1.0f;
	clip.events = {{0.0f, "start"}, {0.5f, "middle"}, {1.0f, "end"}};
	return clip;
}


// Advances the clip from time by each step in turn, and returns the names crossed and where it got.
std::pair<std::vector<std::string>, float> Play(
    const Clip &clip, float time, std::initializer_list<float> steps, bool looping)
{
	std::vector<std::string> names;
	for (const float step : steps)
	{
		std::vector<std::size_t> crossed;
		time = AdvanceClip(clip, time, step, looping, crossed);
		for (const std::size_t index : crossed)
			names.push_back(clip.events[index].name);
	}
	return {names, time};
}

using Names = std::vector<std::string>;


// A pose of one node and one shape, both covered.
Pose MakePose(glm::vec3 translation, glm::quat rotation, glm::vec3 scale, float shape)
{
	Pose pose;
	pose.nodes = {{-1, translation, rotation, scale}};
	pose.nodeCover = {1.0f};
	pose.weights = {{shape}};
	pose.weightCover = {{1.0f}};
	return pose;
}


// A track holding one value from the start.
Track Hold(std::size_t node, TrackPath path, glm::vec4 value, std::size_t shape = 0)
{
	Track track;
	track.nodeIndex = node;
	track.path = path;
	track.shape = shape;
	track.times = {0.0f};
	track.values = {value};
	return track;
}


glm::vec4 Rotation(float angle, glm::vec3 axis)
{
	const glm::quat rotation = glm::angleAxis(angle, axis);
	return {rotation.x, rotation.y, rotation.z, rotation.w};
}


bool Same(const RigNode &a, const RigNode &b)
{
	return a.translation == b.translation && a.rotation == b.rotation && a.scale == b.scale;
}
} // namespace


TEST_CASE("Rig: a linear clip is sampled between its keys")
{
	const Rig rig = MakeSlidingRig();
	CHECK(rig.HasSkin());
	CHECK(rig.HasAnimation("slide"));
	CHECK_FALSE(rig.HasAnimation("missing"));
	CHECK(FindClip(rig.clips, "slide")->duration == doctest::Approx(2.0f));

	std::vector<MeshPose> poses;
	rig.EvaluatePose("slide", 0.5f, poses);
	REQUIRE(poses.size() == 1);
	REQUIRE(poses[0].jointMatrices.size() == 1);
	CHECK(poses[0].jointMatrices[0][3].x == doctest::Approx(0.5f));
	CHECK(poses[0].jointMatrices[0][3].y == doctest::Approx(1.0f));
	CHECK(poses[0].transform == glm::mat4{1.0f});

	// The rest pose, for an empty clip name.
	rig.EvaluatePose("", 0.5f, poses);
	CHECK(poses[0].jointMatrices[0][3].x == doctest::Approx(0.0f));

	CHECK_THROWS_AS(rig.EvaluatePose("missing", 0.0f, poses), std::runtime_error);
}


TEST_CASE("Rig: each mesh node is posed with its own skin, its joints in the model's space")
{
	// The sliding rig with two more mesh nodes: one on the child with no skin, which the child's
	// transform alone places, and one a metre along X skinned to the child alone.
	Rig rig = MakeSlidingRig();
	RigNode side;
	side.translation = {1.0f, 0.0f, 0.0f};
	rig.nodes.push_back(side);
	rig.meshes.push_back({1, 1, {}, {}, {}, {}});
	rig.meshes.push_back({2, 2, {{1, glm::mat4{1.0f}}}, {}, {}, {}});

	std::vector<MeshPose> poses;
	rig.EvaluatePose("slide", 0.5f, poses);
	REQUIRE(poses.size() == 3);
	CHECK(poses[1].mesh == 1);
	CHECK(poses[1].jointMatrices.empty());
	CHECK(poses[1].transform[3].x == doctest::Approx(0.5f));
	CHECK(poses[1].transform[3].y == doctest::Approx(1.0f));
	REQUIRE(poses[2].jointMatrices.size() == 1);

	// A skinned mesh is placed by its joints alone, whatever its node's transform: the joint is half
	// a metre along X and a metre up in the model.
	CHECK(poses[2].transform == glm::mat4{1.0f});
	CHECK(poses[2].jointMatrices[0][3].x == doctest::Approx(0.5f));
	CHECK(poses[2].jointMatrices[0][3].y == doctest::Approx(1.0f));

	// Its node scaled to nothing, on one axis or all three, leaves its joints as they were.
	for (const glm::vec3 scale : {glm::vec3{0.0f, 1.0f, 1.0f}, glm::vec3{0.0f}})
	{
		Rig flat = rig;
		flat.nodes[2].scale = scale;
		std::vector<MeshPose> flatPoses;
		flat.EvaluatePose("slide", 0.5f, flatPoses);
		CHECK(flatPoses[2].jointMatrices == poses[2].jointMatrices);
		CHECK(flatPoses[2].transform == glm::mat4{1.0f});
	}
	CHECK(rig.HasSkin());
	rig.meshes = {{1, 1, {}, {}, {}, {}}};
	CHECK_FALSE(rig.HasSkin());
}


TEST_CASE("Playback: a rotation's phase stays inside one turn")
{
	RotationAnimationComponent rotation;
	rotation.rotationSpeed = 1.0f;
	AdvanceRotation(rotation, 7.0f);
	CHECK(rotation.angle == doctest::Approx(7.0f - 6.28318531f));
}


TEST_CASE("Playback: a clip's events fire once each as it is played forwards and held at its end")
{
	const Clip clip = MakeEventClip();

	// The start's on the first advance from it, the middle's as it is reached, the end's as the end
	// is reached, and nothing more while the clip is held there.
	auto [names, time] = Play(clip, 0.0f, {0.25f, 0.25f, 0.25f, 0.25f, 0.25f}, false);
	CHECK(names == Names{"start", "middle", "end"});
	CHECK(time == 1.0f);

	// A frame that passes over two events fires both, in order.
	std::tie(names, time) = Play(clip, 0.25f, {0.9f}, false);
	CHECK(names == Names{"middle", "end"});
}


TEST_CASE("Playback: a clip played backwards meets its events in reverse, its start as it reaches it")
{
	const Clip clip = MakeEventClip();
	auto [names, time] = Play(clip, 1.0f, {-0.3f, -0.3f, -0.3f, -0.3f, -0.3f}, false);
	CHECK(names == Names{"end", "middle", "start"});
	CHECK(time == 0.0f);
}


TEST_CASE("Playback: a looping clip fires its end and its start as it wraps, and each event once a lap")
{
	const Clip clip = MakeEventClip();
	auto [names, time] = Play(clip, 0.75f, {0.5f}, true);
	CHECK(names == Names{"end", "start"});
	CHECK(time == doctest::Approx(0.25f));

	std::tie(names, time) = Play(clip, 0.25f, {-0.5f}, true);
	CHECK(names == Names{"start", "end"});
	CHECK(time == doctest::Approx(0.75f));

	// More than a lap in one advance: each event once, from where the clip was.
	std::tie(names, time) = Play(clip, 0.75f, {2.5f}, true);
	CHECK(names == Names{"end", "start", "middle"});
	CHECK(time == doctest::Approx(0.25f));
}


TEST_CASE("Playback: a time past a clip's end shows the end without its events")
{
	const Clip clip = MakeEventClip();
	auto [names, time] = Play(clip, std::numeric_limits<float>::max(), {0.1f, 0.1f}, false);
	CHECK(names.empty());
	CHECK(time == 1.0f);

	// Played back from there, it meets the end's event first, as if it had got there.
	std::tie(names, time) = Play(clip, time, {-0.1f}, false);
	CHECK(names == Names{"end"});

	// A paused frame, or a clip of no length, moves nothing.
	std::tie(names, time) = Play(clip, 0.0f, {0.0f}, false);
	CHECK(names.empty());
	Clip empty;
	std::tie(names, time) = Play(empty, 0.5f, {0.1f}, false);
	CHECK(names.empty());
	CHECK(time == 0.0f);
}


TEST_CASE(
    "Playback: a Blender clip's events, cooked, fire at their times, once each, through a loop's wrap, "
    "a speed change, a fade and a long frame")
{
	// models/walker.glb's Walk, one second long, its events written in Blender as its action's
	// custom property (scripts/make-test-models.py).
	const std::vector<std::byte> bytes = Jettison::Core::ReadFile(
	    std::filesystem::path{JETTISON_TEST_CONTENT_DIR} / "models" / "walker.glb");
	const auto source = Jettison::Geometry::GltfFile::Parse(bytes, "models/walker.glb");
	const Rig rig = ReadGltfRig(*Jettison::Geometry::GltfFile::Parse(
	    Jettison::Geometry::CookModel(*source, {}, "key"), "walker.glb"));
	const Clip *pWalk = FindClip(rig.clips, "Walk");
	REQUIRE(pWalk != nullptr);
	REQUIRE(pWalk->duration == 1.0f);
	REQUIRE(pWalk->events.size() == 3);

	// Each frame's events, each checked to lie within the stretch of the clip the frame played.
	AnimationPlayerComponent player;
	player.clipName = "Walk";
	Names fired;
	const auto frame = [&](float frameTime)
	{
		const float from = player.time;
		const bool lapped = frameTime * player.playbackSpeed >= pWalk->duration;
		std::vector<std::string> events;
		PosePlayer(rig, player, frameTime, &events);
		const float to = player.time;
		for (const std::string &name : events)
		{
			const float time = std::ranges::find(pWalk->events, name, &ClipEvent::name)->time;
			CAPTURE(name);
			CAPTURE(from);
			CAPTURE(to);
			CHECK((lapped || (to >= from ? time >= from && time <= to : time >= from || time <= to)));
			fired.push_back(name);
		}
	};

	// From its start through its wrap at one second: the start's event, then again as it wraps.
	for (int index = 0; index < 72; ++index)
		frame(1.0f / 60.0f);
	CHECK(fired == Names{"cycle", "hold:body.stride", "release:body.stride", "cycle"});

	// At twice the speed, from 0.2 to 0.7.
	fired.clear();
	player.playbackSpeed = 2.0f;
	for (int index = 0; index < 15; ++index)
		frame(1.0f / 60.0f);
	CHECK(fired == Names{"hold:body.stride"});

	// Out to no clip, which plays nothing, then back, fading in from the rest: the release at 0.75
	// fires within the fade.
	fired.clear();
	player.clipName.clear();
	frame(1.0f / 60.0f);
	CHECK(fired.empty());
	player.clipName = "Walk";
	for (int index = 0; index < 6; ++index)
		frame(1.0f / 60.0f);
	CHECK(player.fadeLeft > 0.0f);
	CHECK(fired == Names{"release:body.stride"});

	// A frame two and a half laps long, from 0.9: each event once, in the order met.
	fired.clear();
	player.playbackSpeed = 25.0f;
	frame(0.1f);
	CHECK(fired == Names{"cycle", "hold:body.stride", "release:body.stride"});
	CHECK(player.time == doctest::Approx(0.4f));
}


TEST_CASE("Clip file: tracks on named nodes, rotations in radians about X then Y then Z, and events")
{
	const ClipFile file = ReadClipFile(
	    R"(version: 1
clips:
  - name: swing
    tracks:
      - node: arm
        path: rotation
        times: [0, 1]
        values: [[0, 0, 0], [0, 0, 1.5707964]]
      - node: jaw
        path: translation
        interpolation: step
        times: [0, 0.5]
        values: [[0, 0, 0], [0, 2, 0]]
      - node: arm
        path: scale
        interpolation: cubic
        times: [0, 2]
        values: [[0, 0, 0], [1, 1, 1], [0, 0, 0], [0, 0, 0], [3, 3, 3], [0, 0, 0]]
    events:
      - {time: 1.5, name: late}
      - {time: 0.5, name: early}
)",
	    "animations/test.clip.yaml");
	CHECK(file.nodes == std::vector<std::string>{"arm", "jaw"});
	REQUIRE(file.clips.size() == 1);
	const Clip &clip = file.clips[0];
	CHECK(clip.duration == 2.0f);
	REQUIRE(clip.events.size() == 2);
	CHECK(clip.events[0].name == "early");
	CHECK(clip.events[1].name == "late");
	REQUIRE(clip.tracks.size() == 3);
	CHECK(clip.tracks[1].nodeIndex == NodeIndex(file, "jaw"));
	CHECK(NodeIndex(file, "missing") == file.nodes.size());

	// Halfway through the swing, an eighth of a turn about Z: +X turned towards +Y.
	const glm::vec4 half = Sample(clip.tracks[0], 0.5f);
	const glm::vec3 turned = glm::quat{half.w, half.x, half.y, half.z} * glm::vec3{1.0f, 0.0f, 0.0f};
	CHECK(turned.x == doctest::Approx(0.70710678f));
	CHECK(turned.y == doctest::Approx(0.70710678f));

	// A step holds its key; a cubic track with flat tangents eases from one value to the next.
	CHECK(Sample(clip.tracks[1], 0.49f).y == 0.0f);
	CHECK(Sample(clip.tracks[1], 0.5f).y == 2.0f);
	CHECK(Sample(clip.tracks[2], 1.0f).x == doctest::Approx(2.0f));
	CHECK(Sample(clip.tracks[2], 0.5f).x < 1.5f);
}


TEST_CASE("Clip: a cubic track leaves and reaches its keys at their tangents, a second's worth each")
{
	// Keys of 1 and 3 two seconds apart, leaving at 2 a second and arriving at 1 a second.
	Track track;
	track.path = TrackPath::Scale;
	track.interpolation = Interpolation::CubicSpline;
	track.times = {0.0f, 2.0f};
	track.values = {{}, glm::vec4{1.0f}, glm::vec4{2.0f}, glm::vec4{1.0f}, glm::vec4{3.0f}, {}};
	CHECK(Sample(track, 0.5f).x == doctest::Approx(1.78125f));
	CHECK(Sample(track, 1.5f).x == doctest::Approx(2.59375f));
}


TEST_CASE("Clip file: a track or an event the player could not play is refused, naming the file")
{
	const auto refused = [](const std::string &clips)
	{
		CHECK_THROWS_WITH_AS(
		    ReadClipFile("version: 1\nclips:\n" + clips, "animations/bad.clip.yaml"),
		    doctest::Contains("animations/bad.clip.yaml"), Jettison::Serialise::FormatError);
	};
	const std::string track =
	    "  - name: a\n    tracks:\n      - {node: arm, path: translation, times: [0, 1], values: [[0, "
	    "0, 0], [1, 0, 0]]}\n";

	// Two clips of one name, a track on no node, two of one path on a node.
	refused(track + track);
	refused(
	    "  - name: a\n    tracks:\n      - {path: scale, times: [0, 1], values: [[1, 1, 1], [2, 2, "
	    "2]]}\n");
	refused(
	    track + "      - {node: arm, path: translation, times: [0, 2], values: [[0, 0, 0], [1, 0, "
	            "0]]}\n");

	// Times that fall, a value short, a cubic rotation.
	refused(
	    "  - name: a\n    tracks:\n      - {node: arm, path: scale, times: [1, 0], values: [[1, 1, "
	    "1], [2, 2, 2]]}\n");
	refused(
	    "  - name: a\n    tracks:\n      - {node: arm, path: scale, times: [0, 1], values: [[1, 1, "
	    "1]]}\n");
	refused(
	    "  - name: a\n    tracks:\n      - {node: arm, path: rotation, interpolation: cubic, "
	    "times: [0], values: [[0, 0, 0], [0, 0, 0], [0, 0, 0]]}\n");

	// An event of no name, one before the start, and a clip with nothing after its start.
	refused(track + "    events:\n      - {time: 0.5}\n");
	refused(track + "    events:\n      - {time: -1, name: early}\n");
	refused("  - name: a\n    events:\n      - {time: 0, name: now}\n");

	// Another version, and text that is not the file's YAML, found by the clip fuzz target: the
	// archive's own errors named no file, and the version's was not a FormatError.
	CHECK_THROWS_WITH_AS(
	    ReadClipFile("version: 2\nclips: []\n", "animations/bad.clip.yaml"),
	    doctest::Contains("animations/bad.clip.yaml"), Jettison::Serialise::FormatError);
	CHECK_THROWS_WITH_AS(
	    ReadClipFile("version: 1\nclips: [{name: a, tracks: 3}]\n", "animations/bad.clip.yaml"),
	    doctest::Contains("animations/bad.clip.yaml"), Jettison::Serialise::FormatError);
}


TEST_CASE("Clip file: the pad clamp's clips, through the resource manager")
{
	using namespace Jettison;
	Vfs::FileSystem assets;
	assets.AddMount({"base", JETTISON_TEST_CONTENT_DIR});
	Jobs::IoWorker worker;
	Resource::ResourceManager resources{assets, worker, {.hotReload = false, .pollInterval = {}}};
	RegisterClipFileLoader(resources);

	const auto clamp = resources.Load<ClipFile>("animations/pad-clamp.clip.yaml");
	worker.WaitIdle();
	resources.Update();
	const ClipFile *pClamp = resources.TryGet(clamp);
	REQUIRE(pClamp != nullptr);
	CHECK(pClamp->nodes == std::vector<std::string>{"clamp", "post", "arm", "jaw"});
	const Clip *close = FindClip(pClamp->clips, "close");
	const Clip *open = FindClip(pClamp->clips, "open");
	REQUIRE(close != nullptr);
	REQUIRE(open != nullptr);
	REQUIRE(close->events.size() == 1);
	CHECK(close->events[0].name == "clamp.closed");
	CHECK(close->events[0].time == close->duration);
	REQUIRE(open->events.size() == 1);
	CHECK(open->events[0].name == "clamp.released");
	CHECK(open->events[0].time == 0.0f);
	resources.Release(clamp);
}


TEST_CASE("Rig loader: a glTF file's hierarchy, skin and clips, through the resource manager")
{
	using namespace Jettison;
	Vfs::FileSystem assets;
	assets.AddMount({"base", JETTISON_TEST_CONTENT_DIR});
	Jobs::IoWorker worker;
	Resource::ResourceManager resources{assets, worker, {.hotReload = false, .pollInterval = {}}};
	RegisterRigLoader(resources);

	const auto arm = resources.Load<Rig>("models/arm.glb");
	const auto crate = resources.Load<Rig>("models/crate.glb");
	const auto missing = resources.Load<Rig>("models/Nothing.glb");
	worker.WaitIdle();
	resources.Update();

	const Rig *pArm = resources.TryGet(arm);
	REQUIRE(pArm != nullptr);
	CHECK(pArm->HasSkin());
	CHECK(pArm->HasAnimation("Swing"));
	CHECK(FindClip(pArm->clips, "Swing")->duration > 0.0f);
	std::vector<MeshPose> poses;
	pArm->EvaluatePose("Swing", 0.25f, poses);
	REQUIRE(poses.size() == 1);
	CHECK(poses[0].jointMatrices.size() == pArm->meshes[0].joints.size());

	const Rig *pCrate = resources.TryGet(crate);
	REQUIRE(pCrate != nullptr);
	CHECK_FALSE(pCrate->HasSkin());
	CHECK_FALSE(pCrate->nodes.empty());
	CHECK(resources.StatusOf(missing) == Resource::Status::Failed);

	// Bytes that are not glTF fail with the file named, as a resource's error.
	const std::vector<std::byte> junk(16, std::byte{0x2a});
	CHECK_THROWS_WITH_AS(
	    Jettison::Geometry::GltfFile::Parse(junk, "models/junk.glb"),
	    doctest::Contains("models/junk.glb"), std::runtime_error);
	CHECK_THROWS_WITH_AS(
	    Jettison::Geometry::GltfFile::Parse(junk, "models/junk.obj"),
	    doctest::Contains("expected .gltf or .glb"), std::runtime_error);
	resources.Release(arm);
	resources.Release(crate);
	resources.Release(missing);
}


TEST_CASE("Rig loader: a clip whose values do not match its keys is refused, naming the file")
{
	// A triangle's corners, then two key times, then one translation.
	const std::string text =
	    R"({"asset": {"version": "2.0"}, "nodes": [{"mesh": 0}],
		"buffers": [{"byteLength": 56, "uri": "data:application/octet-stream;base64,)"
	    "AAAAAAAAAAAAAAAAAACAPwAAAAAAAAAAAAAAAAAAgD8AAAAAAAAAAAAAgD8AAAAAAAAAAAAAAAA="
	    R"("}],
		"bufferViews": [{"buffer": 0, "byteLength": 56}],
		"accessors": [
			{"bufferView": 0, "componentType": 5126, "count": 3, "type": "VEC3"},
			{"bufferView": 0, "byteOffset": 36, "componentType": 5126, "count": 2, "type": "SCALAR"},
			{"bufferView": 0, "byteOffset": 44, "componentType": 5126, "count": 1, "type": "VEC3"}],
		"meshes": [{"primitives": [{"attributes": {"POSITION": 0}}]}],
		"animations": [{"name": "Slide", "samplers": [{"input": 1, "output": 2}],
			"channels": [{"sampler": 0, "target": {"node": 0, "path": "translation"}}]}]})";
	std::vector<std::byte> bytes(text.size());
	std::memcpy(bytes.data(), text.data(), text.size());
	const auto file = Jettison::Geometry::GltfFile::Parse(bytes, "models/slide.gltf");
	CHECK_THROWS_WITH_AS(
	    ReadGltfRig(*file),
	    doctest::Contains("has 1 values for 2 keys, where it needs 2: models/slide.gltf"),
	    std::runtime_error);
}


namespace
{
// A file of a triangle a node draws and a clip, Slide, that moves the node from x = 0 to 1 in a
// second, its extras as given.
std::vector<std::byte> SlideFile(std::string_view extras)
{
	const std::string text = std::format(
	    R"({{"asset": {{"version": "2.0"}}, "nodes": [{{"mesh": 0}}],
		"buffers": [{{"byteLength": 68, "uri": "data:application/octet-stream;base64,{}"}}],
		"bufferViews": [{{"buffer": 0, "byteLength": 68}}],
		"accessors": [
			{{"bufferView": 0, "componentType": 5126, "count": 3, "type": "VEC3"}},
			{{"bufferView": 0, "byteOffset": 36, "componentType": 5126, "count": 2, "type": "SCALAR",
				"min": [0], "max": [1]}},
			{{"bufferView": 0, "byteOffset": 44, "componentType": 5126, "count": 2, "type": "VEC3"}}],
		"meshes": [{{"primitives": [{{"attributes": {{"POSITION": 0}}}}]}}],
		"animations": [{{"name": "Slide", "samplers": [{{"input": 1, "output": 2}}],
			"channels": [{{"sampler": 0, "target": {{"node": 0, "path": "translation"}}}}],
			"extras": {}}}],
		"scenes": [{{"nodes": [0]}}], "scene": 0}})",
	    "AAAAAAAAAAAAAAAAAACAPwAAAAAAAAAAAAAAAAAAgD8AAAAAAAAAAAAAgD8AAAAAAAAAAAAAAAAAAIA/AAAAAAAAAAA=",
	    extras);
	std::vector<std::byte> bytes(text.size());
	std::memcpy(bytes.data(), text.data(), text.size());
	return bytes;
}
} // namespace


TEST_CASE(
    "Rig loader: a clip's events and velocity are its extras', cooked or not, and bad ones refused")
{
	// As Blender writes an action's custom properties: a name to a time or to a list of them.
	const auto source = Jettison::Geometry::GltfFile::Parse(
	    SlideFile(
	        R"({"events": {"step": [0.5, 0.25], "hold:body.stride": 0, "late": 2}, "velocity": [0, 0, 1.5],
			"other": "kept by no one"})"),
	    "models/slide.gltf");
	const auto cooked = Jettison::Geometry::GltfFile::Parse(
	    Jettison::Geometry::CookModel(*source, {}, "key"), "slide.glb");
	for (const Rig &rig : {ReadGltfRig(*source), ReadGltfRig(*cooked)})
	{
		const Clip &clip = rig.clips.at(0);
		REQUIRE(clip.events.size() == 4);
		CHECK(clip.events[0].name == "hold:body.stride");
		CHECK(clip.events[0].time == 0.0f);
		CHECK(clip.events[1].name == "step");
		CHECK(clip.events[1].time == 0.25f);
		CHECK(clip.events[2].name == "step");
		CHECK(clip.events[2].time == 0.5f);
		CHECK(clip.events[3].name == "late");

		// An event past the last key lengthens the clip, as a clip file's does.
		CHECK(clip.duration == 2.0f);
		CHECK(clip.velocity == glm::vec3{0.0f, 0.0f, 1.5f});
	}
	CHECK(ReadGltfRig(*Jettison::Geometry::GltfFile::Parse(SlideFile("{}"), "models/slide.gltf"))
	          .clips[0]
	          .events.empty());

	for (const char *extras :
	     {R"({"events": [0.5]})", R"({"events": {"step": -1}})", R"({"events": {"": 1}})",
	      R"({"events": {"step": ["soon"]}})", R"({"velocity": [0, 1]})", R"({"velocity": "fast"})"})
	{
		CAPTURE(extras);
		CHECK_THROWS_WITH_AS(
		    Jettison::Geometry::GltfFile::Parse(SlideFile(extras), "models/slide.gltf"),
		    doctest::Contains("glTF clip 0's extras give events that are not each a name to a time"),
		    std::runtime_error);
	}
	CHECK_THROWS_WITH_AS(
	    ReadGltfRig(*Jettison::Geometry::GltfFile::Parse(
	        SlideFile(R"({"events": {"release:face..mood": 1}})"), "models/slide.gltf")),
	    doctest::Contains(
	        "has the event 'release:face..mood', whose tag is not dotted names: models/slide.gltf"),
	    std::runtime_error);
}


namespace
{
// A file with no mesh, of a camera a node carries under another a metre up, and a clip, Move, that
// takes the camera from x = 0 to 1 in a second, by the pointer given of the numbers given it, as
// Blender writes an animated lens.
std::vector<std::byte> CameraFile(std::string_view pointer, std::span<const float, 2> numbers)
{
	const std::array<float, 10> values{0.0f, 1.0f, 0.0f, 0.0f,       0.0f,
	                                   1.0f, 0.0f, 0.0f, numbers[0], numbers[1]};
	const std::string text = std::format(
	    R"({{"asset": {{"version": "2.0"}}, "extensionsUsed": ["KHR_animation_pointer"],
		"nodes": [{{"translation": [0, 1, 0], "children": [1]}}, {{"camera": 0}}],
		"cameras": [{{"type": "perspective", "perspective": {{"yfov": 0.5, "znear": 0.1}}}}],
		"buffers": [{{"byteLength": 40, "uri": "data:application/octet-stream;base64,{}"}}],
		"bufferViews": [{{"buffer": 0, "byteLength": 40}}],
		"accessors": [
			{{"bufferView": 0, "componentType": 5126, "count": 2, "type": "SCALAR",
				"min": [0], "max": [1]}},
			{{"bufferView": 0, "byteOffset": 8, "componentType": 5126, "count": 2, "type": "VEC3"}},
			{{"bufferView": 0, "byteOffset": 32, "componentType": 5126, "count": 2, "type": "SCALAR"}}],
		"animations": [{{"name": "Move",
			"samplers": [{{"input": 0, "output": 2}}, {{"input": 0, "output": 1}}],
			"channels": [
				{{"sampler": 0, "target": {{"path": "pointer",
					"extensions": {{"KHR_animation_pointer": {{"pointer": "{}"}}}}}}}},
				{{"sampler": 1, "target": {{"node": 1, "path": "translation"}}}}]}}],
		"scenes": [{{"nodes": [0]}}], "scene": 0}})",
	    fastgltf::base64::encode(reinterpret_cast<const std::uint8_t *>(values.data()), sizeof(values)),
	    pointer);
	std::vector<std::byte> bytes(text.size());
	std::memcpy(bytes.data(), text.data(), text.size());
	return bytes;
}
} // namespace


TEST_CASE("Rig loader: a camera with no mesh beside it is read with its clip, its lens's too")
{
	const auto read = [](std::string_view pointer, float from, float to)
	{
		return ReadGltfRig(*Jettison::Geometry::GltfFile::Parse(
		    CameraFile(pointer, std::array{from, to}), "cinematics/move.gltf"));
	};
	const Rig rig = read("/cameras/0/perspective/yfov", 0.5f, 1.0f);
	CHECK(rig.meshes.empty());
	REQUIRE(rig.cameras.size() == 1);
	CHECK(rig.cameras[0].nodeIndex == 1);
	CHECK(rig.cameras[0].verticalFov == 0.5f);
	REQUIRE(rig.clips.size() == 1);
	CHECK(rig.clips[0].tracks.size() == 1);
	REQUIRE(rig.clips[0].zooms.size() == 1);
	const CameraSample half = rig.SampleCamera(0, rig.clips.data(), 0.5f);
	CHECK(half.position == glm::vec3{0.5f, 1.0f, 0.0f});
	CHECK(half.verticalFov == doctest::Approx(0.75f));
	CHECK(rig.SampleCamera(0, rig.clips.data(), 9.0f).verticalFov == 1.0f);
	CHECK(rig.SampleCamera(0, nullptr, 0.5f).position == glm::vec3{0.0f, 1.0f, 0.0f});
	CHECK(rig.SampleCamera(0, nullptr, 0.5f).verticalFov == 0.5f);

	// A pointer to anything else moves nothing, a camera the file lacks among them, and the channel
	// after it is still read as its own.
	for (const char *pointer :
	     {"/cameras/0/perspective/znear", "/cameras/1/perspective/yfov", "/cameras/perspective/yfov",
	      "/cameras//perspective/yfov", "/materials/0/alphaCutoff", ""})
	{
		CAPTURE(pointer);
		const Rig other = read(pointer, 0.5f, 1.0f);
		CHECK(other.clips.at(0).zooms.empty());
		CHECK(other.SampleCamera(0, other.clips.data(), 1.0f).position == glm::vec3{1.0f, 1.0f, 0.0f});
	}

	// A lens of half a turn or none is refused.
	for (const float angle : {0.0f, 3.2f, std::numeric_limits<float>::quiet_NaN()})
		CHECK_THROWS_WITH_AS(
		    read("/cameras/0/perspective/yfov", 0.5f, angle),
		    doctest::Contains("gives a camera a field of view of other than"), std::runtime_error);
}


namespace
{
// A triangle's corners for a mesh to name, and the rest of a glTF file around the given nodes, meshes,
// skins and scenes.
std::vector<std::byte> TriangleFile(std::string_view parts)
{
	const std::string text = std::string{R"({"asset": {"version": "2.0"},
		"buffers": [{"byteLength": 36, "uri": "data:application/octet-stream;base64,)"} +
	                         "AAAAAAAAAAAAAAAAAACAPwAAAAAAAAAAAAAAAAAAgD8AAAAA" +
	                         R"("}],
		"bufferViews": [{"buffer": 0, "byteLength": 36}],
		"accessors": [{"bufferView": 0, "componentType": 5126, "count": 3, "type": "VEC3"}],
		)" + std::string{parts} +
	                         "}";
	std::vector<std::byte> bytes(text.size());
	std::memcpy(bytes.data(), text.data(), text.size());
	return bytes;
}
} // namespace


TEST_CASE("Rig loader: only the nodes of the file's scene are posed, as its collision is baked")
{
	// Scene 0 draws node 0; scene 1 draws node 1, 100 m off; node 2 is in no scene.
	const auto bytes = TriangleFile(R"("meshes": [{"primitives": [{"attributes": {"POSITION": 0}}]},
			{"primitives": [{"attributes": {"POSITION": 0}}]}],
		"nodes": [{"mesh": 0}, {"mesh": 1, "translation": [100, 0, 0]}, {"mesh": 1}],
		"scenes": [{"nodes": [0]}, {"nodes": [1]}], "scene": 0)");
	const auto file = Jettison::Geometry::GltfFile::Parse(bytes, "models/scenes.gltf");
	const Rig rig = ReadGltfRig(*file);
	REQUIRE(rig.meshes.size() == 1);
	CHECK(rig.meshes[0].nodeIndex == 0);
	CHECK(Jettison::Geometry::SceneNodes(file->Asset()) == std::vector<bool>{true, false, false});

	// The rig is of this version of the file: another parse of the same bytes is the same version,
	// and of other bytes another.
	CHECK(rig.source == file->Stamp());
	CHECK(Jettison::Geometry::GltfFile::Parse(bytes, "models/scenes.gltf")->Stamp() == file->Stamp());
	auto moved = bytes;
	moved.push_back(std::byte{' '});
	CHECK(Jettison::Geometry::GltfFile::Parse(moved, "models/scenes.gltf")->Stamp() != file->Stamp());
}


TEST_CASE("Rig loader: a collision- node in the scene is not posed, its mesh never drawn")
{
	const auto bytes = TriangleFile(R"("meshes": [{"primitives": [{"attributes": {"POSITION": 0}}]},
			{"primitives": [{"attributes": {"POSITION": 0}}]}],
		"nodes": [{"mesh": 0}, {"mesh": 1, "name": "collision-hull"}],
		"scenes": [{"nodes": [0, 1]}], "scene": 0)");
	const auto file = Jettison::Geometry::GltfFile::Parse(bytes, "models/collision.gltf");
	const Rig rig = ReadGltfRig(*file);
	REQUIRE(rig.meshes.size() == 1);
	CHECK(rig.meshes[0].nodeIndex == 0);
}


TEST_CASE("Rig loader: a file whose mesh nodes take too many joints from one skin is refused")
{
	// 300 mesh nodes, each skinned by one skin of all 300: 90,000 joints copied from a small file.
	constexpr int kNodes = 300;
	std::string nodes;
	std::string joints;
	for (int node = 0; node < kNodes; ++node)
	{
		nodes += std::string{node == 0 ? "" : ", "} + R"({"mesh": 0, "skin": 0})";
		joints += (node == 0 ? "" : ", ") + std::to_string(node);
	}
	const auto bytes = TriangleFile(
	    R"("meshes": [{"primitives": [{"attributes": {"POSITION": 0}}]}], "nodes": [)" + nodes +
	    R"(], "skins": [{"joints": [)" + joints + "]}]");
	const auto file = Jettison::Geometry::GltfFile::Parse(bytes, "models/joints.gltf");
	CHECK_THROWS_WITH_AS(
	    ReadGltfRig(*file),
	    doctest::Contains("take more than 65536 joints from their skins together: models/joints.gltf"),
	    std::runtime_error);
}


TEST_CASE("Rig loader: a cooked model's rig is the file's it was cooked from")
{
	const std::vector<std::byte> bytes = Jettison::Core::ReadFile(
	    std::filesystem::path{JETTISON_TEST_CONTENT_DIR} / "models" / "arm.glb");

	const auto source = Jettison::Geometry::GltfFile::Parse(bytes, "models/arm.glb");
	const auto cooked = Jettison::Geometry::GltfFile::Parse(
	    Jettison::Geometry::CookModel(*source, {}, "key"), "arm.glb");
	REQUIRE(cooked->CookKey() == "key");
	const Rig before = ReadGltfRig(*source);
	const Rig after = ReadGltfRig(*cooked);

	// The cook copies nodes, skins and clips as float accessors, so they are the same to the bit.
	REQUIRE(after.nodes.size() == before.nodes.size());
	for (std::size_t index = 0; index < before.nodes.size(); ++index)
	{
		CHECK(after.nodes[index].parent == before.nodes[index].parent);
		CHECK(after.nodes[index].translation == before.nodes[index].translation);
		CHECK(after.nodes[index].rotation == before.nodes[index].rotation);
		CHECK(after.nodes[index].scale == before.nodes[index].scale);
	}
	REQUIRE(after.meshes.size() == 1);
	REQUIRE(before.meshes.size() == 1);
	CHECK(after.meshes[0].nodeIndex == before.meshes[0].nodeIndex);
	CHECK(after.meshes[0].meshIndex == before.meshes[0].meshIndex);
	const std::vector<SkinJoint> &beforeJoints = before.meshes[0].joints;
	const std::vector<SkinJoint> &afterJoints = after.meshes[0].joints;
	REQUIRE(afterJoints.size() == beforeJoints.size());
	for (std::size_t index = 0; index < beforeJoints.size(); ++index)
	{
		CHECK(afterJoints[index].nodeIndex == beforeJoints[index].nodeIndex);
		CHECK(afterJoints[index].inverseBindMatrix == beforeJoints[index].inverseBindMatrix);
	}
	REQUIRE(after.clips.size() == before.clips.size());
	for (std::size_t clip = 0; clip < before.clips.size(); ++clip)
	{
		CHECK(after.clips[clip].name == before.clips[clip].name);
		CHECK(after.clips[clip].duration == before.clips[clip].duration);
		REQUIRE(after.clips[clip].tracks.size() == before.clips[clip].tracks.size());
		for (std::size_t track = 0; track < before.clips[clip].tracks.size(); ++track)
		{
			CHECK(after.clips[clip].tracks[track].times == before.clips[clip].tracks[track].times);
			CHECK(after.clips[clip].tracks[track].values == before.clips[clip].tracks[track].values);
		}
	}

	REQUIRE(FindClip(before.clips, "Swing") != nullptr);
	const float duration = FindClip(before.clips, "Swing")->duration;
	REQUIRE(duration > 0.0f);
	for (const float share : {0.0f, 0.3f, 0.75f})
	{
		CAPTURE(share);
		std::vector<MeshPose> beforePoses;
		std::vector<MeshPose> afterPoses;
		before.EvaluatePose("Swing", share * duration, beforePoses);
		after.EvaluatePose("Swing", share * duration, afterPoses);
		REQUIRE(afterPoses.size() == beforePoses.size());
		CHECK(afterPoses[0].jointMatrices == beforePoses[0].jointMatrices);
		CHECK(afterPoses[0].transform == beforePoses[0].transform);
	}
}


TEST_CASE("Rig loader: a socket- node is found by name, at rest in the model's space, cooked or not")
{
	const std::string text =
	    R"({"asset": {"version": "2.0"},
		"buffers": [{"byteLength": 36, "uri": "data:application/octet-stream;base64,)"
	    "AAAAAAAAAAAAAAAAAACAPwAAAAAAAAAAAAAAAAAAgD8AAAAA"
	    R"("}],
		"bufferViews": [{"buffer": 0, "byteLength": 36}],
		"accessors": [{"bufferView": 0, "componentType": 5126, "count": 3, "type": "VEC3"}],
		"meshes": [{"primitives": [{"attributes": {"POSITION": 0}}]}],
		"nodes": [{"name": "body", "mesh": 0, "translation": [0, 1, 0], "children": [1]},
			{"name": "socket-engine-l", "translation": [2, 0, 0]}],
		"scenes": [{"nodes": [0]}], "scene": 0})";
	std::vector<std::byte> bytes(text.size());
	std::memcpy(bytes.data(), text.data(), text.size());
	const auto source = Jettison::Geometry::GltfFile::Parse(bytes, "models/pod.gltf");
	const auto cooked = Jettison::Geometry::GltfFile::Parse(
	    Jettison::Geometry::CookModel(*source, {}, "key"), "pod.glb");
	for (const Rig &rig : {ReadGltfRig(*source), ReadGltfRig(*cooked)})
	{
		REQUIRE(rig.sockets.size() == 1);
		CHECK(rig.sockets[0].name == "engine-l");
		CHECK(rig.sockets[0].nodeIndex == 1);
		const std::optional<glm::mat4> transform = rig.SocketTransform("engine-l");
		REQUIRE(transform.has_value());
		CHECK((*transform)[3] == glm::vec4{2.0f, 1.0f, 0.0f, 1.0f});
		CHECK(!rig.SocketTransform("engine-r").has_value());
	}
}


TEST_CASE("Rig loader: a room- or door- empty is a box in the model's space, cooked or not")
{
	const auto source = Jettison::Geometry::GltfFile::Parse(
	    TriangleFile(R"("meshes": [{"primitives": [{"attributes": {"POSITION": 0}}]}],
		"nodes": [{"name": "hull", "mesh": 0, "translation": [0, 1, 0], "children": [1, 2, 3, 4, 5, 6]},
			{"name": "room-ship.cabin", "translation": [2, 0, 0], "scale": [2, 1, 3]},
			{"name": "room-ship.cabin.001", "scale": [1, 1, 1]},
			{"name": "door-hatch", "translation": [0, 0, 3], "scale": [1, 1, 0.1]},
			{"name": "door-frame", "mesh": 0},
			{"name": "room-of", "children": [7]},
			{"name": "door-hatch.01"},
			{"name": "part", "mesh": 0}],
		"scenes": [{"nodes": [0]}], "scene": 0)"),
	    "models/pod.gltf");
	const auto cooked = Jettison::Geometry::GltfFile::Parse(
	    Jettison::Geometry::CookModel(*source, {}, "key"), "pod.glb");
	for (const Rig &rig : {ReadGltfRig(*source), ReadGltfRig(*cooked)})
	{
		REQUIRE(rig.rooms.size() == 2);
		CHECK(rig.rooms[0].name == "ship.cabin");
		CHECK(rig.rooms[0].transform[3] == glm::vec4{2.0f, 1.0f, 0.0f, 1.0f});
		CHECK(rig.rooms[0].transform[2] == glm::vec4{0.0f, 0.0f, 3.0f, 0.0f});
		CHECK(rig.rooms[1].name == "ship.cabin");
		REQUIRE(rig.doors.size() == 2);
		CHECK(rig.doors[0].name == "hatch");
		CHECK(rig.doors[1].name == "hatch.01");
	}
}


TEST_CASE("Rig loader: a node's matrix places its mesh and its children as authored, mirrored or not")
{
	// A plain mirror; one turned, stretched and moved; and a half turn about a diagonal.
	const glm::mat4 turned = glm::rotate(
	                             glm::translate(glm::mat4{1.0f}, {3.0f, -2.0f, 5.0f}), 2.5f,
	                             glm::normalize(glm::vec3{1.0f, -2.0f, 0.5f})) *
	                         glm::scale(glm::mat4{1.0f}, {2.0f, -3.0f, 0.5f});
	const glm::mat4 halfTurn{0.0f, -1.0f, 0.0f,  0.0f, -1.0f, 0.0f, 0.0f, 0.0f,
	                         0.0f, 0.0f,  -1.0f, 0.0f, 0.0f,  0.0f, 0.0f, 1.0f};
	for (const glm::mat4 &matrix : {glm::scale(glm::mat4{1.0f}, {-1.0f, 1.0f, 1.0f}), turned, halfTurn})
	{
		std::string elements;
		for (glm::length_t column = 0; column < 4; ++column)
			for (glm::length_t row = 0; row < 4; ++row)
				elements += std::format("{}{}", elements.empty() ? "" : ", ", matrix[column][row]);
		CAPTURE(elements);
		const auto source = Jettison::Geometry::GltfFile::Parse(
		    TriangleFile(
		        R"("meshes": [{"primitives": [{"attributes": {"POSITION": 0}}]}],
			"nodes": [{"matrix": [)" +
		        elements + R"(], "children": [1, 2]}, {"mesh": 0, "translation": [2, 1, 0]},
				{"name": "socket-hatch", "translation": [0, 4, 1]}],
			"scenes": [{"nodes": [0]}], "scene": 0)"),
		    "models/mirror.gltf");
		const auto cooked = Jettison::Geometry::GltfFile::Parse(
		    Jettison::Geometry::CookModel(*source, {}, "key"), "mirror.glb");
		const auto checkSame = [](const glm::mat4 &posed, const glm::mat4 &authored)
		{
			for (glm::length_t column = 0; column < 4; ++column)
				for (glm::length_t row = 0; row < 4; ++row)
					CHECK(posed[column][row] == doctest::Approx(authored[column][row]).epsilon(1e-5));
		};
		for (const Rig &rig : {ReadGltfRig(*source), ReadGltfRig(*cooked)})
		{
			std::vector<MeshPose> poses;
			rig.EvaluatePose("", 0.0f, poses);
			REQUIRE(poses.size() == 1);
			checkSame(poses[0].transform, glm::translate(matrix, {2.0f, 1.0f, 0.0f}));
			checkSame(rig.SocketTransform("hatch").value(), glm::translate(matrix, {0.0f, 4.0f, 1.0f}));
		}
	}
}


TEST_CASE("Rig: a hierarchy as deep as the reader allows is posed without recursion")
{
	// A chain of 100,000 nodes stored leaf first, each a centimetre along X from its parent, with a
	// mesh on the leaf: its world transform is the whole chain's.
	constexpr std::size_t kDepth = 100'000;
	Rig rig;
	rig.nodes.resize(kDepth);
	for (std::size_t index = 0; index < kDepth; ++index)
	{
		rig.nodes[index].translation = {0.01f, 0.0f, 0.0f};
		rig.nodes[index].parent = index + 1 < kDepth ? static_cast<int>(index + 1) : -1;
	}
	rig.meshes.push_back({0, 0, {}, {}, {}, {}});
	std::vector<MeshPose> poses;
	rig.EvaluatePose("", 0.0f, poses);
	REQUIRE(poses.size() == 1);
	CHECK(poses[0].transform[3].x == doctest::Approx(1000.0f).epsilon(1e-3));

	// A cycle is still refused.
	rig.nodes[kDepth - 1].parent = 0;
	CHECK_THROWS_AS(rig.EvaluatePose("", 0.0f, poses), std::runtime_error);
}


namespace
{
// A mesh of two morph targets, named and weighed 0.25 and 0.5 by the mesh, drawn by two nodes: face,
// whose weights the clips move, linear (talk) and cubic (cubic), and twin, whose own weights, 1 and 0,
// override its mesh's.
std::unique_ptr<Jettison::Geometry::GltfFile> MakeShapes(const std::string &channelNode = "0")
{
	const std::string text =
	    R"({"asset":{"version":"2.0"},"buffers":[{"byteLength":108,"uri":"data:application/octet-stream;base64,AAAAAAAAAAAAAAAAAACAPwAAAAAAAAAAAAAAAAAAgD8AAAAAAAAAAAAAgD8AAAAAAAAAAAAAgD8AAAC/AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAIA/AAAAQAAAAAAAAAAA"}],)"
	    R"("bufferViews":[{"buffer":0,"byteLength":36},{"buffer":0,"byteOffset":36,"byteLength":8},)"
	    R"({"buffer":0,"byteOffset":44,"byteLength":16},{"buffer":0,"byteOffset":60,"byteLength":48}],)"
	    R"("accessors":[{"bufferView":0,"componentType":5126,"count":3,"type":"VEC3"},)"
	    R"({"bufferView":1,"componentType":5126,"count":2,"type":"SCALAR"},)"
	    R"({"bufferView":2,"componentType":5126,"count":4,"type":"SCALAR"},)"
	    R"({"bufferView":3,"componentType":5126,"count":12,"type":"SCALAR"}],)"
	    R"("meshes":[{"primitives":[{"attributes":{"POSITION":0},"targets":[{"POSITION":0},{"POSITION":0}]}],)"
	    R"("weights":[0.25,0.5],"extras":{"targetNames":["jawOpen","eyeBlinkLeft"]}},)"
	    R"({"primitives":[{"attributes":{"POSITION":0}}]}],)"
	    R"("nodes":[{"mesh":0,"name":"face"},{"mesh":0,"name":"twin","weights":[1,0]},{"mesh":1,"name":"plain"}],)"
	    R"("scenes":[{"nodes":[0,1,2]}],"scene":0,"animations":[)"
	    R"({"name":"talk","samplers":[{"input":1,"output":2}],"channels":[{"sampler":0,"target":{"node":)" +
	    channelNode +
	    R"(,"path":"weights"}}]},)"
	    R"({"name":"cubic","samplers":[{"input":1,"output":3,"interpolation":"CUBICSPLINE"}],)"
	    R"("channels":[{"sampler":0,"target":{"node":0,"path":"weights"}}]}]})";
	return Jettison::Geometry::GltfFile::Parse(std::as_bytes(std::span{text}), "shapes.gltf");
}
} // namespace


namespace
{
// models/elbow.glb, made in Blender (scripts/make-test-models.py): an arm whose mesh's pose driver
// weighs elbow-point and biceps by its forearm's bend, 0.45 and 0.6 at 65 degrees and both 1 at 130,
// with a clip of it straight and one of it bent 130 degrees. Cooked, as the engine reads it.
Rig ElbowRig()
{
	const std::vector<std::byte> bytes = Jettison::Core::ReadFile(
	    std::filesystem::path{JETTISON_TEST_CONTENT_DIR} / "models" / "elbow.glb");
	const auto source = Jettison::Geometry::GltfFile::Parse(bytes, "models/elbow.glb");
	return ReadGltfRig(*Jettison::Geometry::GltfFile::Parse(
	    Jettison::Geometry::CookModel(*source, {}, "key"), "elbow.glb"));
}


std::size_t NodeNamed(const Rig &rig, std::string_view name)
{
	const auto found = std::ranges::find(rig.nodeNames, name);
	REQUIRE(found != rig.nodeNames.end());
	return static_cast<std::size_t>(found - rig.nodeNames.begin());
}


// How far the elbow's forearm is turned from its rest, in degrees.
float Bend(const Rig &rig, const Pose &pose)
{
	const std::size_t forearm = NodeNamed(rig, "forearm");
	const glm::quat turn = glm::conjugate(rig.nodes[forearm].rotation) * pose.nodes[forearm].rotation;
	return glm::degrees(
	    2.0f * std::atan2(glm::length(glm::vec3{turn.x, turn.y, turn.z}), std::abs(turn.w)));
}


// The elbow's weights at a bend between two of its poses, by hand: the share of the further is
// sinh(x) over the two's, their angles over a quarter turn (Geometry::PoseSolver).
std::array<float, 2> ElbowWeights(float bend)
{
	const float near = std::sinh((bend > 65.0f ? bend - 65.0f : bend) / 90.0f);
	const float far = std::sinh((bend > 65.0f ? std::max(130.0f - bend, 0.0f) : 65.0f - bend) / 90.0f);
	const float share = near / (near + far);
	if (bend > 65.0f)
		return {0.45f + (0.55f * share), 0.6f + (0.4f * share)};
	return {0.45f * share, 0.6f * share};
}


void CheckDriven(const Rig &rig, const SkeletonComponent &skeleton)
{
	const float bend = Bend(rig, skeleton.pose);
	CAPTURE(bend);
	const std::array<float, 2> expected = ElbowWeights(bend);
	CHECK(skeleton.meshes.at(0).weights.at(0) == doctest::Approx(expected[0]).epsilon(1e-4));
	CHECK(skeleton.meshes.at(0).weights.at(1) == doctest::Approx(expected[1]).epsilon(1e-4));
}
} // namespace


TEST_CASE("Pose drivers: a joint's rotation weighs its mesh's shapes at the authored poses and between")
{
	const Rig rig = ElbowRig();
	REQUIRE(rig.meshes.size() == 1);
	REQUIRE(rig.meshes[0].shapes == std::vector<std::string>{"elbow-point", "biceps"});
	REQUIRE(rig.poseDrivers.at(0).size() == 1);
	const std::size_t forearm = NodeNamed(rig, "forearm");

	// The driver's weights worked out apart from the engine, in a script of their own.
	struct Reference
	{
		float bend;
		float point;
		float biceps;
	};
	for (const auto &[bend, point, biceps] : std::array<Reference, 9>{
	         {{0.0f, 0.0f, 0.0f},
	          {20.0f, 0.135308f, 0.180411f},
	          {50.0f, 0.349806f, 0.466408f},
	          {65.0f, 0.45f, 0.6f},
	          {90.0f, 0.658956f, 0.751968f},
	          {110.0f, 0.834623f, 0.879726f},
	          {130.0f, 1.0f, 1.0f},
	          {145.0f, 1.0f, 1.0f},
	          {-20.0f, 0.0f, 0.0f}}})
	{
		CAPTURE(bend);
		Pose pose;
		rig.RestPose(pose);

		// The forearm's own Z is the axis Blender's bone bends about.
		pose.nodes[forearm].rotation = rig.nodes[forearm].rotation *
		                               glm::angleAxis(glm::radians(-bend), glm::vec3{0.0f, 0.0f, 1.0f});
		std::vector<MeshPose> poses;
		rig.MeshPoses(pose, poses);
		CHECK(poses[0].weights[0] == doctest::Approx(point).epsilon(2e-6));
		CHECK(poses[0].weights[1] == doctest::Approx(biceps).epsilon(2e-6));

		// The game's weight by name stands over the driver's.
		ShapeWeightsComponent shapes;
		shapes.weights["biceps"] = 0.25f;
		rig.MeshPoses(pose, poses, &shapes);
		CHECK(poses[0].weights[0] == doctest::Approx(point).epsilon(2e-6));
		CHECK(poses[0].weights[1] == 0.25f);
	}
}


TEST_CASE("Pose drivers: a cross-fade, a layer and a hand sent to a target carry their correctives")
{
	const Rig rig = ElbowRig();
	AnimationPlayerComponent player;
	player.clipName = "Straight";
	player.fadeTime = 1.0f;
	SkeletonComponent skeleton;
	PoseRig(rig, &player, nullptr, nullptr, nullptr, 0.0f, skeleton);
	CHECK(skeleton.meshes[0].weights == std::vector<float>{0.0f, 0.0f});
	player.clipName = "Bent";
	float before = 0.0f;
	for (int frame = 0; frame < 10; ++frame)
	{
		PoseRig(rig, &player, nullptr, nullptr, nullptr, 0.1f, skeleton);
		CheckDriven(rig, skeleton);
		CHECK(skeleton.meshes[0].weights[0] > before);
		before = skeleton.meshes[0].weights[0];
	}
	CHECK(before == doctest::Approx(1.0f).epsilon(1e-5));

	// Half a layer of the bent clip over the straight one.
	player = {};
	player.clipName = "Straight";
	AnimationLayersComponent layers;
	layers.layers.resize(1);
	layers.layers[0].player.clipName = "Bent";
	layers.layers[0].weight = 0.5f;
	PoseRig(rig, &player, nullptr, &layers, nullptr, 0.0f, skeleton);
	CHECK(Bend(rig, skeleton.pose) == doctest::Approx(65.0f).epsilon(1e-3));
	CheckDriven(rig, skeleton);

	// The hand to targets, by two-bone IK.
	const std::vector<std::byte> text = Jettison::Core::ReadFile(
	    std::filesystem::path{JETTISON_TEST_CONTENT_DIR} / "animations" / "elbow.control.yaml");
	const ControlFile file = ReadControlFile(
	    std::string_view{reinterpret_cast<const char *>(text.data()), text.size()},
	    "elbow.control.yaml");
	float straightest = 180.0f;
	float sharpest = 0.0f;
	for (const glm::vec3 &target :
	     {glm::vec3{0.1f, 0.18f, 0.0f}, glm::vec3{0.3f, 0.4f, 0.0f}, glm::vec3{0.2f, 0.6f, 0.0f}})
	{
		PoseTargetsComponent targets;
		targets.limbs["hand"].position = target;
		const TargetInputs inputs{file, targets};
		for (int frame = 0; frame < 30; ++frame)
			PoseRig(rig, &player, nullptr, nullptr, nullptr, 0.1f, skeleton, nullptr, nullptr, &inputs);
		CheckDriven(rig, skeleton);
		straightest = std::min(straightest, Bend(rig, skeleton.pose));
		sharpest = std::max(sharpest, Bend(rig, skeleton.pose));
	}
	CHECK(straightest < 65.0f);
	CHECK(sharpest > 100.0f);
}


TEST_CASE("Pose drivers: a clip that keys a driven shape keeps it, and hands it over as it fades out")
{
	Rig rig = ElbowRig();
	rig.meshes[0].weights = {0.2f, 0.1f};
	Clip keyed = *FindClip(rig.clips, "Bent");
	keyed.name = "Keyed";
	keyed.tracks.push_back(
	    Hold(rig.meshes[0].nodeIndex, TrackPath::Weight, {0.3f, 0.0f, 0.0f, 0.0f}, 0));
	rig.clips.push_back(keyed);

	AnimationPlayerComponent player;
	player.clipName = "Keyed";
	player.fadeTime = 1.0f;
	SkeletonComponent skeleton;
	PoseRig(rig, &player, nullptr, nullptr, nullptr, 0.0f, skeleton);
	CHECK(skeleton.meshes[0].weights[0] == doctest::Approx(0.3f));
	CHECK(skeleton.meshes[0].weights[1] == doctest::Approx(1.0f));

	// To the clip that keys no shape, the joint held: from the clip's 0.3 to the driver's 1, evenly,
	// the rest's 0.2 nowhere in it.
	player.clipName = "Bent";
	for (int frame = 1; frame <= 4; ++frame)
	{
		PoseRig(rig, &player, nullptr, nullptr, nullptr, 0.25f, skeleton);
		CHECK(
		    skeleton.meshes[0].weights[0] ==
		    doctest::Approx(0.3f + (0.7f * 0.25f * static_cast<float>(frame))));
		CHECK(skeleton.meshes[0].weights[1] == doctest::Approx(1.0f));
	}

	// Under a layer at half weight likewise.
	AnimationLayersComponent layers;
	layers.layers.resize(1);
	layers.layers[0].player.clipName = "Keyed";
	layers.layers[0].weight = 0.5f;
	PoseRig(rig, &player, nullptr, &layers, nullptr, 0.0f, skeleton);
	CHECK(skeleton.meshes[0].weights[0] == doctest::Approx(0.65f));
}


TEST_CASE("Rig: a weights channel is a track a shape, over the node's weights or else its mesh's")
{
	const Rig rig = ReadGltfRig(*MakeShapes());
	REQUIRE(rig.meshes.size() == 3);
	CHECK(rig.meshes[0].shapes == std::vector<std::string>{"jawOpen", "eyeBlinkLeft"});
	CHECK(rig.meshes[0].weights == std::vector<float>{0.25f, 0.5f});
	CHECK(rig.meshes[1].weights == std::vector<float>{1.0f, 0.0f});
	CHECK(rig.meshes[2].weights.empty());
	const Clip *talk = FindClip(rig.clips, "talk");
	REQUIRE(talk != nullptr);
	REQUIRE(talk->tracks.size() == 2);
	CHECK(talk->tracks[1].path == TrackPath::Weight);
	CHECK(talk->tracks[1].shape == 1);
	CHECK(talk->duration == 1.0f);

	// At rest, each node's own; halfway through talk, its node's shapes halfway, the twin's its own.
	std::vector<MeshPose> poses;
	rig.EvaluatePose("", 0.0f, poses);
	CHECK(poses[0].weights == std::vector<float>{0.25f, 0.5f});
	rig.EvaluatePose("talk", 0.5f, poses);
	CHECK(poses[0].weights[0] == doctest::Approx(0.5f));
	CHECK(poses[0].weights[1] == doctest::Approx(-0.25f));
	CHECK(poses[1].weights == std::vector<float>{1.0f, 0.0f});
	CHECK(poses[2].weights.empty());

	// A cubic spline's three runs a key: its value is the middle one's, past 1 as the clip has it.
	rig.EvaluatePose("cubic", 1.0f, poses);
	CHECK(poses[0].weights == std::vector<float>{1.0f, 2.0f});

	// The game's weights by name over the clip's, on every mesh node with the name; a name no mesh
	// has, nothing.
	ShapeWeightsComponent shapes;
	shapes.weights = {{"eyeBlinkLeft", 0.75f}, {"browInnerUp", 1.0f}};
	rig.EvaluatePose("talk", 0.5f, poses, &shapes);
	CHECK(poses[0].weights[0] == doctest::Approx(0.5f));
	CHECK(poses[0].weights[1] == 0.75f);
	CHECK(poses[1].weights == std::vector<float>{1.0f, 0.75f});
	CHECK(poses[2].weights.empty());

	// A weights channel on a node whose mesh has no targets is refused as the rig is read.
	CHECK_THROWS_WITH_AS(
	    ReadGltfRig(*MakeShapes("2")), doctest::Contains("whose mesh has no morph targets"),
	    std::runtime_error);
}


namespace
{
// A mesh of three targets, browInnerUp, eyeSquintLeft and wrinkle.forehead, the last zeros with no
// view, and three wrinkle regions: forehead, driven by both shapes at gains 0.5 and 0.25, its drivers
// listed in either order, crows, by eyeSquintLeft alone, and an unnamed one, a mask's channel no
// region uses. Its clip, furrow, keys forehead's own channel from 0 to 1 over a second.
std::unique_ptr<Jettison::Geometry::GltfFile> MakeWrinkles(bool reversed)
{
	const std::string drivers = reversed ? R"({"eyeSquintLeft":0.25,"browInnerUp":0.5})"
	                                     : R"({"browInnerUp":0.5,"eyeSquintLeft":0.25})";
	const std::string text =
	    R"({"asset":{"version":"2.0"},"buffers":[{"byteLength":68,"uri":"data:application/octet-stream;base64,AAAAAAAAAAAAAAAAAACAPwAAAAAAAAAAAAAAAAAAgD8AAAAAAAAAAAAAgD8AAAAAAAAAAAAAAAAAAAAAAAAAAAAAgD8="}],)"
	    R"("bufferViews":[{"buffer":0,"byteLength":36},{"buffer":0,"byteOffset":36,"byteLength":8},)"
	    R"({"buffer":0,"byteOffset":44,"byteLength":24}],)"
	    R"("accessors":[{"bufferView":0,"componentType":5126,"count":3,"type":"VEC3"},)"
	    R"({"bufferView":1,"componentType":5126,"count":2,"type":"SCALAR"},)"
	    R"({"bufferView":2,"componentType":5126,"count":6,"type":"SCALAR"},)"
	    R"({"componentType":5126,"count":3,"type":"VEC3"}],)"
	    R"("meshes":[{"primitives":[{"attributes":{"POSITION":0},)"
	    R"("targets":[{"POSITION":0},{"POSITION":0},{"POSITION":3}]}],)"
	    R"("extras":{"targetNames":["browInnerUp","eyeSquintLeft","wrinkle.forehead"],)"
	    R"("wrinkleRegions":[{"name":"forehead","drivers":)" +
	    drivers +
	    R"(},{"name":"crows","drivers":{"eyeSquintLeft":1}},{"name":"","drivers":{}}]}}],)"
	    R"("nodes":[{"mesh":0,"name":"face"}],"scenes":[{"nodes":[0]}],"scene":0,"animations":[)"
	    R"({"name":"furrow","samplers":[{"input":1,"output":2}],)"
	    R"("channels":[{"sampler":0,"target":{"node":0,"path":"weights"}}]}]})";
	return Jettison::Geometry::GltfFile::Parse(std::as_bytes(std::span{text}), "wrinkles.gltf");
}
} // namespace


TEST_CASE(
    "Rig: a wrinkle region's weight is its drivers' by their gains, its channel's and a set value, "
    "clamped, the same in any order")
{
	std::vector<std::vector<float>> first;
	for (const bool reversed : {false, true})
	{
		CAPTURE(reversed);
		const Rig rig = ReadGltfRig(*MakeWrinkles(reversed));
		REQUIRE(rig.meshes.size() == 1);
		const RigMesh &mesh = rig.meshes[0];
		REQUIRE(mesh.regions.size() == 3);
		CHECK(mesh.regions[0].name == "forehead");
		CHECK(
		    mesh.regions[0].drivers ==
		    std::vector<std::pair<std::size_t, float>>{{0, 0.5f}, {1, 0.25f}});
		CHECK(mesh.regions[0].channel == std::optional<std::size_t>{2});
		CHECK(!mesh.regions[1].channel.has_value());
		CHECK(!mesh.regions[2].channel.has_value());

		std::vector<std::vector<float>> results;
		std::vector<MeshPose> poses;
		rig.EvaluatePose("", 0.0f, poses);
		CHECK(poses[0].regions == std::vector<float>{0.0f, 0.0f, 0.0f});

		// Halfway through furrow, its channel at 0.5: 0.4 x 0.5 + 0.8 x 0.25 + 0.5, and 0.8 x 1. The
		// channel's own weight is 0 in the pose, since it moves no vertex.
		ShapeWeightsComponent shapes;
		shapes.weights = {{"browInnerUp", 0.4f}, {"eyeSquintLeft", 0.8f}};
		rig.EvaluatePose("furrow", 0.5f, poses, &shapes);
		CHECK(poses[0].regions[0] == doctest::Approx(0.9f));
		CHECK(poses[0].regions[1] == doctest::Approx(0.8f));
		CHECK(poses[0].weights == std::vector<float>{0.4f, 0.8f, 0.0f});
		results.push_back(poses[0].regions);

		// A set value is added over the channel, not in its place, and the sum clamped: past 1, and
		// below 0. The unnamed region takes none, its name's being no region's.
		shapes.weights["wrinkle.forehead"] = 0.3f;
		shapes.weights["wrinkle.crows"] = 0.1f;
		shapes.weights["wrinkle."] = 1.0f;
		rig.EvaluatePose("furrow", 0.5f, poses, &shapes);
		CHECK(poses[0].regions[0] == 1.0f);
		CHECK(poses[0].regions[1] == doctest::Approx(0.9f));
		CHECK(poses[0].regions[2] == 0.0f);
		results.push_back(poses[0].regions);
		shapes.weights["wrinkle.forehead"] = -2.0f;
		rig.EvaluatePose("furrow", 0.5f, poses, &shapes);
		CHECK(poses[0].regions[0] == 0.0f);
		results.push_back(poses[0].regions);

		// The drivers listed in another order give the same weights, to the bit.
		if (first.empty())
			first = results;
		else
			CHECK(results == first);
	}
}


TEST_CASE(
    "Pose: a blend is the same to the bit in every order of its poses, ties included, and normalised")
{
	// Two poses tied at the heaviest weight whose rotations are in opposite hemispheres, so which is
	// the reference decides the sum's sign, and a lighter third.
	const glm::quat turn = glm::angleAxis(0.3f, glm::vec3{0.0f, 1.0f, 0.0f});
	const glm::quat back = -glm::angleAxis(2.0f, glm::vec3{0.0f, 1.0f, 0.0f});
	const glm::quat tilt = glm::angleAxis(0.4f, glm::vec3{1.0f, 0.0f, 0.0f});
	REQUIRE(glm::dot(turn, back) < 0.0f);
	const std::array<Pose, 3> poses{
	    MakePose({1.0f, 0.0f, 0.0f}, turn, glm::vec3{1.0f}, 0.1f),
	    MakePose({0.0f, 2.0f, 0.0f}, back, glm::vec3{2.0f}, 0.7f),
	    MakePose({0.0f, 0.0f, 3.0f}, tilt, glm::vec3{0.5f}, -0.3f)};
	const std::array<float, 3> weights{0.4f, 0.4f, 0.2f};

	std::array<std::size_t, 3> order{0, 1, 2};
	std::optional<Pose> first;
	do
	{
		std::array<WeightedPose, 3> list{};
		for (std::size_t index = 0; index < 3; ++index)
			list[index] = {&poses[order[index]], weights[order[index]], order[index]};
		Pose blended;
		BlendPoses(list, blended);
		if (!first)
		{
			first = blended;
			continue;
		}
		CHECK(Same(blended.nodes[0], first->nodes[0]));
		CHECK(blended.weights == first->weights);
		CHECK(blended.nodeCover == first->nodeCover);
	} while (std::ranges::next_permutation(order).found);

	// Normalised: a unit rotation, covers of 1, and the same at three times the weights.
	CHECK(glm::length(first->nodes[0].rotation) == doctest::Approx(1.0f));
	CHECK(first->nodeCover[0] == doctest::Approx(1.0f));
	CHECK(first->nodes[0].translation.x == doctest::Approx(0.4f));
	CHECK(first->nodes[0].translation.y == doctest::Approx(0.8f));
	CHECK(first->weights[0][0] == doctest::Approx(0.04f + 0.28f - 0.06f));
	const std::array<WeightedPose, 3> heavier{
	    {{&poses[0], 1.2f, 0}, {&poses[1], 1.2f, 1}, {&poses[2], 0.6f, 2}}};
	Pose scaled;
	BlendPoses(heavier, scaled);
	for (int axis = 0; axis < 4; ++axis)
		CHECK(scaled.nodes[0].rotation[axis] == doctest::Approx(first->nodes[0].rotation[axis]));
	CHECK(scaled.nodes[0].scale.x == doctest::Approx(first->nodes[0].scale.x));

	// The tie goes to the first place: given the other the reference, the sum's sign turns over.
	const std::array<WeightedPose, 3> swapped{
	    {{&poses[0], 0.4f, 1}, {&poses[1], 0.4f, 0}, {&poses[2], 0.2f, 2}}};
	Pose other;
	BlendPoses(swapped, other);
	CHECK(glm::dot(other.nodes[0].rotation, first->nodes[0].rotation) < 0.0f);

	// A pose that does not cover a value leaves it to the others, and the cover follows the weights.
	Pose uncovered = poses[2];
	uncovered.nodeCover = {0.0f};
	const std::array<WeightedPose, 2> partial{{{&poses[0], 0.5f, 0}, {&uncovered, 0.5f, 1}}};
	Pose half;
	BlendPoses(partial, half);
	CHECK(half.nodes[0].translation == poses[0].nodes[0].translation);
	CHECK(glm::dot(half.nodes[0].rotation, turn) == doctest::Approx(1.0f));
	CHECK(half.nodeCover[0] == 0.5f);
}


TEST_CASE("Playback: a changed clip fades from the pose the player is in, a fade part-way included")
{
	Rig rig = MakeSlidingRig();
	rig.clips.push_back(
	    {"hold", 0.0f, {Hold(1, TrackPath::Translation, {4.0f, 1.0f, 0.0f, 0.0f})}, {}});
	rig.clips.push_back(
	    {"lift", 0.0f, {Hold(1, TrackPath::Translation, {0.0f, 3.0f, 0.0f, 0.0f})}, {}});

	// The first clip does not fade: nothing was posed before it.
	AnimationPlayerComponent player;
	player.clipName = "slide";
	PosePlayer(rig, player, 0.5f);
	CHECK(player.pose.nodes[1].translation.x == doctest::Approx(0.5f));
	CHECK(player.fadeLeft == 0.0f);
	const Pose before = player.pose;

	// The change starts where the rig is, to the bit, and fades evenly to the new clip.
	player.clipName = "hold";
	player.fadeTime = 1.0f;
	PosePlayer(rig, player, 0.0f);
	CHECK(Same(player.pose.nodes[1], before.nodes[1]));
	PosePlayer(rig, player, 0.25f);
	CHECK(player.pose.nodes[1].translation.x == doctest::Approx(0.75f * 0.5f + 0.25f * 4.0f));
	const Pose partWay = player.pose;

	// Changed again part-way, it fades from the part-way pose, not from either clip's.
	player.clipName = "lift";
	PosePlayer(rig, player, 0.0f);
	CHECK(Same(player.pose.nodes[1], partWay.nodes[1]));
	PosePlayer(rig, player, 0.5f);
	CHECK(player.pose.nodes[1].translation.x == doctest::Approx(0.5f * 1.375f));
	CHECK(player.pose.nodes[1].translation.y == doctest::Approx(0.5f * 1.0f + 0.5f * 3.0f));
	PosePlayer(rig, player, 0.5f);
	CHECK(player.fadeLeft == 0.0f);
	CHECK(player.pose.nodes[1].translation == glm::vec3{0.0f, 3.0f, 0.0f});

	// No clip fades to the rest, which the clip's cover gives back to as the rig is posed; a fade
	// time of 0 cuts.
	SkeletonComponent skeleton;
	player.clipName.clear();
	PoseRig(rig, &player, nullptr, nullptr, nullptr, 0.5f, skeleton);
	CHECK_FALSE(AtRest(player));
	CHECK(skeleton.pose.nodes[1].translation.y == doctest::Approx(2.0f));
	player.clipName = "hold";
	player.fadeTime = 0.0f;
	PoseRig(rig, &player, nullptr, nullptr, nullptr, 0.0f, skeleton);
	CHECK(skeleton.pose.nodes[1].translation == glm::vec3{4.0f, 1.0f, 0.0f});
	player.clipName.clear();
	PoseRig(rig, &player, nullptr, nullptr, nullptr, 0.0f, skeleton);
	CHECK(AtRest(player));
	CHECK(Same(skeleton.pose.nodes[1], rig.nodes[1]));
}


TEST_CASE("Playback: a masked layer moves its joints and their children, the others as below has them")
{
	// A root with a spine, an arm on the spine and a hand on the arm, and a leg; one mesh node with
	// a shape.
	Rig rig;
	rig.nodes = {{}, {0}, {1}, {2}, {0}};
	rig.nodeNames = {"root", "spine", "arm", "hand", "leg"};
	rig.meshes.push_back({0, 0, {{3, glm::mat4{1.0f}}}, {"blink"}, {0.0f}, {}});
	const glm::vec3 y{0.0f, 1.0f, 0.0f};
	Clip walk{"walk", 0.0f, {}, {}};
	Clip wave{"wave", 0.0f, {}, {}};
	for (std::size_t node = 1; node < 5; ++node)
	{
		walk.tracks.push_back(
		    Hold(node, TrackPath::Rotation, Rotation(0.1f * static_cast<float>(node), y)));
		wave.tracks.push_back(
		    Hold(node, TrackPath::Rotation, Rotation(-0.5f * static_cast<float>(node), y)));
	}
	walk.tracks.push_back(Hold(0, TrackPath::Translation, {0.0f, 0.0f, 1.0f, 0.0f}));
	rig.clips = {
	    walk, wave, {"blink", 0.0f, {Hold(0, TrackPath::Weight, {0.8f, 0.0f, 0.0f, 0.0f})}, {}}};
	Pose walked;
	Pose waved;
	rig.SampleClip(rig.clips[0], 0.0f, walked);
	rig.SampleClip(rig.clips[1], 0.0f, waved);

	std::vector<std::uint8_t> mask;
	rig.JointMask(std::vector<std::string>{"arm"}, mask);
	CHECK(mask == std::vector<std::uint8_t>{0, 0, 1, 1, 0});

	AnimationPlayerComponent player;
	player.clipName = "walk";
	AnimationLayersComponent layers;
	layers.layers.resize(2);
	layers.layers[0].player.clipName = "wave";
	layers.layers[0].joints = {"arm"};
	layers.layers[1].player.clipName = "blink";
	SkeletonComponent skeleton;
	PoseRig(rig, &player, nullptr, &layers, nullptr, 0.0f, skeleton);
	for (const std::size_t node : std::array<std::size_t, 3>{0, 1, 4})
		CHECK(Same(skeleton.pose.nodes[node], walked.nodes[node]));
	for (const std::size_t node : std::array<std::size_t, 2>{2, 3})
		CHECK(Same(skeleton.pose.nodes[node], waved.nodes[node]));

	// The unmasked face layer moves its shape alone, and the mesh pose carries it.
	CHECK(skeleton.pose.weights[0][0] == 0.8f);
	CHECK(skeleton.meshes[0].weights[0] == 0.8f);

	// At half weight the arm is between the two, the rest still the walk's.
	layers.layers[0].weight = 0.5f;
	PoseRig(rig, &player, nullptr, &layers, nullptr, 0.0f, skeleton);
	CHECK(Same(skeleton.pose.nodes[1], walked.nodes[1]));
	const glm::quat between = glm::angleAxis(0.5f * (0.2f - 1.0f), y);
	CHECK(std::abs(glm::dot(skeleton.pose.nodes[2].rotation, between)) == doctest::Approx(1.0f));
}


namespace
{
// A character: a root with a spine, an arm on the spine and a hand on the arm, and a leg; one mesh
// node with three shapes and a wrinkle region, frown, driven by browDown. Its clips: walk turns the
// spine, wave the arm, angry weighs browDown 1 and talk blink and jawOpen 1.
Rig MakeCharacter()
{
	Rig rig;
	rig.nodes = {{}, {0}, {1}, {2}, {0}};
	rig.nodeNames = {"root", "spine", "arm", "hand", "leg"};
	rig.meshes.push_back(
	    {0,
	     0,
	     {{3, glm::mat4{1.0f}}},
	     {"blink", "jawOpen", "browDown"},
	     {0.0f, 0.0f, 0.0f},
	     {{"frown", {{2, 1.0f}}, std::nullopt}}});
	const glm::vec3 y{0.0f, 1.0f, 0.0f};
	const glm::vec4 one{1.0f, 0.0f, 0.0f, 0.0f};
	rig.clips = {
	    {"walk", 0.0f, {Hold(1, TrackPath::Rotation, Rotation(0.2f, y))}, {}},
	    {"wave", 0.0f, {Hold(2, TrackPath::Rotation, Rotation(-1.0f, y))}, {}},
	    {"angry", 0.0f, {Hold(0, TrackPath::Weight, one, 2)}, {}},
	    {"talk", 0.0f, {Hold(0, TrackPath::Weight, one, 0), Hold(0, TrackPath::Weight, one, 1)}, {}}};
	return rig;
}


// Three layers: the arm alone, the whole face, and the speech layer masked to jawOpen. Waving waves
// at half weight; angry, unless calm, plays angry and sets blink and the frown's region; any mood
// plays talk on the face; speech plays talk on its layer at once.
constexpr std::string_view kControl = R"(version: 1
layers:
  - name: arms
    joints: [arm]
  - name: face
  - name: speech
    shapes: [jawOpen]
rules:
  - all: [body.waving]
    layer: arms
    clip: wave
    fade: 1
    weight: 0.5
  - all: [face.mood.angry]
    none: [face.calm]
    layer: face
    clip: angry
    fade: 1
    shapes: {blink: 0.25, wrinkle.frown: 0.5}
  - any: [face.mood, face.happy]
    layer: face
    clip: talk
    fade: 0.5
  - all: [speech]
    layer: speech
    clip: talk
    fade: 0
)";


// The character's player, control and tags, run a frame at a time as the scene's update runs them.
struct Character
{
	Rig rig = MakeCharacter();
	ControlFile file = ReadControlFile(kControl, "test.control.yaml");
	AnimationPlayerComponent player;
	AnimationControlComponent control;
	entt::registry scene;
	entt::entity entity{scene.create()};
	SkeletonComponent skeleton;


	Character()
	{
		player.clipName = "walk";
	}


	void Frame(float frameTime, std::uint32_t revision = 1)
	{
		RunControl(
		    file, revision, scene.try_get<Jettison::Cues::TagsComponent>(entity), control, frameTime);
		PoseRig(rig, &player, &control, nullptr, nullptr, frameTime, skeleton);
	}


	float Shape(std::size_t shape) const
	{
		return skeleton.meshes[0].weights[shape];
	}
};
} // namespace


TEST_CASE("Control file: layers, rules by their tags, and the shapes they set")
{
	const ControlFile file = ReadControlFile(kControl, "test.control.yaml");
	REQUIRE(file.layers.size() == 3);
	CHECK(file.layers[0].joints == std::vector<std::string>{"arm"});
	CHECK(file.layers[2].shapes == std::vector<std::string>{"jawOpen"});
	REQUIRE(file.rules.size() == 4);
	CHECK(file.rules[1].layer == 1);
	CHECK(file.rules[1].clip == "angry");
	CHECK(file.rules[1].when.all == std::vector{Jettison::Core::StringId{"face.mood.angry"}});
	CHECK(file.rules[1].when.none == std::vector{Jettison::Core::StringId{"face.calm"}});
	CHECK(file.rules[0].weight == 0.5f);
	CHECK(file.rules[2].fade == 0.5f);
	CHECK(file.rules[2].loop);
	CHECK(file.shapes == std::vector<std::string>{"blink", "wrinkle.frown"});
	CHECK(file.rules[1].shapes == std::vector<std::pair<std::size_t, float>>{{0, 0.25f}, {1, 0.5f}});
}


TEST_CASE("Control file: a file a character could not play is refused, naming the file and the rule")
{
	const std::vector<std::pair<std::string, std::string>> cases{
	    {"version: 1\nlayers: [{name: face}, {name: face}]",
	     "layer names must be non-empty and unique"},
	    {"version: 1\nlayers: [{joints: [arm]}]", "layer names must be non-empty and unique"},
	    {"version: 1\nrules: [{layer: face, clip: angry}]",
	     "rule 1 plays on layer 'face', which the file does not name"},
	    {"version: 1\nrules: [{clip: angry}]", "rule 1 plays clip 'angry' on no layer"},
	    {"version: 1\nrules: [{all: [speech]}]", "rule 1 plays on no layer and sets no shape"},
	    {"version: 1\nrules: [{blend: animations/walk.blendspace.yaml}]",
	     "rule 1 plays blend space 'animations/walk.blendspace.yaml' on no layer"},
	    {"version: 1\nlayers: [{name: body}]\nrules: [{layer: body, clip: Walk, blend: walk}]",
	     "rule 1 plays both a clip and a blend space"},
	    {"version: 1\nlayers: [{name: body}]\nrules: [{layer: body, blend: ../walk}]",
	     "rule 1 plays blend space '../walk', which is not a virtual path"},
	    {"version: 1\nlayers: [{name: face}]\nrules: [{layer: face}, {all: [face..mood], layer: face}]",
	     "rule 2 names 'face..mood', which is not a tag"},
	    {"version: 1\nlayers: [{name: face}]\nrules: [{layer: face, fade: -1}]",
	     "rule 1 fades for a time that is negative"},
	    {"version: 1\nlayers: [{name: face}]\nrules: [{layer: face, speed: -1}]",
	     "rule 1 plays at a speed that is negative"},
	    {"version: 1\nlayers: [{name: face}]\nrules: [{layer: face, weight: 1.5}]",
	     "rule 1 weighs its layer other than from 0 to 1"},
	    {"version: 1\nrules: [{shapes: {'': 1}}]", "rule 1 sets shape '' to a weight"},
	    {"version: 1\nrules: [{voice: true}]", "rule 1 plays the voice's clip on no layer"},
	    {"version: 1\nlayers: [{name: face}]\nrules: [{layer: face, voice: true, clip: talk}]",
	     "rule 1 plays both the voice's clip and one of its own"},
	    {"version: 1\nlayers: [{name: face}]\nrules: [{layer: face, clips: angry}]", "clips"},
	    {"version: 2\nlayers: []", "version"}};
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
}


TEST_CASE("Control: a tag chooses its rule's clip, layer and weights, and the change cross-fades")
{
	Character character;

	// No tag: no rule holds, and the layers move nothing; the walk is the player's.
	character.Frame(0.1f);
	for (const ControlLayer &layer : character.control.layers)
		CHECK(layer.rule == kNoRule);
	CHECK(character.skeleton.meshes[0].weights == std::vector<float>{0.0f, 0.0f, 0.0f});
	CHECK(Same(character.skeleton.pose.nodes[2], character.rig.nodes[2]));

	// Angry: the face layer plays angry, fading in over its second from where it was, and the rule's
	// blink and frown are faded in with it, the region the sum of its driver's and the set value.
	Jettison::Cues::HoldTag(character.scene, character.entity, "face.mood.angry");
	character.Frame(0.0f);
	CHECK(character.control.layers[1].rule == 1);
	CHECK(character.control.layers[1].layer.player.clipName == "angry");
	CHECK(character.Shape(2) == 0.0f);
	character.Frame(0.5f);
	CHECK(character.Shape(2) == doctest::Approx(0.5f));
	CHECK(character.Shape(0) == doctest::Approx(0.125f));
	CHECK(character.skeleton.meshes[0].regions[0] == doctest::Approx(0.5f + 0.25f));
	character.Frame(0.5f);
	CHECK(character.Shape(2) == 1.0f);
	CHECK(character.Shape(0) == 0.25f);
	CHECK(character.skeleton.meshes[0].regions[0] == 1.0f);

	// The talk rule holds too, its any matched by angry's parent, but angry is first. Calm stops
	// angry, and the face cross-fades to talk over talk's half second, the blink given back to the
	// layers over angry's second.
	CHECK(character.control.layers[1].rule == 1);
	Jettison::Cues::HoldTag(character.scene, character.entity, "face.calm");
	character.Frame(0.25f);
	CHECK(character.control.layers[1].rule == 2);
	CHECK(character.control.layers[1].layer.player.clipName == "talk");
	CHECK(character.Shape(2) == doctest::Approx(0.5f));
	CHECK(character.Shape(1) == doctest::Approx(0.5f));
	character.Frame(0.25f);
	CHECK(character.Shape(2) == 0.0f);
	CHECK(character.Shape(1) == 1.0f);
	CHECK(character.Shape(0) == doctest::Approx(0.5f * 1.0f + 0.5f * 0.25f));
	character.Frame(0.5f);
	CHECK(character.Shape(0) == 1.0f);

	// Waving: the arm alone, at the rule's half weight, the wave fading in over its second.
	const glm::vec3 y{0.0f, 1.0f, 0.0f};
	const glm::quat wave = glm::angleAxis(-1.0f, y);
	Jettison::Cues::HoldTag(character.scene, character.entity, "body.waving");
	character.Frame(0.5f);
	CHECK(character.control.layers[0].layer.weight == 0.5f);
	CHECK(
	    std::abs(
	        glm::dot(
	            character.skeleton.pose.nodes[2].rotation,
	            glm::normalize(0.75f * glm::quat{1.0f, 0.0f, 0.0f, 0.0f} + 0.25f * wave))) ==
	    doctest::Approx(1.0f));
	character.Frame(0.5f);
	CHECK(character.control.layers[0].layer.weight == 0.5f);
	CHECK(
	    std::abs(glm::dot(character.skeleton.pose.nodes[2].rotation, glm::angleAxis(-0.5f, y))) ==
	    doctest::Approx(1.0f));
	CHECK(Same(character.skeleton.pose.nodes[4], character.rig.nodes[4]));

	// Speech: its layer is masked to jawOpen, so talk's blink stays the face layer's, and it cuts.
	Jettison::Cues::ReleaseTag(character.scene, character.entity, "face.calm");
	Jettison::Cues::ReleaseTag(character.scene, character.entity, "face.mood.angry");
	character.Frame(2.0f);
	CHECK(character.control.layers[1].rule == kNoRule);
	CHECK(character.Shape(0) == 0.0f);
	Jettison::Cues::HoldTag(character.scene, character.entity, "speech");
	character.Frame(0.0f);
	CHECK(character.Shape(1) == 1.0f);
	CHECK(character.Shape(0) == 0.0f);

	// A new revision of the file builds the control again, and its first choice cuts.
	Jettison::Cues::ReleaseTag(character.scene, character.entity, "speech");
	Jettison::Cues::HoldTag(character.scene, character.entity, "face.mood.angry");
	character.Frame(0.0f, 2);
	CHECK(character.control.revision == 2);
	CHECK(character.Shape(2) == 1.0f);
	CHECK(character.Shape(1) == 0.0f);
}


TEST_CASE("Control: a voice rule plays the line's clip at the voice's time, masked, while it is said")
{
	Character character;
	character.file = ReadControlFile(
	    R"(version: 1
layers: [{name: speech, shapes: [jaw*]}]
rules:
  - {layer: speech, voice: true, fade: 0.5}
  - {layer: speech, clip: angry, fade: 0})",
	    "voice.control.yaml");
	const glm::vec4 one{1.0f, 0.0f, 0.0f, 0.0f};
	Track jaw = Hold(0, TrackPath::Weight, one, 1);
	jaw.times = {0.0f, 1.0f};
	jaw.values = {{0.0f, 0.0f, 0.0f, 0.0f}, one};
	character.rig.clips.push_back(
	    {"hail", 1.0f, {jaw, Hold(0, TrackPath::Weight, one, 0)}, {{0.5f, "heard"}}});
	const auto frame = [&](float frameTime, const SpeechComponent *pSpeech)
	{
		RunControl(character.file, 1, nullptr, character.control, frameTime, pSpeech);
		PoseRig(
		    character.rig, &character.player, &character.control, nullptr, nullptr, frameTime,
		    character.skeleton);
	};

	// Nothing said: the rule does not hold, and the next has the layer, whose mask leaves it nothing.
	frame(0.1f, nullptr);
	CHECK(character.control.layers[0].rule == 1);

	// The voice's time, whatever the frames', forwards and back, once faded in; the blink the clip
	// keys is not the mask's, and its event is not heard.
	SpeechComponent speech{"hail", 0.0f};
	frame(0.5f, &speech);
	CHECK(character.control.layers[0].rule == 0);
	for (const float time : {0.25f, 0.25f, 0.75f, 0.5f})
	{
		speech.time = time;
		frame(0.1f, &speech);
		CHECK(character.Shape(1) == doctest::Approx(time));
		CHECK(character.Shape(0) == 0.0f);
		CHECK(character.skeleton.events.empty());
	}

	// Another line at once cross-fades over the rule's half second.
	speech = {"talk", 0.0f};
	frame(0.25f, &speech);
	CHECK(character.Shape(1) == doctest::Approx(0.75f));
	frame(0.25f, &speech);
	CHECK(character.Shape(1) == 1.0f);

	// Said: the next rule has the layer back, playing.
	frame(0.0f, nullptr);
	CHECK(character.control.layers[0].rule == 1);
	CHECK(character.control.layers[0].layer.player.playing);
	CHECK(character.Shape(1) == 0.0f);
}


TEST_CASE("Control: another file at the same revision, of as many layers and shapes, is built again")
{
	Character character;
	character.control.file = "one.control.yaml";
	character.file = ReadControlFile(
	    "version: 1\nlayers: [{name: body}]\nrules: [{layer: body, clip: walk, fade: 1}]",
	    character.control.file);
	character.Frame(0.1f);
	CHECK(character.control.layers[0].layer.player.clipName == "walk");
	character.control.file = "two.control.yaml";
	character.file = ReadControlFile(
	    "version: 1\nlayers: [{name: body, joints: [arm]}]\nrules: [{layer: body, clip: wave, fade: "
	    "1}]",
	    character.control.file);

	// Its first choice cuts, as a reload's does.
	character.Frame(0.0f);
	CHECK(character.control.layers[0].layer.player.clipName == "wave");
	CHECK(character.control.layers[0].layer.joints == std::vector<std::string>{"arm"});
	CHECK(glm::angle(character.skeleton.pose.nodes[2].rotation) == doctest::Approx(1.0f));
}


TEST_CASE("Control: a rule that wins while the last one's fade runs out takes over from what is shown")
{
	Character character;
	character.player.clipName.clear();
	character.file = ReadControlFile(
	    R"(version: 1
layers: [{name: arm, joints: [arm]}]
rules:
  - {all: [a], layer: arm, clip: wave, fade: 1, shapes: {blink: 1}}
  - {all: [b], layer: arm, weight: 0.5, fade: 1, clip: wave, shapes: {blink: 0}}
)",
	    "test.control.yaml");
	const auto turned = [&] { return glm::angle(character.skeleton.pose.nodes[2].rotation); };
	character.Frame(0.0f);
	Jettison::Cues::HoldTag(character.scene, character.entity, "a");
	character.Frame(1.0f);
	CHECK(character.Shape(0) == 1.0f);
	CHECK(turned() == doctest::Approx(1.0f));

	// Let go, then another rule a tenth of the way out: no time passed, nothing moves.
	Jettison::Cues::ReleaseTag(character.scene, character.entity, "a");
	character.Frame(0.1f);
	const float blink = character.Shape(0);
	const float turn = turned();
	CHECK(blink == doctest::Approx(0.9f));
	Jettison::Cues::HoldTag(character.scene, character.entity, "b");
	character.Frame(0.0f);
	CHECK(character.Shape(0) == doctest::Approx(blink));
	CHECK(turned() == doctest::Approx(turn));
	character.Frame(1.0f);
	CHECK(character.Shape(0) == 0.0f);
	CHECK(turned() == doctest::Approx(0.5f));

	// Faded out altogether, the next rule's values are set at once and only faded in.
	Jettison::Cues::ReleaseTag(character.scene, character.entity, "b");
	character.Frame(1.0f);
	Jettison::Cues::HoldTag(character.scene, character.entity, "a");
	character.Frame(0.5f);
	CHECK(character.Shape(0) == doctest::Approx(0.5f));
	CHECK(character.control.layers[0].layer.weight == 1.0f);
}


TEST_CASE("Control: the pose is the same to the bit whatever order a frame's tags were held in")
{
	std::array<std::string_view, 4> order{"body.waving", "face.calm", "face.mood.angry", "speech"};
	std::optional<Character> first;
	do
	{
		Character character;
		character.Frame(0.1f);
		for (const std::string_view tag : order)
			Jettison::Cues::HoldTag(character.scene, character.entity, tag);
		for (int frame = 0; frame < 3; ++frame)
			character.Frame(0.3f);
		if (!first)
		{
			first.emplace(std::move(character));
			continue;
		}
		CHECK(character.control.layers[1].rule == 2);
		for (std::size_t node = 0; node < character.rig.nodes.size(); ++node)
			CHECK(Same(character.skeleton.pose.nodes[node], first->skeleton.pose.nodes[node]));
		CHECK(character.skeleton.meshes[0].weights == first->skeleton.meshes[0].weights);
		CHECK(character.skeleton.meshes[0].regions == first->skeleton.meshes[0].regions);
	} while (std::ranges::next_permutation(order).found);
}


TEST_CASE("Playback: a layer masked to shapes moves only those, the others as below has them")
{
	Rig rig = MakeCharacter();
	std::vector<std::vector<std::uint8_t>> mask;
	rig.ShapeMask(std::vector<std::string>{"jawOpen", "cheekPuff"}, mask);
	CHECK(mask == std::vector<std::vector<std::uint8_t>>{{0, 1, 0}});
	rig.ShapeMask(std::vector<std::string>{"b*", "jaw"}, mask);
	CHECK(mask == std::vector<std::vector<std::uint8_t>>{{1, 0, 1}});
	rig.ShapeMask({}, mask);
	CHECK(mask.empty());

	AnimationLayersComponent layers;
	layers.layers.resize(1);
	layers.layers[0].player.clipName = "talk";
	layers.layers[0].shapes = {"jawOpen"};
	SkeletonComponent skeleton;
	PoseRig(rig, nullptr, nullptr, &layers, nullptr, 0.0f, skeleton);
	CHECK(skeleton.meshes[0].weights == std::vector<float>{0.0f, 1.0f, 0.0f});
}


namespace
{
// models/walker.glb's rig, made in Blender (scripts/make-test-models.py), each clip given the foot
// contacts and the velocity the cook finds (FindStride), as its cooked file has them.
Rig WalkerRig()
{
	const std::vector<std::byte> bytes = Jettison::Core::ReadFile(
	    std::filesystem::path{JETTISON_TEST_CONTENT_DIR} / "models" / "walker.glb");
	Rig rig = ReadGltfRig(*Jettison::Geometry::GltfFile::Parse(bytes, "models/walker.glb"));
	for (std::size_t index = 0; index < rig.clips.size(); ++index)
	{
		const std::optional<Stride> stride = FindStride(rig, rig.clips[index], "foot.L", "foot.R");
		if (!stride)
			continue;
		Clip &clip = rig.clips[index];
		clip.events.insert(clip.events.end(), stride->contacts.begin(), stride->contacts.end());
		std::ranges::sort(
		    clip.events, [](const ClipEvent &a, const ClipEvent &b)
		    { return std::tie(a.time, a.name) < std::tie(b.time, b.name); });
		clip.velocity = stride->velocity;
	}
	return rig;
}


// The node's place in the model's space, as the pose has it.
glm::vec3 PlaceOf(const Rig &rig, const Pose &pose, std::string_view name)
{
	const auto found = std::ranges::find(rig.nodeNames, name);
	REQUIRE(found != rig.nodeNames.end());
	glm::mat4 transform{1.0f};
	for (auto node = static_cast<int>(found - rig.nodeNames.begin()); node >= 0;
	     node = rig.nodes[static_cast<std::size_t>(node)].parent)
	{
		const RigNode &local = pose.nodes[static_cast<std::size_t>(node)];
		transform = glm::translate(glm::mat4{1.0f}, local.translation) *
		            glm::mat4_cast(local.rotation) * glm::scale(glm::mat4{1.0f}, local.scale) *
		            transform;
	}
	return glm::vec3{transform[3]};
}


// The weights' point: each sample's point by its weight, summed.
glm::vec2 WeighedPoint(const BlendSpace &space, const std::vector<float> &weights)
{
	glm::vec2 point{0.0f};
	for (std::size_t sample = 0; sample < weights.size(); ++sample)
		point += weights[sample] * space.samples[sample].at;
	return point;
}


float Sum(const std::vector<float> &weights)
{
	float sum = 0.0f;
	for (const float weight : weights)
		sum += weight;
	return sum;
}


std::string Grid()
{
	std::string grid = "version: 1\naxes: [x, z]\nsamples:\n";
	for (int z = 0; z < 3; ++z)
		for (int x = 0; x < 3; ++x)
			grid += std::format("  - {{clip: C{}{}, at: [{}, {}]}}\n", x, z, x, z);
	return grid;
}

constexpr const char *kWalkRun = R"(version: 1
axes: [speed]
samples:
  - {clip: Walk, at: [1.2]}
  - {clip: Run, at: [3.5]}
)";

constexpr const char *kStar =
    "version: 1\naxes: [x, z]\nsamples: [{clip: Idle, at: [0, 0]}, {clip: Walk, at: [0, 1.2]}, "
    "{clip: Back, at: [0, -1.2]}, {clip: Left, at: [1.2, 0]}, {clip: Right, at: [-1.2, 0]}]";
} // namespace


TEST_CASE("Blend space: a file's axes and samples, its triangles made, and what cannot blend refused")
{
	const BlendSpace line = ReadBlendSpace(kWalkRun, "walk-run.blendspace.yaml");
	CHECK(line.axes == std::vector{BlendAxis::Speed});
	REQUIRE(line.samples.size() == 2);
	CHECK(line.samples[1].clip == "Run");
	CHECK(line.samples[1].at == glm::vec2{3.5f, 0.0f});
	CHECK(line.triangles.empty());

	// Idle in the middle of four, and a grid of nine, whose squares' corners share their circles: each
	// square taken as two triangles, the same two every time.
	const BlendSpace star = ReadBlendSpace(kStar, "star.blendspace.yaml");
	CHECK(star.axes == std::vector{BlendAxis::X, BlendAxis::Z});
	CHECK(star.triangles.size() == 4);
	CHECK(star.boundary.size() == 4);
	const BlendSpace squares = ReadBlendSpace(Grid(), "grid.blendspace.yaml");
	CHECK(squares.triangles.size() == 8);
	CHECK(squares.boundary.size() == 8);
	CHECK(ReadBlendSpace(Grid(), "grid.blendspace.yaml").triangles == squares.triangles);

	const std::vector<std::pair<std::string, std::string>> cases{
	    {"version: 1\naxes: []\nsamples: []", "other than one or two axes"},
	    {"version: 1\naxes: [x, y, z]", "other than one or two axes"},
	    {"version: 1\naxes: [pace]", "axis 'pace' is none of speed, x, y and z"},
	    {"version: 1\naxes: [x, x]", "axis 'x' is named twice"},
	    {"version: 1\naxes: [speed]\nsamples: [{clip: Walk, at: [1]}]", "it has 1 samples"},
	    {"version: 1\naxes: [x, z]\nsamples: [{clip: A, at: [0, 0]}, {clip: B, at: [1, 0]}]",
	     "it has 2 samples, where 2 axes take from 3"},
	    {"version: 1\naxes: [speed]\nsamples: [{at: [0]}, {clip: Walk, at: [1]}]",
	     "sample 1 names no clip"},
	    {"version: 1\naxes: [speed]\nsamples: [{clip: Idle, at: [0, 1]}, {clip: Walk, at: [1]}]",
	     "sample 1 is not at a finite number for each axis"},
	    {"version: 1\naxes: [speed]\nsamples: [{clip: Idle, at: [.nan]}, {clip: Walk, at: [1]}]",
	     "sample 1 is not at a finite number"},
	    {"version: 1\naxes: [speed]\nsamples: [{clip: Idle, at: [1]}, {clip: Walk, at: [1]}]",
	     "sample 2 is at another's point"},
	    {"version: 1\naxes: [x, z]\nsamples: [{clip: A, at: [0, 0]}, {clip: B, at: [1, 1]}, "
	     "{clip: C, at: [2, 2]}]",
	     "its samples lie on one line"},
	    {"version: 1\naxes: [speed]\nsamples: [{clip: Idle, at: [0]}, {clip: Walk, at: [1]}]\nrate: 2",
	     "rate"},
	    {"version: 2\naxes: [speed]", "version"}};
	for (const auto &[text, expected] : cases)
	{
		CAPTURE(text);
		CHECK_THROWS_WITH_AS(
		    ReadBlendSpace(text, "bad.blendspace.yaml"),
		    doctest::Contains("Blend space 'bad.blendspace.yaml': "), Jettison::Serialise::FormatError);
		CHECK_THROWS_WITH_AS(
		    ReadBlendSpace(text, "bad.blendspace.yaml"), doctest::Contains(expected.c_str()),
		    Jettison::Serialise::FormatError);
	}
}


TEST_CASE("Blend space: one axis weighs the samples either side, two the triangle's corners")
{
	std::vector<float> weights;

	// One axis, its samples out of order: the nearer end past them, linear between.
	const BlendSpace line = ReadBlendSpace(
	    "version: 1\naxes: [speed]\nsamples: [{clip: Walk, at: [1.2]}, {clip: Idle, at: [0]}, "
	    "{clip: Run, at: [3.5]}]",
	    "gait.blendspace.yaml");
	const std::vector<std::pair<float, std::vector<float>>> along{
	    {-1.0f, {0.0f, 1.0f, 0.0f}}, {0.0f, {0.0f, 1.0f, 0.0f}},  {0.6f, {0.5f, 0.5f, 0.0f}},
	    {1.2f, {1.0f, 0.0f, 0.0f}},  {2.35f, {0.5f, 0.0f, 0.5f}}, {3.5f, {0.0f, 0.0f, 1.0f}},
	    {9.0f, {0.0f, 0.0f, 1.0f}}};
	for (const auto &[speed, expected] : along)
	{
		CAPTURE(speed);
		BlendWeights(line, {speed, 0.0f}, weights);
		REQUIRE(weights.size() == 3);
		for (std::size_t sample = 0; sample < 3; ++sample)
			CHECK(weights[sample] == doctest::Approx(expected[sample]).epsilon(1e-5));
	}

	// The speed is the velocity's length, whichever way it points.
	BlendWeights(line, BlendPoint(line, {0.0f, 0.6f, -0.8f}), weights);
	CHECK(weights[0] == doctest::Approx(1.0f / 1.2f).epsilon(1e-5));

	// Two axes: each sample alone at its point; half and half half-way along an edge; a third each at
	// a triangle's centroid; past the boundary, its nearest point on it.
	const BlendSpace star = ReadBlendSpace(kStar, "star.blendspace.yaml");
	for (std::size_t sample = 0; sample < star.samples.size(); ++sample)
	{
		BlendWeights(star, star.samples[sample].at, weights);
		CHECK(weights[sample] == doctest::Approx(1.0f));
		CHECK(Sum(weights) == doctest::Approx(1.0f));
	}
	const std::vector<std::pair<glm::vec2, std::vector<float>>> across{
	    {{0.6f, 0.6f}, {0.0f, 0.5f, 0.0f, 0.5f, 0.0f}},
	    {{0.4f, 0.4f}, {1.0f / 3.0f, 1.0f / 3.0f, 0.0f, 1.0f / 3.0f, 0.0f}},
	    {{-0.3f, -0.3f}, {0.5f, 0.0f, 0.25f, 0.0f, 0.25f}},
	    {{3.0f, 3.0f}, {0.0f, 0.5f, 0.0f, 0.5f, 0.0f}},
	    {{0.0f, 5.0f}, {0.0f, 1.0f, 0.0f, 0.0f, 0.0f}}};
	for (const auto &[point, expected] : across)
	{
		CAPTURE(point.x);
		CAPTURE(point.y);
		BlendWeights(star, point, weights);
		for (std::size_t sample = 0; sample < expected.size(); ++sample)
			CHECK(weights[sample] == doctest::Approx(expected[sample]).epsilon(1e-5));
	}

	// Across a grid whose squares' corners share circles: inside, the weights give back the point, at
	// most three of them, summing to one, the same every time.
	const BlendSpace squares = ReadBlendSpace(Grid(), "grid.blendspace.yaml");
	std::vector<float> again;
	for (int z = 0; z <= 40; ++z)
		for (int x = 0; x <= 40; ++x)
		{
			const glm::vec2 point{0.05f * static_cast<float>(x), 0.05f * static_cast<float>(z)};
			CAPTURE(point.x);
			CAPTURE(point.y);
			BlendWeights(squares, point, weights);
			BlendWeights(squares, point, again);
			CHECK(weights == again);
			CHECK(Sum(weights) == doctest::Approx(1.0f).epsilon(1e-5));
			CHECK(std::ranges::count_if(weights, [](float weight) { return weight > 0.0f; }) <= 3);
			const glm::vec2 weighed = WeighedPoint(squares, weights);
			CHECK(weighed.x == doctest::Approx(point.x).epsilon(1e-4));
			CHECK(weighed.y == doctest::Approx(point.y).epsilon(1e-4));
		}
}


TEST_CASE(
    "Blend space: a Blender walk and run stay in step on their foot contacts across a speed change, "
    "at the rate that keeps a planted foot from sliding")
{
	const Rig rig = WalkerRig();
	const Clip *pWalk = FindClip(rig.clips, "Walk");
	const Clip *pRun = FindClip(rig.clips, "Run");
	REQUIRE(pWalk != nullptr);
	REQUIRE(pRun != nullptr);

	// The run's stride as Blender's script made it: contacts at frames 2 and 10 of 16, a frame being
	// 1/24 s, at 3.5 m/s ahead (the walk's is the cook suite's); the idle has none.
	const auto contact = [](const Clip &clip, std::string_view name)
	{ return std::ranges::find(clip.events, name, &ClipEvent::name)->time; };
	CHECK(std::abs(contact(*pRun, kLeftFootEvent) - (2.0f / 24.0f)) < 1.0f / 24.0f);
	CHECK(std::abs(contact(*pRun, kRightFootEvent) - (10.0f / 24.0f)) < 1.0f / 24.0f);
	CHECK(glm::length(pRun->velocity) == doctest::Approx(3.5f).epsilon(0.05));
	CHECK(!FindStride(rig, *FindClip(rig.clips, "Idle"), "foot.L", "foot.R").has_value());

	const BlendSpace space = ReadBlendSpace(kWalkRun, "walk-run.blendspace.yaml");
	const SyncGroup group = MakeSyncGroup(rig, space);
	REQUIRE(group.segments == 2);
	CHECK(
	    group.clips[0].markers ==
	    std::vector{contact(*pWalk, kLeftFootEvent), contact(*pWalk, kRightFootEvent)});
	CHECK(
	    group.clips[1].markers ==
	    std::vector{contact(*pRun, kLeftFootEvent), contact(*pRun, kRightFootEvent)});
	BlendInputs blends{[&](std::string_view) { return &space; }, {}};
	AnimationPlayerComponent player;
	player.blendSpace = "animations/walk-run.blendspace.yaml";

	// From a walk to a run over three seconds at 60 frames a second: each clip's contacts, as its own
	// time passes its markers, come in the same frames as the other's.
	constexpr float kFrame = 1.0f / 60.0f;
	const auto crossed = [](const Clip &clip, float from, float to)
	{
		std::vector<std::size_t> events;
		AdvanceClip(clip, from, to >= from ? to - from : to + clip.duration - from, true, events);
		Names names;
		for (const std::size_t event : events)
			if (clip.events[event].name.starts_with("foot."))
				names.push_back(clip.events[event].name);
		return names;
	};
	int contacts = 0;
	for (int frame = 0; frame < 240; ++frame)
	{
		const float speed = 1.2f + (2.3f * std::min(static_cast<float>(frame) / 180.0f, 1.0f));
		blends.velocity = {0.0f, 0.0f, speed};
		const float phase = player.phase;
		PosePlayer(rig, player, kFrame, nullptr, &blends);
		const Names walked =
		    crossed(*pWalk, SyncTime(group, 0, phase), SyncTime(group, 0, player.phase));
		const Names ran = crossed(*pRun, SyncTime(group, 1, phase), SyncTime(group, 1, player.phase));
		CAPTURE(frame);
		CHECK(walked == ran);
		contacts += static_cast<int>(walked.size());
	}
	MESSAGE(std::format("{} contacts of each clip over the sweep", contacts));
	CHECK(contacts >= 8);

	// Held at a speed, a planted foot (its height within a millimetre of its lowest, where both clips
	// have it down, and neither rising nor falling) travels back at the speed asked, as the ground
	// passes under it.
	for (const float speed : {1.2f, 1.8f, 2.35f, 3.0f, 3.5f})
	{
		CAPTURE(speed);
		blends.velocity = {0.0f, 0.0f, speed};
		std::vector<glm::vec3> feet;
		for (int frame = 0; frame < 120; ++frame)
		{
			PosePlayer(rig, player, kFrame, nullptr, &blends);
			feet.push_back(PlaceOf(rig, player.pose, "foot.L"));
		}
		const float lowest = std::ranges::min(feet, {}, [](const glm::vec3 &foot) { return foot.y; }).y;
		float slide = 0.0f;
		int planted = 0;
		for (std::size_t frame = 1; frame < feet.size(); ++frame)
			if (feet[frame].y < lowest + 0.001f && feet[frame - 1].y < lowest + 0.001f)
			{
				const glm::vec3 moved = (feet[frame] - feet[frame - 1]) / kFrame;
				if (std::abs(moved.y) > 0.01f)
					continue;
				slide = std::max(slide, glm::length(moved + blends.velocity));
				++planted;
			}
		MESSAGE(std::format("at {} m/s, {} planted frames, slide {:.1e} m/s", speed, planted, slide));
		CHECK(planted > 10);
		CHECK(slide < 0.02f * speed);
	}

	// The same velocity gives the same pose every run.
	AnimationPlayerComponent first;
	AnimationPlayerComponent second;
	first.blendSpace = player.blendSpace;
	second.blendSpace = player.blendSpace;
	blends.velocity = {0.0f, 0.0f, 2.0f};
	for (int frame = 0; frame < 30; ++frame)
	{
		PosePlayer(rig, first, kFrame, nullptr, &blends);
		PosePlayer(rig, second, kFrame, nullptr, &blends);
	}
	REQUIRE(first.pose.nodes.size() == second.pose.nodes.size());
	for (std::size_t node = 0; node < first.pose.nodes.size(); ++node)
		CHECK(Same(first.pose.nodes[node], second.pose.nodes[node]));
}


TEST_CASE("Blend space: each segment plays at its own rate within a frame, and a whole lap is heard")
{
	// One clip of a second, its segments a quarter of it and the rest, played at its own speed.
	Rig rig;
	rig.nodes.resize(1);
	rig.meshes.push_back({0, 0, {}, {}, {}, {}});
	rig.clips = {
	    {"Walk", 1.0f, {}, {{0.0f, "foot.left"}, {0.25f, "foot.right"}}, {0.0f, 0.0f, 1.0f}},
	    {"Run", 1.0f, {}, {}, {0.0f, 0.0f, 2.0f}}};
	const BlendSpace space{{BlendAxis::Speed}, {{"Walk", {1.0f, 0.0f}}, {"Run", {2.0f, 0.0f}}}, {}, {}};
	const BlendInputs blends{[&](std::string_view) { return &space; }, {0.0f, 0.0f, 1.0f}};
	const SyncGroup group = MakeSyncGroup(rig, space);

	// From a phase, so many frames of so long at a playback speed: the clip's time, and what it heard.
	const auto play = [&](float phase, int frames, float frameTime, float speed)
	{
		AnimationPlayerComponent player;
		player.blendSpace = "walk";
		player.phase = phase;
		player.playbackSpeed = speed;
		Names events;
		for (int frame = 0; frame < frames; ++frame)
			PosePlayer(rig, player, frameTime, &events, &blends);
		return std::pair{SyncTime(group, 0, player.phase), events};
	};
	const Names right{"foot.right"};

	// From 0.2 s, a tenth of a second on and back again, in one frame and in ten.
	for (const auto &[frames, frameTime] : {std::pair{1, 0.1f}, std::pair{10, 0.01f}})
	{
		CAPTURE(frames);
		const auto on = play(0.8f, frames, frameTime, 1.0f);
		CHECK(on.first == doctest::Approx(0.3f));
		CHECK(on.second == right);
		const auto back = play(1.0f + (0.05f / 0.75f), frames, frameTime, -1.0f);
		CHECK(back.first == doctest::Approx(0.2f));
		CHECK(back.second == right);
	}

	// Back through the lap's start, and many laps in a frame, each event once.
	CHECK(play(0.2f, 1, 0.1f, -1.0f).first == doctest::Approx(0.95f));
	const auto laps = play(0.8f, 1, 0.1f, 103.0f);
	CHECK(laps.first == doctest::Approx(0.5f).epsilon(1e-3));
	CHECK(laps.second == Names{"foot.right", "foot.left"});

	// Exactly one lap, which ends at the phase it began at, either way.
	for (const float speed : {16.0f, -16.0f})
	{
		CAPTURE(speed);
		const auto whole = play(0.0f, 1, 0.0625f, speed);
		CHECK(whole.first == 0.0f);
		CHECK(whole.second == Names{"foot.left", "foot.right"});
	}
}


TEST_CASE(
    "Blend space: a contact a frame ends at is heard once, at any marker and frame length, either way")
{
	Rig rig;
	rig.nodes.resize(1);
	rig.meshes.push_back({0, 0, {}, {}, {}, {}});
	rig.clips = {{"Walk", 1.0f, {}, {}, {0.0f, 0.0f, 1.0f}}, {"Run", 1.0f, {}, {}, {0.0f, 0.0f, 2.0f}}};
	const BlendSpace space{{BlendAxis::Speed}, {{"Walk", {1.0f, 0.0f}}, {"Run", {2.0f, 0.0f}}}, {}, {}};
	const BlendInputs blends{[&](std::string_view) { return &space; }, {0.0f, 0.0f, 1.0f}};
	AnimationPlayerComponent player;
	player.blendSpace = "walk";

	// Two frames of a sixteenth over the left foot's landing, the first ending on it.
	rig.clips[0].events = {{0.1f, "foot.left"}, {0.1f, "hold:a"}, {0.6f, "foot.right"}};
	player.phase = 1.875f;
	Names events;
	PosePlayer(rig, player, 0.0625f, &events, &blends);
	CHECK(player.phase == 0.0f);
	CHECK(events.empty());
	PosePlayer(rig, player, 0.0625f, &events, &blends);
	CHECK(events == Names{"foot.left", "hold:a"});

	// Many laps, frames ending on and beside the landings: left and right in turn, none twice.
	int wrong = 0;
	std::size_t heard = 0;
	for (int first = 0; first < 50; ++first)
		for (const float apart : {0.25f, 0.4f, 0.5f})
			for (const float frameTime : {0.0625f, 0.1f, 0.05f, 1.0f / 60.0f, 0.3f})
				for (const float speed : {1.0f, -1.0f})
				{
					const float left = static_cast<float>(first) * 0.01f;
					rig.clips[0].events = {{left, "foot.left"}, {left + apart, "foot.right"}};
					player.phase = 0.5f;
					player.playbackSpeed = speed;
					events.clear();
					for (float played = 0.0f; played < 8.0f; played += frameTime)
						PosePlayer(rig, player, frameTime, &events, &blends);
					wrong += std::ranges::adjacent_find(events) != events.end() ? 1 : 0;
					wrong += events.size() < 15 || events.size() > 17 ? 1 : 0;
					heard += events.size();
				}
	MESSAGE(std::format("{} contacts heard", heard));
	CHECK(wrong == 0);
}


TEST_CASE("Blend space: a one-key idle keeps its pose in a blend, and a lighter walk moves the phase")
{
	Rig rig;
	rig.nodes.resize(1);
	rig.meshes.push_back({0, 0, {}, {}, {}, {}});
	rig.clips = {
	    {"Idle", 0.0f, {Hold(0, TrackPath::Translation, {2.0f, 0.0f, 0.0f, 0.0f})}, {}, {}},
	    {"Walk",
	     1.0f,
	     {Hold(0, TrackPath::Translation, {0.0f, 0.0f, 0.0f, 0.0f})},
	     {{0.0f, "foot.left"}, {0.5f, "foot.right"}},
	     {0.0f, 0.0f, 1.0f}}};
	const BlendSpace space{
	    {BlendAxis::Speed}, {{"Idle", {0.0f, 0.0f}}, {"Walk", {1.0f, 0.0f}}}, {}, {}};
	BlendInputs blends{[&](std::string_view) { return &space; }, {}};
	AnimationPlayerComponent player;
	player.blendSpace = "idle-walk";

	// Standing: the idle alone, as authored, and the phase held.
	PosePlayer(rig, player, 0.1f, nullptr, &blends);
	CHECK(player.pose.nodes[0].translation.x == doctest::Approx(2.0f));
	CHECK(player.pose.nodeCover[0] == 1.0f);
	CHECK(player.phase == 0.0f);

	// At a quarter of the walk's speed the idle still weighs most: its pose is in the blend, and the
	// walk's travel moves the phase.
	blends.velocity = {0.0f, 0.0f, 0.25f};
	PosePlayer(rig, player, 0.1f, nullptr, &blends);
	CHECK(player.pose.nodes[0].translation.x == doctest::Approx(1.5f));
	CHECK(player.phase > 0.0f);
}


TEST_CASE("Blend space: a landing on both feet at once fires both contacts, and nothing else early")
{
	Rig rig;
	rig.nodes.resize(1);
	rig.meshes.push_back({0, 0, {}, {}, {}, {}});
	rig.clips = {
	    {"Hop",
	     1.0f,
	     {},
	     {{0.25f, "foot.left"}, {0.25f, "foot.right"}, {0.5f, "middle"}},
	     {0.0f, 0.0f, 1.0f}},
	    {"Run", 1.0f, {}, {}, {0.0f, 0.0f, 2.0f}}};
	const BlendSpace space{{BlendAxis::Speed}, {{"Hop", {1.0f, 0.0f}}, {"Run", {2.0f, 0.0f}}}, {}, {}};
	const BlendInputs blends{[&](std::string_view) { return &space; }, {0.0f, 0.0f, 1.0f}};
	const SyncGroup group = MakeSyncGroup(rig, space);
	AnimationPlayerComponent player;
	player.blendSpace = "hop";

	// A lap at the hop's own speed, a tenth of a second a frame: the clip's time and its events.
	std::vector<std::pair<float, Names>> frames;
	for (int frame = 0; frame < 10; ++frame)
	{
		Names events;
		PosePlayer(rig, player, 0.1f, &events, &blends);
		frames.emplace_back(SyncTime(group, 0, player.phase), events);
	}
	CHECK(frames[2].first == doctest::Approx(0.3f));
	CHECK(frames[2].second == Names{"foot.left", "foot.right"});
	CHECK(frames[5].second == Names{"middle"});
	Names all;
	for (const auto &[time, events] : frames)
		all.insert(all.end(), events.begin(), events.end());
	CHECK(all == Names{"foot.left", "foot.right", "middle"});
}


TEST_CASE(
    "Blend space: events come from the heaviest clip, once each, through a loop's wrap and a change of "
    "lead mid-step, and none from a clip of no weight")
{
	const Rig rig = WalkerRig();
	const BlendSpace space = ReadBlendSpace(kWalkRun, "walk-run.blendspace.yaml");
	BlendInputs blends{[&](std::string_view) { return &space; }, {0.0f, 0.0f, 1.2f}};
	AnimationPlayerComponent player;
	player.blendSpace = "animations/walk-run.blendspace.yaml";
	constexpr float kFrame = 1.0f / 60.0f;
	Names fired;
	const auto play = [&](int frames)
	{
		for (int frame = 0; frame < frames; ++frame)
		{
			std::vector<std::string> events;
			PosePlayer(rig, player, kFrame, &events, &blends);
			fired.insert(fired.end(), events.begin(), events.end());
		}
	};

	// The walk alone, a lap and a third from its left foot's contact: its events in order, through
	// the wrap, the run's push, at no weight, never.
	play(80);
	CHECK(
	    fired == Names{
	                 "foot.left", "hold:body.stride", "foot.right", "release:body.stride", "cycle",
	                 "foot.left", "hold:body.stride"});

	// Part-way through the step from the left foot, the run takes the lead and keeps it: the next
	// contact is the right foot's, once, then the run's events alone, each once a lap.
	REQUIRE(player.phase > 0.2f);
	REQUIRE(player.phase < 0.8f);
	fired.clear();
	blends.velocity = {0.0f, 0.0f, 3.0f};
	play(120);
	REQUIRE(fired.size() >= 6);
	for (std::size_t event = 0; event < fired.size(); ++event)
		CHECK(fired[event] == (Names{"foot.right", "foot.left", "push"}[event % 3]));

	// Back to the walk mid-step: the walk's events from the phase delivered to, a contact never twice
	// in a row.
	fired.clear();
	blends.velocity = {0.0f, 0.0f, 1.5f};
	play(120);
	std::string last;
	for (const std::string &event : fired)
	{
		CHECK(event != "push");
		if (event.starts_with("foot."))
		{
			CHECK(event != last);
			last = event;
		}
	}
	CHECK(std::ranges::count(fired, "cycle") >= 1);
}
