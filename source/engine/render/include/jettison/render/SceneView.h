#pragma once

#include <entt/entt.hpp>

#include <jettison/render/Camera.h>

namespace Jettison::Render
{
// The active camera's view of a scene this frame (scene/Components.h): its pose from the
// SequencePlayerComponent of a cinematic playing on it, else from CameraPoseComponent when a rig wrote
// one, otherwise from the authored CameraComponent, and the
// frame origin an orbit camera's target gives it. The default view when the scene has no active
// camera.
CameraView ActiveCameraView(const entt::registry &registry);

// The same of a camera, active or not; the default view for null.
CameraView CameraViewOf(const entt::registry &registry, entt::entity cameraEntity);
} // namespace Jettison::Render
