#pragma once

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include <jettison/math/Bounds.h>
#include <jettison/scene/CameraRigs.h>

namespace Jettison::Render
{
// Where a camera is and where it looks: a system-frame position in double precision and the
// camera-to-system rotation. The camera looks down its local -Z with +Y up and +X to the right,
// as the scene's right-handed, Y-up convention has it (CameraComponent). The vertical field of
// view is in radians.
struct CameraView
{
	glm::dvec3 position{0.0};
	glm::dquat orientation{1.0, 0.0, 0.0, 0.0};
	float verticalFov{glm::radians(Scene::kDefaultVerticalFovDegrees)};
	float nearPlane{Scene::kDefaultNearPlane};

	// The origin of the local frame the camera moves in (docs/coordinates.md), in the frame: the
	// platform or body an orbit camera circles, or the system's origin. The sun's shadow maps keep
	// their texel grid still in this frame (render/Shadows.h).
	glm::dvec3 frameOrigin{0.0};

	// What its lens adds, of itself or by the sequence that has it (docs/rendering-effects.md, "Motion
	// blur" and "Lens flares"): the share of the frame its shutter is open for, and how strongly bright
	// lights flare in it.
	float shutter{0.0f};
	float flares{0.0f};

	// How much of it is a sequence's, and whether that has just cut to it from another shot.
	float staged{0.0f};
	bool cut{false};

	// Whether that shot has the exposure adapt from the last one's (Scene::SequenceShot::eyeAdapts).
	bool eyeAdapts{false};
};

// The tangent of half the vertical field of view, in double precision: how far the screen's top edge
// is from its centre, a unit in front of the camera.
double TanHalfFov(const CameraView &camera);

// The scene file's camera angles as a rotation, which the scene's camera rigs read too.
using Scene::OrientationFromAngles;

// Reversed-Z with an infinite far plane, for Vulkan's clip space (y down, depth from 0 to 1): a
// point on the near plane has depth 1, and depth falls towards 0 as the distance grows without
// bound, as near / distance. A float depth buffer keeps its precision where depth is near 0,
// which is where reversing puts the far distances, so a cockpit at half a metre and a planet at
// forty thousand kilometres share one buffer (docs/coordinates.md, "Depth: reversed-Z with an infinite
// far plane"). Depth is cleared to 0 and tested with GREATER.
glm::mat4 ReversedInfinitePerspective(float verticalFov, float aspect, float nearPlane);

// The ray from the camera through a point on the screen, as a mouse picks: the point in window
// pixels from the top left, as GLFW reports the cursor, over a window of that size, whose shape is
// the projection's. It starts at the camera rather than the near plane, in the frame, and
// its direction has unit length.
Math::DRay ScreenRay(const CameraView &camera, const glm::dvec2 &point, const glm::dvec2 &windowSize);

// The view matrix in render space: the camera is at the origin there, so the view is the inverse
// of its rotation and nothing else.
glm::mat4 RenderViewMatrix(const CameraView &camera);

// A world transform made camera-relative: the camera's position is taken off the translation in
// double precision, and only then does the matrix become a float: the floating origin, which the
// overload below is for a point.
glm::mat4 ToRenderSpace(const glm::dmat4 &world, const glm::dvec3 &camera);

glm::vec3 ToRenderSpace(const glm::dvec3 &position, const glm::dvec3 &camera);
} // namespace Jettison::Render
