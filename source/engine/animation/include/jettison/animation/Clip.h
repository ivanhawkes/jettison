#pragma once

#include <glm/glm.hpp>

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace Jettison::Animation
{
enum class TrackPath
{
	Translation,
	Rotation,
	Scale,

	// One morph target's weight of the node's mesh (Track::shape).
	Weight
};

enum class Interpolation
{
	Linear,
	Step,
	CubicSpline
};

// Keyframes for one property of one node. Rotations are stored x, y, z, w; translations and
// scales use the first three components. A cubic-spline track holds three values per key, in-tangent,
// value and out-tangent, as glTF lays them out. The node is an index into a rig's nodes for a
// glTF clip, and into its file's node names for a clip file's (ClipFile.h). A weight track's value is
// in x: glTF's weights channel becomes a track for each of the mesh's targets, so it is sampled as any
// other track is.
struct Track
{
	std::size_t nodeIndex{};
	TrackPath path{TrackPath::Translation};
	Interpolation interpolation{Interpolation::Linear};

	// The morph target a weight track moves, by its place in the node's mesh's.
	std::size_t shape{};
	std::vector<float> times;
	std::vector<glm::vec4> values;
};

// A moment in a clip that presentation hears of as playback crosses it (AdvanceClip): a clamp
// closing, for a sound. The name is the game's to give meaning to, but for a glTF clip's that starts
// with kHoldTagEvent or kReleaseTagEvent.
struct ClipEvent
{
	float time{};
	std::string name;
};

// A glTF clip's event named hold:<tag> holds the tag on the entity whose model plays it, and one named
// release:<tag> lets one hold on it go (docs/animation.md, "Clip events").
inline constexpr std::string_view kHoldTagEvent = "hold:";

inline constexpr std::string_view kReleaseTagEvent = "release:";

// Tracks, and the events in time order. The duration is the last key's or event's time. A glTF
// clip's velocity is how fast and which way its character travels over the ground, in metres a second
// on the model's axes, as the cook found it or the clip's extras set it (docs/characters.md, "Sync
// markers and clip speed"); zero for none.
struct Clip
{
	std::string name;
	float duration{};
	std::vector<Track> tracks;
	std::vector<ClipEvent> events;
	glm::vec3 velocity{0.0f};

	// A glTF clip's fields of view: each a track of a camera's node, its vertical angle in radians in
	// x, as a weight's is. Apart from the tracks, since no pose has one (Rig::SampleCamera).
	std::vector<Track> zooms{};
};

// The track's value at time seconds: held before its first key and after its last, rotations
// slerped by the shorter way and normalised.
glm::vec4 Sample(const Track &track, float time);

// The clip of that name among the clips, or null.
const Clip *FindClip(const std::vector<Clip> &clips, std::string_view name);
} // namespace Jettison::Animation
