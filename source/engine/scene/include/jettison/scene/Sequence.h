#pragma once

#include <glm/glm.hpp>

#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include <jettison/math/Easing.h>
#include <jettison/scene/CameraRigs.h>

namespace Jettison::Resource
{
class ResourceManager;
}

namespace Jettison::Scene
{
// A cinematic (docs/animation.md, "Sequences"): shots of a camera on rails, cut or blended one
// into the next, over the game's own camera and back to it, with a fade, letterbox bars and events
// on the same timeline. It is presentation alone: nothing in it touches the simulation, and the
// game's camera rigs run under it the whole time, so it hands the camera back to wherever they have
// it by then. A shot's rail and what it looks at are in the frames of roles, names the game binds to
// the scene's entities as it plays the sequence (SequencePlayerComponent): a rail round a berth rides
// the platform as it orbits, in double precision. A file at cinematics/<name>.sequence.yaml:
//
//   version: 1
//   letterbox: 0.1            # each bar's share of the frame's height, eased in and out with it
//   grade:                    # the sequence's own colour grade (render/ColourGrade.h), blended in
//     lut: grades/x.cube      # over the scene's by the weight, as the camera is; none for the
//     strength: 1             # scene's alone; the strength is from 0 to 1, 1 if left out
//   blendOut: 1.5             # seconds over the end of the last shot back to the game's camera
//   fadeColor: [0, 0, 0]
//   fade:                     # the fade's amount, keyed by time and linear between, held past
//     - {time: 3.6, amount: 0}
//     - {time: 4.0, amount: 1}
//   shots:
//     - duration: 4           # seconds
//       blend: 1.5            # seconds over its start from what was shown before it: the game's
//                             # camera, or the shot before held at its end; 0 cuts
//       frame: berth          # the role whose frame the rail is in; none for the system's
//       rail: [[30, 8, -20], [10, 5, -35]]   # metres, flown through at an even speed
//       easing: inOutCubic    # how the shot's time is spent along the rail (Math::Easing)
//       look: vehicle         # the role looked at, at lookAt in its frame; none for lookAt in the
//       lookAt: [0, 1, 0]     # shot's frame
//       around: vehicle       # the role the blend in swings round, the camera's distance from its
//                             # origin going from one end's to the other's; none for a line
//       fov: [40, 30]         # degrees, from the shot's start to its end; none for the camera's own
//       roll: [0, -15]        # degrees the camera is turned anticlockwise about its view, as it
//                             # sees it, from the shot's start to its end; none for 0
//       aperture: 2.8         # the lens's f-number, for a depth of field; none for everything sharp
//       focus: [12, 4]        # metres the lens is focused at, from the shot's start to its end;
//                             # none for the distance to what it looks at
//   events:                   # names for the game, heard as the timeline crosses them
//     - {time: 2.5, name: dock.closing}
//   tags:                     # a tag the role's entity holds from start until end, seconds
//     - {role: pilot, tag: face.mood.angry, start: 1, end: 3}
//
// The camera's up is its frame's +Y, before its roll. A sequence lasts as long as its shots.
inline constexpr std::uint32_t kSequenceVersion = 1;
inline constexpr std::size_t kNoRole = std::numeric_limits<std::size_t>::max();

// Samples of a rail's spline a span, which its even speed is measured over.
inline constexpr std::size_t kRailSamples = 32;

// The lenses a depth of field is drawn for, a real camera's on the full-frame sensor it assumes
// (docs/rendering-effects.md, "Depth of field"). The loader refuses a shot's f-number or focus outside
// them, and the renderer draws no depth of field for a frame whose lens is outside them
// (Render::Post::LensSupported), since its field of view and a focus on what is looked at are known
// only then.
// The fastest f-number: Zeiss's Planar 50 mm f/0.7, the fastest lens a film was shot through.
inline constexpr float kLeastFNumber = 0.7f;
// The slowest: f/64, the smallest stop of a large-format camera's lens.
inline constexpr float kMostFNumber = 64.0f;
// The shortest focal length in metres: 9 mm, the widest rectilinear lens made for full frame.
inline constexpr float kShortestFocalLength = 0.009f;
// The longest: 1200 mm, Canon's EF 1200 mm, the longest lens sold for a full-frame camera.
inline constexpr float kLongestFocalLength = 1.2f;
// The nearest focus, in focal lengths: two, a macro lens's at life size, the nearest a camera's lens
// focuses.
inline constexpr float kNearestFocusFocalLengths = 2.0f;
// The nearest focus of any of them, in metres, the shortest lens's.
inline constexpr float kNearestFocus = kNearestFocusFocalLengths * kShortestFocalLength;
// The farthest focus in metres, a million kilometres: past it, the circle at infinity is under a
// thousandth of a pixel for any of these lenses on 4320 lines, focused at infinity to the eye. A
// shot's own focus past it is refused; a focus on what it looks at, further, is drawn as this one.
inline constexpr float kFarthestFocus = 1.0e9f;

struct SequenceShot
{
	double duration{0.0};
	double blend{0.0};

	// Indices into Sequence::roles, or kNoRole.
	std::size_t frame{kNoRole};
	std::size_t look{kNoRole};
	std::size_t around{kNoRole};

	// The rail's points, and the length along it at each of its samples, kRailSamples a span and the
	// last point's: a rail of one point holds the camera there.
	std::vector<glm::dvec3> rail;
	std::vector<double> lengths;
	Math::Easing easing{Math::Easing::InOutCubic};
	glm::dvec3 lookAt{0.0};

	// Degrees at the start and the end; 0 for the camera's own.
	float fovFrom{0.0f};
	float fovTo{0.0f};

	// Degrees at the start and the end, anticlockwise about the view as the camera sees it.
	float rollFrom{0.0f};
	float rollTo{0.0f};

	// The depth of field's f-number, 0 for none, and its focus in metres at the start and the end, 0
	// for the distance to the point looked at.
	float fNumber{0.0f};
	float focusFrom{0.0f};
	float focusTo{0.0f};

	// Hair at its best while the shot is seen (Render::IRenderer::SetCinematicHair), for a close-up.
	bool cinematicHair{false};
};

struct SequenceFadeKey
{
	double time{0.0};
	float amount{0.0f};
};

// A tag track (docs/characters.md, "Tag-based control"): the tag a role's entity holds while the
// sequence's time is from start until end (Animation::AnimationTagsComponent).
struct SequenceTag
{
	std::size_t role{kNoRole};
	std::string tag;
	double start{0.0};
	double end{0.0};
};

// A name for the game, heard as playback reaches its time, in seconds.
struct SequenceEvent
{
	double time{0.0};
	std::string name;
};

struct Sequence
{
	// Every role the shots and the tag tracks name, in the order first named.
	std::vector<std::string> roles;
	std::vector<SequenceShot> shots;
	double duration{0.0};
	double blendOut{0.0};
	float letterbox{0.0f};

	// The table of the sequence's own colour grade, a path, empty for none, and its strength.
	std::string gradeLut;
	float gradeStrength{1.0f};
	glm::vec3 fadeColor{0.0f};
	std::vector<SequenceFadeKey> fade;

	// The events in time order, crossed as playback reaches them (SequenceSystem).
	std::vector<SequenceEvent> events;
	std::vector<SequenceTag> tags;
};

// The file's sequence, checked: at least one shot, each of a duration above zero and a blend no
// longer than it, a rail of at least one point and no two in a row the same, a field of view from 0
// to 180 degrees, a roll of one or two angles from -180 to 180 degrees, an aperture of an f-number
// from kLeastFNumber to kMostFNumber and a focus of one or two distances from kNearestFocus to
// kFarthestFocus with it; the blend out no longer than
// the sequence, the bars under half the frame, a grade naming a table and a strength from 0 to 1, the
// fade's times rising within the sequence and its
// amounts from 0 to 1, each event named and in the sequence, each tag track's tag a tag on a role and
// its span within the sequence. Throws Serialise::FormatError naming the file.
Sequence ReadSequence(std::string_view text, std::string_view name);

// Where the sequence has the camera, and what it shows over it, at a time: the game's camera blended
// in over the first shot's blend and out over the blend out, by weight; each shot from the one before
// over its own blend; the bars and the sequence's colour grade by the same weight, and a shot's depth
// of field by the share of it that is that shot's. A blend moves the camera along a line, or on an arc
// round the role a shot's blend swings round, and the point it looks at along a line, so a shot's
// subject stays in view: the game camera's point is along its view, as far as the shot's subject is
// from the shot's camera.
struct SequenceView
{
	CameraPose pose;

	// The game camera's where no shot sets one.
	float verticalFovDegrees{0.0f};

	// How much of the camera is the sequence's, from 0 (the game's) to 1.
	float weight{0.0f};
	float fade{0.0f};
	float letterbox{0.0f};

	// The depth of field: the focus in metres and the f-number of the shot's lens, mixed between two
	// shots with one, and how much of it is shown, from 0 (the game's camera, or a shot with none) to
	// 1, blended as the camera is.
	float focus{0.0f};
	float fNumber{0.0f};
	float depthOfField{0.0f};

	// Whether hair is at its best: for a shot that asks, and all of a blend to or from it.
	bool cinematicHair{false};
};

// The roles' frames are their entities' world transforms, by index into Sequence::roles; their scale
// is taken off. The game's camera is the pose its rigs left this frame, and its field of view.
SequenceView SampleSequence(
    const Sequence &sequence, double time, std::span<const glm::dmat4> roles, const CameraPose &game,
    float gameFovDegrees);

// Registers the loader of Scene::Sequence, from its virtual path, with the resource manager: the
// reflection tables are filled here, on the main thread, and the file is then read and parsed on the
// I/O worker (Resource::ResourceManager::RegisterTextLoader). Once per manager.
void RegisterSequenceLoader(Resource::ResourceManager &resources);
} // namespace Jettison::Scene
