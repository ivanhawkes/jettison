#pragma once

#include <glm/glm.hpp>

#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include <jettison/math/Easing.h>
#include <jettison/math/Flicker.h>
#include <jettison/scene/CameraRigs.h>

namespace Jettison::Animation
{
struct Rig;
}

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
//   blendOutAround: vehicle   # the role that blend swings round, as a shot's around; none for a line
//   loop: back                # back and there again for as long as it is let, or round, from the start
//                             # again; once if left out (SequenceLoop)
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
//       dollyZoom: 6          # in place of fov: the metres of height the frame takes in at what the
//                             # shot looks at, held as the camera nears or leaves it
//       framing: [0.33, 0.4]  # where in the frame what it looks at is held, as shares of the width
//                             # from the left and the height from the top; none for the centre
//       roll: [0, -15]        # degrees the camera is turned anticlockwise about its view, as it
//                             # sees it, from the shot's start to its end; none for 0
//       aperture: 2.8         # the lens's f-number, for a depth of field; none for everything sharp
//       focus: [12, 4]        # metres the lens is focused at, from the shot's start to its end;
//                             # none for the distance to what it looks at
//       shutter: 0.5          # how long the shutter is open, as a share of the frame, up to 1: what
//                             # moves is blurred by that much of its way; none for the player's own
//       flares: 0.6           # how strongly bright lights flare in the lens, up to 1; none for the
//                             # camera's own (CameraComponent::flares)
//       exposure: 9           # the exposure value the shot holds (Scene::ExposureComponent); none for
//                             # the scene's own, which a cut starts settled on the shot; or eye, to
//                             have # it come from the shot before's as an eye adapts

//       handheld: {strength: 1, speed: 1, seed: 7}  # held in the hand: a little drift and sway, the
//                             # same for a seed in every run; handheld: 1 for the strength alone
//     - duration: 6
//       follow: vehicle       # the role whose place the rail is carried with, and not its rotation:
//       lag: 0.4              # the axes are the frame's still; the seconds it trails by, none for 0
//       rail:                 # keys: when the camera is at each point; the same twice waits there
//         - {time: 0, at: [8, 2, 0]}
//         - {time: 2, at: [4, 2, 6], easing: outQuad}  # how the time from the key before is spent;
//         - {time: 3, at: [4, 2, 6]}                   # none for the shot's own easing
//       lookAt:               # keys: each a point in its role's frame, look's if it names none
//         - {time: 1, role: vehicle, at: [0, 1, 0]}
//         - {time: 4, role: berth}
//       fov: [{time: 0, value: 40}, {time: 1, value: 25}]  # as roll, pan and tilt
//       aperture: 2
//       focus:                # keys or not, each metres, or the role it is on
//         - {time: 1, role: vehicle}
//         - {time: 4, role: berth}
//     - duration: 3
//       rail: [0, 1.7, 0]
//       pan: [0, 90]          # in place of a point to look at: degrees turned to the left of its
//       tilt: [0, -10]        # frame's -Z and up from it, from the shot's start to its end
//     - duration: 5
//       camera: cinematics/drawn.glb  # in place of all of the above but frame, follow, aperture,
//                             # focus and handheld: a glTF's one camera, moved by its one clip
//   events:                   # names for the game, heard as the timeline crosses them
//     - {time: 2.5, name: dock.closing}
//     - {time: 3, name: lamp.on, role: lamp-1}  # from the role's entity, so its sound is placed there
//   lights:                   # what lamps do, over what the scene says of them (SequenceLight)
//     - roles: [lamp-1, lamp-2]
//       delay: 0.5            # seconds each is behind the one before
//       brightness:           # keys, from the sequence's start: shares of each lamp's own light
//         - {time: 0, value: 0}
//         - {time: 3, value: 1, easing: step}  # at once, as a tube; a filament warms over a tenth of
//       hold: true            # a second: {time: 3, value: 0}, {time: 3.12, value: 1, easing: outQuad}
//       color: [[1, 0.8, 0.6]]  # as brightness; none for the lamp's own
//       flicker: {kind: tube, start: 5, strikes: 6, seed: 2}  # over the brightness (Math::Flicker)
//   tags:                     # a tag the role's entity holds from start until end, seconds
//     - {role: pilot, tag: face.mood.angry, start: 1, end: 3}
//
// The camera's up is its frame's +Y, before its roll. A sequence lasts as long as its shots. Each of
// rail, lookAt, fov, roll, focus, pan and tilt takes keys, whose times are from the shot's start; from
// one value to another over the shot, by its easing, is the short way of writing two.
inline constexpr std::uint32_t kSequenceVersion = 1;
inline constexpr std::size_t kNoRole = std::numeric_limits<std::size_t>::max();

// How far ahead of itself, in seconds, a sequence says where its camera will be, and how often on the
// way there: twice what 50,000 things take to come in (docs/terrain.md, "Clusters"), and closer than
// shots are cut. shortcut: a shot shorter than the step may be missed, and its ground is then placed at
// once; look at each shot's start once a sequence cuts so fast between places a kilometre apart.
inline constexpr double kSequenceAhead = 10.0;
inline constexpr double kSequenceAheadStep = 0.5;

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

// A value a track has at a time in seconds, and how the time to it from the key before is spent.
template <typename Value> struct SequenceKey
{
	double time{0.0};
	Value value{};
	Math::Easing easing{Math::Easing::InOutCubic};
};

// Keys in time order, held before the first and past the last: the one kind of track a sequence has.
// Empty is none.
template <typename Value> using SequenceTrack = std::vector<SequenceKey<Value>>;

// A point in a role's frame, by its index into Sequence::roles, or in the shot's for kNoRole.
struct SequencePoint
{
	std::size_t role{kNoRole};
	glm::dvec3 at{0.0};
};

// What a lens is focused at: a distance in metres, or, at 0, a point.
struct SequenceFocus
{
	float distance{0.0f};
	SequencePoint point;
};

// A camera held in the hand: how far it drifts and sways, 0 for not at all, and how fast, 1 for a
// steady hand's, and the seed they come of.
struct SequenceHandheld
{
	float strength{0.0f};
	float speed{1.0f};
	std::uint64_t seed{0};
};

// What a sequence does at its end.
enum class SequenceLoop : std::uint8_t
{
	Once,

	// From its start again.
	Round,

	// Back the way it came to its start, and there again.
	Back,
};

struct SequenceShot
{
	double duration{0.0};
	double blend{0.0};

	// Indices into Sequence::roles, or kNoRole.
	std::size_t frame{kNoRole};
	std::size_t follow{kNoRole};
	std::size_t around{kNoRole};

	// The seconds the rail trails the role it follows by.
	double lag{0.0};

	// The rail's points, and the length along it at each of its samples, kRailSamples a span and the
	// last point's: a rail of one point holds the camera there.
	std::vector<glm::dvec3> rail;
	std::vector<double> lengths;

	// How far along the rail the camera is, as a share of its length.
	SequenceTrack<float> travel;

	// What it looks at, passed through as the rail's points are; none for a camera turned by its pan
	// and its tilt, or a glTF's.
	SequenceTrack<SequencePoint> aim;

	// Degrees, to the left and up from the frame's -Z.
	SequenceTrack<float> pan;
	SequenceTrack<float> tilt;

	// Degrees; none for the camera's own.
	SequenceTrack<float> fov;

	// The height in metres the frame takes in at what the shot looks at, in place of a field of view;
	// 0 for none.
	float dollyZoom{0.0f};

	// Where in the frame what it looks at is, as shares from its left and its top.
	std::optional<glm::vec2> framing;

	// Degrees, anticlockwise about the view as the camera sees it.
	SequenceTrack<float> roll;

	// The depth of field's f-number, 0 for none, and its focus, none for the point looked at.
	float fNumber{0.0f};
	SequenceTrack<SequenceFocus> focus;

	// The share of the frame the shutter is open for, and how strongly the lens flares, 0 for none.
	float shutter{0.0f};
	float flares{0.0f};
	SequenceHandheld handheld;

	// The virtual path of the glTF whose camera and clip move the shot's; empty for none.
	std::string camera;

	// Hair at its best while the shot is seen (Render::IRenderer::SetCinematicHair), for a close-up.
	bool cinematicHair{false};

	// The exposure value held while the shot is seen, none for the scene's.
	std::optional<float> exposure;

	// Whether a cut to it leaves the scene's exposure where the shot before had it, to adapt from there
	// as an eye does (docs/rendering.md, "Exposure").
	bool eyeAdapts{false};
};

// A tag track (docs/characters.md, "Tag-based control"): the tag a role's entity holds while the
// sequence's time is from start until end (Cues::HoldTag).
struct SequenceTag
{
	std::size_t role{kNoRole};
	std::string tag;
	double start{0.0};
	double end{0.0};
};

// A name for the game, heard as playback reaches its time, in seconds, and the role it comes from,
// if it does.
struct SequenceEvent
{
	double time{0.0};
	std::string name;
	std::size_t role{kNoRole};
};

// A light track (docs/animation.md, "Lights"): what the roles' lights do while the sequence plays, and
// each a delay after the one before.
struct SequenceLight
{
	std::vector<std::size_t> roles;
	double delay{0.0};

	// A share of the light's own, from 0 and past 1; none for all of it.
	SequenceTrack<float> brightness;

	// None for the light's own.
	SequenceTrack<glm::vec3> color;

	// Over the brightness, each role's by a seed of its own; its start is the sequence's time.
	std::optional<Math::Flicker> flicker;

	// Whether the lights stay at the last keys once the sequence is over or stopped, with no flicker.
	bool hold{false};
};

struct Sequence
{
	// Every role the shots and the tag tracks name, in the order first named.
	std::vector<std::string> roles;
	std::vector<SequenceShot> shots;
	double duration{0.0};
	double blendOut{0.0};

	// An index into roles, or kNoRole.
	std::size_t blendOutAround{kNoRole};
	SequenceLoop loop{SequenceLoop::Once};
	float letterbox{0.0f};

	// The table of the sequence's own colour grade, a path, empty for none, and its strength.
	std::string gradeLut;
	float gradeStrength{1.0f};
	glm::vec3 fadeColor{0.0f};
	SequenceTrack<float> fade;

	// The events in time order, crossed as playback reaches them (SequenceSystem).
	std::vector<SequenceEvent> events;
	std::vector<SequenceTag> tags;
	std::vector<SequenceLight> lights;
};

// The file's sequence, checked: at least one shot, each of a duration above zero and a blend no
// longer than it, a rail of at least one point and no two in a row the same but in keys, a field of
// view from 0 to 180 degrees, a roll of angles from -180 to 180 degrees, an aperture of an f-number
// from kLeastFNumber to kMostFNumber and a focus of distances from kNearestFocus to kFarthestFocus or
// of roles with it; each of those one or two values, or keys whose times rise within the shot; no two
// ways of aiming, zooming or moving one shot; an exposure value from kLeastExposureValue to
// kMostExposureValue; the blend out no longer than the sequence, the bars under half the frame, a grade
// naming a table and a strength from 0 to 1, the fade's times rising within the sequence and its
// amounts from 0 to 1, each event named and in the sequence, each tag track's tag a tag on a role and
// its span within the sequence, each light track on roles no other lights, its keys rising within the
// sequence and nothing of it below 0. Throws Serialise::FormatError naming the file.
Sequence ReadSequence(std::string_view text, std::string_view name);

// Where the sequence has the camera, and what it shows over it, at a time: the game's camera blended
// in over the first shot's blend and out over the blend out, by weight; each shot from the one before
// over its own blend; the bars and the sequence's colour grade by the same weight, and a shot's depth
// of field and its exposure by the share of it that is that shot's. A blend moves the camera along a
// line, or on an arc round the role it names, and the point it looks at along a
// line, so a shot's subject stays in view: the game camera's point is along its view, as far as the
// shot's subject is from the shot's camera.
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

	// The shutter's share of the frame and the lens's flares, blended as the camera is.
	float shutter{0.0f};
	float flares{0.0f};

	// Which of the sequence's shots it is of, or is blended to.
	std::size_t shot{0};

	// Whether hair is at its best: for a shot that asks, and all of a blend to or from it.
	bool cinematicHair{false};

	// The exposure value held over the scene's, mixed between two shots with one, and how much of it is
	// shown, as the depth of field is.
	float exposure{0.0f};
	float exposureHeld{0.0f};

	// SequenceShot::eyeAdapts, of the shot it is of.
	bool eyeAdapts{false};
};

// How far a shot's rail trails the role it follows, in the axes of the shot's frame, and where the
// role was in that frame when it was last advanced.
struct SequenceLag
{
	glm::dvec3 offset{0.0};
	glm::dvec3 place{0.0};
	bool started{false};
};

// Each shot's lag advanced by the seconds since the last, from none: the role taken to have moved in a
// straight line between, for which the trail is exact, so it is the same at any frame rate. A shot not
// shown yet has its lag too, so one cut to is already trailing.
void AdvanceLags(
    const Sequence &sequence, std::span<const glm::dmat4> roles, double deltaTime,
    std::vector<SequenceLag> &lags);

// What the first shot's blend in is from.
enum class SequenceEntry : std::uint8_t
{
	Game,

	// The last shot's end: played round again.
	LastShot,

	// Nothing, the shot alone: played back to its start and there again.
	None,
};

// What a sample needs beside the file, the roles and the game's camera: the frame's shape, which a
// shot's framing is by, and what its player keeps.
struct SequencePlay
{
	// The frame's width over its height.
	double aspect{16.0 / 9.0};
	SequenceEntry entry{SequenceEntry::Game};

	// Whether the sequence is over at its end, which alone it blends out to.
	bool ends{true};

	// By shot; none for no lag.
	std::span<const SequenceLag> lags{};

	// By shot, null for one with no glTF's camera: each a rig of at least one camera. None for a
	// sequence that has no such shot.
	std::span<const Animation::Rig *const> cameras{};
};

// The roles' frames are their entities' world transforms, by index into Sequence::roles; their scale
// is taken off. The game's camera is the pose its rigs left this frame, and its field of view.
SequenceView SampleSequence(
    const Sequence &sequence, double time, std::span<const glm::dmat4> roles, const CameraPose &game,
    float gameFovDegrees, const SequencePlay &play = {});

// What a light track has its light of an index at, a time into the sequence; and what it holds it at
// once the sequence is over.
struct SequenceLightLevel
{
	float brightness{1.0f};
	std::optional<glm::vec3> color;
};

SequenceLightLevel LightLevelAt(const SequenceLight &light, std::size_t index, double time);

SequenceLightLevel HeldLevel(const SequenceLight &light);

// The arcs of its flicker after one time into the sequence and up to another.
std::vector<Math::FlickerArc> LightArcsBetween(
    const SequenceLight &light, std::size_t index, double after, double until);

// The fade's amount at a time.
float FadeAt(const Sequence &sequence, double time);

// Registers the loader of Scene::Sequence, from its virtual path, with the resource manager: the
// reflection tables are filled here, on the main thread, and the file is then read and parsed on the
// I/O worker (Resource::ResourceManager::RegisterTextLoader). Once per manager.
void RegisterSequenceLoader(Resource::ResourceManager &resources);
} // namespace Jettison::Scene
