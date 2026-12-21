#include <jettison/scene/CameraRigs.h>

#include <algorithm>
#include <cmath>
#include <numbers>

namespace Jettison::Scene
{
namespace
{
// Below this length a cross product has no direction: its two vectors are parallel, or one is zero.
constexpr double kDegenerateAxis = 1e-9;

// From the target towards the camera, at a yaw about +Y and a pitch above the horizon.
glm::dvec3 Direction(double yaw, double pitch)
{
	return {std::sin(yaw) * std::cos(pitch), std::sin(pitch), std::cos(yaw) * std::cos(pitch)};
}


double Approach(double current, double goal, double rate, double dt)
{
	return current + (goal - current) * SmoothingFactor(rate, dt);
}
} // namespace


CameraPose PoseOf(const glm::dmat4 &world)
{
	const glm::dmat3 basis{
	    glm::normalize(glm::dvec3{world[0]}), glm::normalize(glm::dvec3{world[1]}),
	    glm::normalize(glm::dvec3{world[2]})};
	return {glm::dvec3{world[3]}, glm::normalize(glm::quat_cast(basis))};
}


glm::dquat LookRotation(const glm::dvec3 &forward, const glm::dvec3 &up)
{
	const glm::dvec3 back = -glm::normalize(forward);
	glm::dvec3 right = glm::cross(up, back);
	if (glm::length(right) < kDegenerateAxis)
	{
		// Straight along the up, or none: the camera's own +Z stands in for it, and where that lies
		// along the view too, +X does.
		right = glm::cross(glm::dvec3{0.0, 0.0, 1.0}, back);
		if (glm::length(right) < kDegenerateAxis)
			right = glm::cross(glm::dvec3{1.0, 0.0, 0.0}, back);
	}
	right = glm::normalize(right);
	const glm::dvec3 trueUp = glm::cross(back, right);
	return glm::quat_cast(glm::dmat3{right, trueUp, back});
}


glm::dquat OrientationFromAngles(double pitch, double roll, double yaw)
{
	const glm::dvec3 forward{
	    -std::sin(yaw) * std::cos(pitch), std::sin(pitch), -std::cos(yaw) * std::cos(pitch)};
	const glm::dvec3 worldUp{0.0, 1.0, 0.0};
	const glm::dvec3 right = glm::normalize(glm::cross(forward, worldUp));
	const glm::dvec3 up = glm::cross(right, forward);

	// Columns: the camera's +X, +Y and +Z (which is backwards) in the system frame.
	const glm::dquat level = glm::quat_cast(glm::dmat3{right, up, -forward});
	return glm::angleAxis(roll, forward) * level;
}


CameraPose BlendPoses(const CameraPose &from, const CameraPose &to, double share)
{
	return {
	    from.position + (to.position - from.position) * share,
	    glm::normalize(glm::slerp(from.orientation, to.orientation, share))};
}


double SmoothingFactor(double rate, double dt)
{
	if (rate <= 0.0)
		return 1.0;
	return 1.0 - std::exp(-rate * std::max(dt, 0.0));
}


OrbitCamera::OrbitCamera(Settings settings) : m_settings{settings}
{
	m_goalDistance = m_distance =
	    std::clamp(m_distance, m_settings.minDistance, m_settings.maxDistance);
}


void OrbitCamera::Orbit(double yaw, double pitch)
{
	m_goalYaw += yaw;
	m_goalPitch = std::clamp(m_goalPitch + pitch, -m_settings.maxPitch, m_settings.maxPitch);
}


void OrbitCamera::Zoom(double factor)
{
	if (factor > 0.0)
		m_goalDistance =
		    std::clamp(m_goalDistance * factor, m_settings.minDistance, m_settings.maxDistance);
}


void OrbitCamera::Place(double yaw, double pitch, double distance)
{
	m_goalYaw = m_yaw = yaw;
	m_goalPitch = m_pitch = std::clamp(pitch, -m_settings.maxPitch, m_settings.maxPitch);
	m_goalDistance = m_distance = std::clamp(distance, m_settings.minDistance, m_settings.maxDistance);
}


CameraPose OrbitCamera::Update(double dt)
{
	m_yaw = Approach(m_yaw, m_goalYaw, m_settings.smoothing, dt);
	m_pitch = Approach(m_pitch, m_goalPitch, m_settings.smoothing, dt);

	// In the logarithm, so zooming in from far away does not cover most of the way in one frame.
	m_distance =
	    std::exp(Approach(std::log(m_distance), std::log(m_goalDistance), m_settings.smoothing, dt));
	const glm::dvec3 offset = Direction(m_yaw, m_pitch) * m_distance;
	return {m_target + offset, LookRotation(-offset)};
}


ChaseCamera::ChaseCamera(Settings settings) : m_settings{settings}
{
}


void ChaseCamera::Snap()
{
	m_follow = m_target.orientation;
	m_snapped = true;
}


CameraPose ChaseCamera::Update(double dt)
{
	if (!m_snapped)
		Snap();
	m_follow = glm::normalize(
	    glm::slerp(m_follow, m_target.orientation, SmoothingFactor(m_settings.smoothing, dt)));
	const glm::dvec3 position = m_target.position + m_follow * m_settings.offset;
	const glm::dvec3 aim =
	    m_target.position + m_target.orientation * glm::dvec3{0.0, 0.0, -m_settings.lookAhead};
	return {position, LookRotation(aim - position, m_follow * glm::dvec3{0.0, 1.0, 0.0})};
}


MountedCamera::MountedCamera(Settings settings) : m_settings{settings}
{
}


CameraPose MountedCamera::Update(double dt)
{
	if (!m_snapped)
		m_follow = m_target.orientation;
	m_snapped = true;
	m_follow = glm::normalize(
	    glm::slerp(m_follow, m_target.orientation, SmoothingFactor(m_settings.smoothing, dt)));

	// Over an arc the phase runs round a sine, so the pan slows to its ends and turns back.
	const bool swings = m_settings.panArc > 0.0;
	const double phaseRate = swings ? m_settings.panRate / m_settings.panArc : m_settings.panRate;
	m_panPhase = std::remainder(m_panPhase + phaseRate * dt, 2.0 * std::numbers::pi);
	const double pan = swings ? m_settings.panArc * std::sin(m_panPhase) : m_panPhase;
	constexpr glm::dvec3 kUp{0.0, 1.0, 0.0};
	const glm::dvec3 fromFocus =
	    m_follow * (glm::angleAxis(pan, kUp) * (m_settings.eye - m_settings.focus));
	return {
	    m_target.position + m_follow * m_settings.focus + fromFocus,
	    LookRotation(-fromFocus, m_follow * kUp)};
}


CockpitCamera::CockpitCamera(Settings settings)
    : m_settings{settings}, m_goalPitch{settings.restPitch}, m_pitch{settings.restPitch}
{
}


void CockpitCamera::Look(double yaw, double pitch)
{
	m_goalYaw = std::clamp(m_goalYaw + yaw, -m_settings.maxYaw, m_settings.maxYaw);
	m_goalPitch = std::clamp(m_goalPitch + pitch, -m_settings.maxPitch, m_settings.maxPitch);
}


void CockpitCamera::Centre()
{
	m_goalYaw = 0.0;
	m_goalPitch = m_settings.restPitch;
}


CameraPose CockpitCamera::Update(double dt)
{
	m_yaw = Approach(m_yaw, m_goalYaw, m_settings.smoothing, dt);
	m_pitch = Approach(m_pitch, m_goalPitch, m_settings.smoothing, dt);
	const glm::dquat look = glm::angleAxis(m_yaw, glm::dvec3{0.0, 1.0, 0.0}) *
	                        glm::angleAxis(m_pitch, glm::dvec3{1.0, 0.0, 0.0});
	return {m_target.position + m_target.orientation * m_settings.eye, m_target.orientation * look};
}


MapCamera::MapCamera(Settings settings) : m_settings{settings}
{
	m_goalLogDistance = m_logDistance =
	    std::log(std::sqrt(m_settings.minDistance * m_settings.maxDistance));
}


void MapCamera::Zoom(double steps)
{
	m_goalLogDistance = std::clamp(
	    m_goalLogDistance - steps * std::log(m_settings.zoomRatio), std::log(m_settings.minDistance),
	    std::log(m_settings.maxDistance));
}


void MapCamera::Pan(double right, double forward)
{
	// Across the reference plane, turned by the map's yaw, scaled by how much of it is in view.
	const double scale = std::exp(m_goalLogDistance);
	const glm::dvec3 across{std::cos(m_goalYaw), 0.0, -std::sin(m_goalYaw)};
	const glm::dvec3 ahead{-std::sin(m_goalYaw), 0.0, -std::cos(m_goalYaw)};
	m_goalPan += (across * right + ahead * forward) * scale;
}


void MapCamera::Rotate(double yaw, double pitch)
{
	m_goalYaw += yaw;
	m_goalPitch = std::clamp(m_goalPitch + pitch, m_settings.minPitch, m_settings.maxPitch);
}


void MapCamera::Recentre()
{
	m_goalPan = glm::dvec3{0.0};
}


CameraPose MapCamera::Update(double dt)
{
	const double factor = SmoothingFactor(m_settings.smoothing, dt);
	m_logDistance += (m_goalLogDistance - m_logDistance) * factor;
	m_pan += (m_goalPan - m_pan) * factor;
	m_yaw = Approach(m_yaw, m_goalYaw, m_settings.smoothing, dt);
	m_pitch = Approach(m_pitch, m_goalPitch, m_settings.smoothing, dt);
	const glm::dvec3 centre = m_focus + m_pan;
	const glm::dvec3 offset = Direction(m_yaw, m_pitch) * std::exp(m_logDistance);
	return {centre + offset, LookRotation(-offset)};
}


CameraTransition::CameraTransition(const CameraPose &from, double duration, Math::Easing easing)
    : m_from{from}, m_duration{duration}, m_easing{easing}
{
}


CameraPose CameraTransition::Update(const CameraPose &to, double dt)
{
	if (!Active())
		return to;
	m_elapsed = std::min(m_elapsed + std::max(dt, 0.0), m_duration);
	return BlendPoses(m_from, to, Math::Ease(m_easing, static_cast<float>(m_elapsed / m_duration)));
}
} // namespace Jettison::Scene
