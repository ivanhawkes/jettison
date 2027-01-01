#pragma once

#include <glm/glm.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>

#include <jettison/render/Camera.h>

namespace Jettison::Render
{
// Temporal anti-aliasing (docs/rendering-effects.md, "Temporal anti-aliasing"): what the renderer gives
// its passes of the last frame, and when there is none to give.

// Where in its pixels the frame of an index is drawn, in pixels off their middles, within a half either
// way: the Halton sequence of 2 and 3, eight places over which any few in a row are spread evenly, and
// then the same again. By the frame's index alone, so a run draws what the last one did.
glm::vec2 TemporalJitter(std::uint32_t index);

// The same for one of many whose mean is shown, which are spread evenly however many they are: with no
// eight places to come back to.
glm::vec2 SampleJitter(std::uint32_t index);

// A projection that draws everything that far off, in pixels of the viewport.
glm::mat4 Jittered(glm::mat4 projection, const glm::vec2 &jitter, const glm::vec2 &viewport);

// How many frames of its history a surface may keep (GpuInstanceMotion::frames): as many as the resolve
// lets any; or, of a draw whose screen was drawn again this frame, few enough that the last reading
// does not show through the new one.
inline constexpr float kWholeHistory = 1024.0f;
inline constexpr float kRedrawnHistory = 1.0f;

// And of one whose look changes by itself (Geometry::ProgramDefinition::restless): enough to smooth an
// edge, and few enough that a wave leaves no trace of where it was.
inline constexpr float kRestlessHistory = 4.0f;

// Farther than this between two frames, in metres, the camera did not move there but was put there: the
// history is of somewhere else. A vehicle's own speed carries the camera with it
// (CameraView::frameOrigin).
inline constexpr double kCutDistance = 1000.0;

// How far one camera is turned from another, in radians.
double TurnBetween(const CameraView &last, const CameraView &now);

// Turning faster than this between two samples of one frame, in radians a second, the camera did not
// turn but was cut to another view: a whip pan is a fifth as fast.
inline constexpr double kCutTurn = 50.0;

// Whether one camera was cut to another over the seconds between two samples of a frame, whose mean
// would show both. A cut along the camera's own line, which turns nothing, is one only past
// kCutDistance.
bool CameraCut(const CameraView &last, const CameraView &now, double seconds);

// Faster than this between two frames, in metres a second, the camera did not go there but was changed
// to another place, as from a chase view to a cockpit: a vehicle that does go so fast has little near
// it.
inline constexpr double kCutSpeed = 500.0;

// Whether what moved over the screen from one frame to the next is no motion to blur by: the camera was
// cut or put somewhere else, or a sequence cut from one shot to the next, or took the camera or gave it
// back with no blend.
bool PictureCut(const CameraView &last, const CameraView &now, double seconds);

// How far a camera went from one frame to the next, in metres, in the system and from the frame's
// origin, and over how long.
struct CameraStep
{
	glm::dvec3 inSystem{0.0};
	glm::dvec3 fromOrigin{0.0};
	double seconds{0.0};
};

CameraStep StepBetween(const CameraView &last, const CameraView &now, double seconds);

// Farther than this from where its last step would have taken it, in metres, a camera was put where it
// is and did not go there: at sixty frames a second, a change of speed of 60 m/s within one.
inline constexpr double kLeap = 1.0;

// Whether a camera leapt, by its last two steps, as through a door that leads elsewhere: too near for
// PictureCut, which knows no speed it had. Measured both in the system and from the frame's origin, as
// CameraJumped is.
bool CameraLeapt(const CameraStep &last, const CameraStep &now);

// Whether a view was cut from one frame to the next, by PictureCut or by a leap from how it was going
// (CameraLeapt). step is how it last went, none before there are two frames of it, and is left as how
// it goes now: none after a cut, as what that moved it by is no speed to hold the next frame to.
bool ViewCut(
    std::optional<CameraStep> &step, const CameraView &last, const CameraView &now, double seconds);

// Whether the camera jumped between two frames, measured both in the system and from the frame's
// origin, so neither a fast platform it rides nor another platform taken as the origin is a jump.
bool CameraJumped(const CameraView &last, const CameraView &now);

// Where a sphere is on the screen, or a little more: its least and greatest corners in pixels, within
// the viewport, the same corner twice where it is not on it. All of the viewport where the camera is in
// it. centre is in the camera's render space.
glm::vec4 ScreenBounds(
    const CameraView &camera, const glm::mat4 &projection, const glm::dvec3 &centre, double radius,
    const glm::vec2 &viewport);

// The same of a box, by its own edges: of one flat and wide, a lake, much less than a sphere about it.
// By the matrix that takes the box's own space to the clip space of a perspective, its middle and half
// its size.
glm::vec4 ScreenBounds(
    const glm::mat4 &toClip, const glm::vec3 &centre, const glm::vec3 &halfSize,
    const glm::vec2 &viewport);

// An opaque instance of the view as the last frame had it, beside its GpuInstance (motion.glsl's
// InstanceMotion).
struct GpuInstanceMotion
{
	glm::mat4 lastModel{1.0f};
	std::uint32_t firstVertex{0};
	std::uint32_t vertices{0};
	float frames{0.0f};
	float unused{0.0f};
};
static_assert(sizeof(GpuInstanceMotion) == 80);
static_assert(offsetof(GpuInstanceMotion, firstVertex) == 64);

// The most things no longer drawn that a frame is told of, the largest on the screen: a thin thing
// among the rest goes as one the samples miss does, over a turn of the jitter (temporal.glsl's
// kMostGone).
inline constexpr std::size_t kMostGone = 8;

// What goes before the instances (motion.glsl's Motions).
struct GpuMotions
{
	glm::mat4 lastViewProjection{1.0f};
	glm::vec4 jitter{0.0f};
	std::array<glm::vec4, kMostGone> gone{};
};
static_assert(sizeof(GpuMotions) == 208);
static_assert(offsetof(GpuMotions, jitter) == 64);
static_assert(offsetof(GpuMotions, gone) == 80);
} // namespace Jettison::Render
