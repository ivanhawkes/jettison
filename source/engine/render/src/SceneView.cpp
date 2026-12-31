#include <jettison/render/SceneView.h>

#include <algorithm>

#include <jettison/scene/Components.h>
#include <jettison/scene/Scene.h>

namespace Jettison::Render
{
CameraView ActiveCameraView(const entt::registry &registry)
{
	return CameraViewOf(registry, Scene::ActiveCamera(registry));
}


CameraView CameraViewOf(const entt::registry &registry, entt::entity cameraEntity)
{
	using Scene::CameraComponent;
	CameraView view;
	if (cameraEntity != entt::null)
	{
		const auto &own = registry.get<CameraComponent>(cameraEntity);
		view.nearPlane = own.nearPlane;
		view.flares = own.flares;
	}
	Scene::CameraSetting camera = Scene::CameraOf(registry, cameraEntity);
	const auto *player = cameraEntity == entt::null
	                         ? nullptr
	                         : registry.try_get<Scene::SequencePlayerComponent>(cameraEntity);
	if (player != nullptr && player->started)
	{
		camera = {player->pose, player->verticalFovDegrees};
		view.shutter = player->shutter;
		view.flares = std::max(view.flares, player->flares);
		view.staged = player->weight;
		view.cut = player->cut;
		view.eyeAdapts = player->eyeAdapts;
	}
	view.position = camera.pose.position;
	view.orientation = camera.pose.orientation;
	view.verticalFov = glm::radians(camera.verticalFovDegrees);

	// An orbit camera moves with what it circles, and a pilot's with the platform the vehicle flies by,
	// which is where the shadows' grid is fixed. A pilot camera places the camera over its orbit rig.
	entt::entity frame = entt::null;
	if (cameraEntity != entt::null)
	{
		if (const auto *pilot = registry.try_get<Scene::PilotCameraComponent>(cameraEntity))
			frame = pilot->frame;
		else if (const auto *orbit = registry.try_get<Scene::OrbitCameraComponent>(cameraEntity))
			frame = orbit->target;
	}
	if (const auto *world =
	        registry.valid(frame) ? registry.try_get<Scene::WorldTransformComponent>(frame) : nullptr)
		view.frameOrigin = glm::dvec3{world->matrix[3]};
	return view;
}
} // namespace Jettison::Render
