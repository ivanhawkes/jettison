#include <jettison/animation/Components.h>
#include <jettison/animation/RigLoader.h>
#include <jettison/render/DebugViews.h>
#include <jettison/scene/SceneSystems.h>

#include <doctest/doctest.h>
#include <glm/ext/matrix_transform.hpp>

#include <cmath>
#include <memory>
#include <numbers>
#include <optional>
#include <utility>
#include <vector>

#include "Stage.h"

using namespace Jettison;
using namespace Jettison::Render;

namespace
{
constexpr const char *kBall = "models/debug/cost-ball-dense.glb";

// A wall across the middle of the view, a ball of meshlets behind it, and a box beside the view; and of
// still things the same ball, one in the view over the wall and one beside the view at the other side.
struct Yard : Stage
{
	static constexpr double kBehind = -6.0;
	static constexpr double kBeside = 8.0;
	static constexpr double kOver = 2.3;

	Yard() : Stage{StageOptions(), 0}
	{
		if (!pRenderer)
			return;
		files.AddMount({"test", JETTISON_COOKED_CONTENT_DIR, false});
		Animation::RegisterRigLoader(resources);
		pRenderer->SetFadeInSeconds(0.0f);
		entt::registry &registry = scene.Registry();
		registry.get<Scene::WorldTransformComponent>(box).matrix =
		    glm::scale(glm::dmat4{1.0}, glm::dvec3{2.5, 1.5, 0.1});
		ball = registry.create();
		registry.emplace<Scene::MeshComponent>(ball).model = kBall;
		registry.emplace<Scene::WorldTransformComponent>(ball).matrix =
		    glm::translate(glm::dmat4{1.0}, glm::dvec3{0.0, 0.0, kBehind});
		const auto rig = resources.Load<Animation::Rig>(kBall);
		worker.WaitIdle();
		resources.Update();
		const Animation::Rig *pRig = resources.TryGet(rig);
		REQUIRE(pRig != nullptr);
		pRig->EvaluatePose("", 0.0f, registry.emplace<Animation::SkeletonComponent>(ball).meshes);

		beside = registry.create();
		auto &mesh = registry.emplace<Scene::MeshComponent>(beside);
		mesh.shape = Scene::Shape::Box;
		mesh.material = "materials/lit.material.yaml";
		registry.emplace<Scene::WorldTransformComponent>(beside).matrix =
		    glm::translate(glm::dmat4{1.0}, glm::dvec3{kBeside, 0.0, 0.0});

		const entt::entity holder = registry.create();
		registry.emplace<Scene::TransformComponent>(holder);
		Scene::TransformComponent over;
		over.translation = {0.0, kOver, 0.0};
		over.scale = glm::dvec3{0.5};
		Scene::TransformComponent off = over;
		off.translation = {-kBeside, 0.0, 0.0};
		Scene::StillModel model;
		model.model = kBall;
		model.rig = rig;
		model.places = std::make_shared<const std::vector<Scene::StillPlace>>(
		    std::vector{Scene::StillPlaceOf(over), Scene::StillPlaceOf(off)});
		registry.emplace<Scene::StillThingsComponent>(holder).models.push_back(std::move(model));
		Scene::SceneUpdateSystem{&resources}.Update(registry, 0.0f);
		Frames(kSettled);
	}

	// To where the wall is seen from behind, with all that is round it.
	void GoBehind()
	{
		auto &seen = scene.Registry().get<Scene::CameraComponent>(camera);
		seen.position = {0.0, 0.0, -kFrom};
		seen.rotation = {0.0f, 0.0f, std::numbers::pi_v<float>};
		Frames(kLoaded);
	}

	void GoBack()
	{
		auto &seen = scene.Registry().get<Scene::CameraComponent>(camera);
		seen.position = {0.0, 0.0, kCameraDistance};
		seen.rotation = glm::vec3{0.0f};
	}

	// Whether anything is where a place is seen from behind, by the normals, which need no light.
	bool Seen(const TextureData &frame, const glm::dvec3 &place) const
	{
		const double pixels = kFocal / (place.z + kFrom);
		const auto x = static_cast<std::uint32_t>(std::lround(frame.width / 2.0 - place.x * pixels));
		const auto y = static_cast<std::uint32_t>(std::lround(frame.height / 2.0 - place.y * pixels));
		int off = 0;
		for (std::size_t channel = 0; channel < 3; ++channel)
			off += std::abs(Channel(frame, x, y, channel) - Channel(frame, 2, 2, channel));
		return off > 30;
	}

	static constexpr double kFrom = 20.0;
	entt::entity ball{entt::null};
	entt::entity beside{entt::null};
};
} // namespace


TEST_CASE("Held culling: what was behind a wall and beside the view is left out from anywhere else")
{
	Yard stage;
	if (!stage.pRenderer)
		return;
	IRenderer &renderer = *stage.pRenderer;
	const bool meshlets = renderer.Paths().meshlets.enabled;
	renderer.SetDebugView(DebugView::Normals);
	for (const bool byGpu : {true, false})
	{
		CAPTURE(byGpu);
		renderer.SetStillsByGpu(byGpu);
		stage.GoBack();
		stage.Frames(Stage::kLoaded);
		renderer.HoldCulling(true);
		stage.Frames(Stage::kLoaded);
		const std::optional<HeldCulling> from = renderer.CullingHeldFrom();
		REQUIRE(from);
		CHECK(from->camera.position.z == Stage::kCameraDistance);
		CHECK(from->aspect == doctest::Approx(640.0 / 360.0));
		stage.GoBehind();
		const TextureData held = stage.Shot();
		CHECK(renderer.CullingHeldFrom()->camera.position.z == Stage::kCameraDistance);
		CHECK(stage.Seen(held, {2.0, 1.2, 0.0}));
		CHECK(stage.Seen(held, {0.0, Yard::kOver, 0.0}));
		CHECK_FALSE(stage.Seen(held, {Yard::kBeside, 0.0, 0.0}));
		CHECK_FALSE(stage.Seen(held, {-Yard::kBeside, 0.0, 0.0}));

		// The ball is before the wall from here, and the wall is seen where it is not.
		renderer.HoldCulling(false);
		stage.Frames(Stage::kLoaded);
		CHECK_FALSE(renderer.CullingHeldFrom());
		const TextureData free = stage.Shot();
		CHECK(stage.Seen(free, {Yard::kBeside, 0.0, 0.0}));
		CHECK(stage.Seen(free, {-Yard::kBeside, 0.0, 0.0}));
		const auto ballIn = [&](const TextureData &frame)
		{
			// Off its middle it faces aside, and the wall does not.
			const auto x = frame.width / 2 + 12;
			const auto y = frame.height / 2;
			const auto wallX = frame.width / 2 + 50;
			int off = 0;
			for (std::size_t channel = 0; channel < 3; ++channel)
				off += std::abs(Channel(frame, x, y, channel) - Channel(frame, wallX, y, channel));
			return off > 30;
		};
		CHECK(ballIn(free));
		if (meshlets)
			CHECK_FALSE(ballIn(held));
	}
}


TEST_CASE("Held culling: held and not moved from, and let go, the picture is as it was to the bit")
{
	Yard stage;
	if (!stage.pRenderer)
		return;
	IRenderer &renderer = *stage.pRenderer;
	const auto shot = [&]
	{
		stage.Restart();
		stage.Frames(Stage::kSettled);
		return stage.Shot();
	};
	const TextureData before = shot();
	renderer.HoldCulling(true);
	CHECK(Difference(before, shot()) == 0);
	stage.GoBehind();
	stage.GoBack();
	CHECK(Difference(before, shot()) == 0);
	stage.GoBehind();
	renderer.HoldCulling(false);
	stage.Frames(1);
	stage.GoBack();
	CHECK(Difference(before, shot()) == 0);
}


TEST_CASE("Held culling: levels of detail stay as from where it is held")
{
	Yard stage;
	if (!stage.pRenderer)
		return;
	IRenderer &renderer = *stage.pRenderer;
	entt::registry &registry = stage.scene.Registry();
	registry.emplace<Scene::HiddenComponent>(stage.box);
	renderer.SetDebugView(DebugView::Levels);
	renderer.SetCosts({}, glm::vec2{0.5, 0.5});
	const auto level = [&](double distance)
	{
		registry.get<Scene::CameraComponent>(stage.camera).position.z = Yard::kBehind + distance;
		stage.Frames(Stage::kSettled);
		const std::optional<CostAtPointer> at = renderer.CostUnderPointer();
		REQUIRE(at);
		CHECK(at->entity == stage.ball);
		return at->amount;
	};
	const float near = level(4.0);
	const float far = level(150.0);
	REQUIRE(far > near);
	CHECK(level(4.0) == near);
	renderer.HoldCulling(true);
	stage.Frames(1);
	CHECK(level(150.0) == near);
	renderer.HoldCulling(false);
	CHECK(level(150.0) == far);
}


TEST_CASE("Held culling: another scene has it held anew, from where the camera is in that")
{
	Yard stage;
	if (!stage.pRenderer)
		return;
	IRenderer &renderer = *stage.pRenderer;
	renderer.HoldCulling(true);
	stage.Frames(2);
	stage.GoBehind();
	REQUIRE(renderer.CullingHeldFrom());
	CHECK(renderer.CullingHeldFrom()->camera.position.z == Stage::kCameraDistance);

	Scene::Scene other{&stage.resources};
	other.Registry().storage<Scene::HiddenComponent>();
	const entt::entity camera = other.Registry().create();
	other.Registry().emplace<Scene::CameraComponent>(
	    camera, Scene::CameraComponent{.position = {1.0, 2.0, 3.0}});
	renderer.BeginUi();
	renderer.EndUi();
	renderer.Render(other, {}, stage.frameUi, {}, stage.seconds + 1.0);
	REQUIRE(renderer.CullingHeldFrom());
	CHECK(renderer.CullingHeldFrom()->camera.position == glm::dvec3{1.0, 2.0, 3.0});
}
