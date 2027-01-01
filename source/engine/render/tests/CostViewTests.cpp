#include <jettison/animation/Components.h>
#include <jettison/animation/RigLoader.h>
#include <jettison/render/DebugViews.h>

#include <doctest/doctest.h>
#include <glm/ext/matrix_transform.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <numbers>
#include <optional>
#include <string>
#include <vector>

#include "Stage.h"

using namespace Jettison;
using namespace Jettison::Render;

namespace
{
constexpr const char *kFine = "textures/debug/costs/cost-crate-fine-color.ktx2";

// The box a camera looks at and one beside it, each two metres across; the first with a texture of 1024
// texels a side and the second with one of 512.
struct Crates : Stage
{
	explicit Crates(const RendererOptions &options = StageOptions()) : Stage{options, 0}
	{
		if (!pRenderer)
			return;
		files.AddMount({"test", JETTISON_COOKED_CONTENT_DIR, false});
		Animation::RegisterRigLoader(resources);
		entt::registry &registry = scene.Registry();
		registry.get<Scene::MeshComponent>(box).material =
		    "materials/debug/cost-crate-fine.material.yaml";
		beside = registry.create();
		auto &mesh = registry.emplace<Scene::MeshComponent>(beside);
		mesh.shape = Scene::Shape::Box;
		mesh.material = "materials/debug/cost-crate.material.yaml";
		registry.emplace<Scene::WorldTransformComponent>(beside).matrix =
		    glm::translate(glm::dmat4{1.0}, glm::dvec3{3.0, 0.0, 0.0});
		Frames(kLoaded);
	}

	// What the view has where its entity is, once the GPU has said.
	std::optional<CostAtPointer> At(DebugView view, double metresRight)
	{
		pRenderer->SetDebugView(view);
		const double pixels = metresRight / kFaceDistance * kFocal;
		pRenderer->SetCosts({}, glm::vec2{0.5 + pixels / StageOptions().windowWidth, 0.5});
		Frames(kUntilSaid);
		return pRenderer->CostUnderPointer();
	}

	void Nearer(double distance)
	{
		scene.Registry().get<Scene::CameraComponent>(camera).position.z = distance;
		Frames(kLoaded);
	}

	// A model in the box's place.
	void PutModel(const char *model)
	{
		entt::registry &registry = scene.Registry();
		Scene::MeshComponent mesh;
		mesh.model = model;
		registry.replace<Scene::MeshComponent>(box, mesh);
		const auto rig = resources.Load<Animation::Rig>(model);
		worker.WaitIdle();
		resources.Update();
		const Animation::Rig *pRig = resources.TryGet(rig);
		REQUIRE(pRig != nullptr);
		pRig->EvaluatePose(
		    "", 0.0f, registry.emplace_or_replace<Animation::SkeletonComponent>(box).meshes);

		// It fades in once it is loaded.
		Frames(kSettled);
	}

	static constexpr int kUntilSaid = 4;
	entt::entity beside{entt::null};
};


// Whether the middle of a frame is a colour, given linear.
bool Shows(const TextureData &frame, const glm::vec3 &colour, std::uint32_t x)
{
	constexpr int kNear = 3;
	for (glm::length_t channel = 0; channel < 3; ++channel)
	{
		const float linear = colour[channel];
		const float encoded =
		    linear <= 0.0031308f ? linear * 12.92f : 1.055f * std::pow(linear, 1.0f / 2.4f) - 0.055f;
		if (std::abs(
		        Channel(frame, x, frame.height / 2, static_cast<std::size_t>(channel)) -
		        static_cast<int>(std::lround(encoded * 255.0f))) > kNear)
			return false;
	}
	return true;
}
} // namespace


TEST_CASE("Views of cost: texels along a metre are the file's, and what is at the pointer is named")
{
	Crates stage;
	if (!stage.pRenderer)
		return;
	const std::optional<CostAtPointer> fine = stage.At(DebugView::TexelsAMetre, 0.0);
	REQUIRE(fine);
	CHECK(fine->entity == stage.box);
	CHECK(fine->texture == kFine);
	CHECK(fine->amount == doctest::Approx(512.0).epsilon(0.01));
	const std::optional<CostAtPointer> plain = stage.At(DebugView::TexelsAMetre, 2.6);
	REQUIRE(plain);
	CHECK(plain->entity == stage.beside);
	CHECK(plain->amount == doctest::Approx(256.0).epsilon(0.01));

	// What is right is green, and half of it blue: the key's own colours.
	const TextureData shot = stage.Shot();
	CHECK(Shows(shot, kCostColours[2], shot.width / 2));
	const auto besideAt =
	    shot.width / 2 + static_cast<std::uint32_t>(2.6 / Stage::kFaceDistance * Stage::kFocal);
	const float facing = 1.0f / std::sqrt(1.0f + 2.6f * 2.6f / 49.0f);
	CHECK(Shows(shot, kCostColours[0] * (0.55f + 0.45f * facing), besideAt));

	// As far again, a pixel has twice as many.
	const std::optional<CostAtPointer> here = stage.At(DebugView::Texels, 0.0);
	REQUIRE(here);
	CHECK(here->amount == doctest::Approx(512.0 * Stage::kFaceDistance / Stage::kFocal).epsilon(0.02));
	CHECK_FALSE(stage.At(DebugView::Texels, 1.5));

	// Nothing is said once no view asks.
	stage.pRenderer->SetDebugView(DebugView::Shaded);
	stage.Frames(1);
	CHECK_FALSE(stage.pRenderer->CostUnderPointer());
}


TEST_CASE("Views of cost: a texture is larger than was wanted until something comes near enough to it")
{
	Crates stage;
	if (!stage.pRenderer)
		return;
	stage.Nearer(30.0);
	const auto fine = [&]
	{
		const std::vector<TextureUse> uses = stage.pRenderer->TextureUses();
		const auto found = std::ranges::find(uses, kFine, &TextureUse::path);
		REQUIRE(found != uses.end());
		return *found;
	};

	// From nearer than this it was seen already, and that counts for the run.
	const TextureUse far = fine();
	CHECK(far.width == 1024);
	REQUIRE(far.neverWanted >= 1);
	CHECK(far.saved > far.bytes / 2);
	const std::optional<CostAtPointer> at = stage.At(DebugView::TexelsEver, 0.0);
	REQUIRE(at);
	CHECK(at->amount == static_cast<float>(far.neverWanted));
	stage.Nearer(2.0);
	CHECK(fine().neverWanted == 0);
	CHECK(fine().saved == 0);
	stage.Nearer(30.0);
	CHECK(fine().neverWanted == 0);
}


TEST_CASE("Views of cost: triangles are counted on the screen and on a square metre, at any scale")
{
	Crates stage;
	if (!stage.pRenderer)
		return;

	// Half of the box's near face, whichever pass drew it.
	const std::optional<CostAtPointer> drawn = stage.At(DebugView::Triangles, 0.0);
	REQUIRE(drawn);
	const double face = 2.0 / Stage::kFaceDistance * Stage::kFocal;
	CHECK(drawn->entity == stage.box);
	CHECK(drawn->amount == doctest::Approx(face * face / 2.0).epsilon(0.01));
	CHECK(drawn->texture.empty());

	// Twelve triangles over six faces of four square metres, and then of sixteen.
	entt::registry &registry = stage.scene.Registry();
	const std::optional<CostAtPointer> box = stage.At(DebugView::TrianglesAMetre, 0.0);
	REQUIRE(box);
	CHECK(box->amount == doctest::Approx(0.5).epsilon(0.001));
	registry.get<Scene::WorldTransformComponent>(stage.box).matrix =
	    glm::scale(glm::dmat4{1.0}, glm::dvec3{2.0});
	const std::optional<CostAtPointer> large = stage.At(DebugView::TrianglesAMetre, 0.0);
	REQUIRE(large);
	CHECK(large->amount == doctest::Approx(0.125).epsilon(0.001));

	// The two balls, by their files: the one has ten times the other's triangles.
	const auto ball = [&](const char *model)
	{
		stage.PutModel(model);
		const std::optional<CostAtPointer> at = stage.At(DebugView::TrianglesAMetre, 0.0);
		REQUIRE(at);
		CHECK(at->model == model);
		return at->amount;
	};
	const float plain = ball("models/debug/cost-ball.glb");
	CHECK(ball("models/debug/cost-ball-dense.glb") == doctest::Approx(10.0 * plain).epsilon(0.02));
}


TEST_CASE("Views of cost: each thing is in its level's colour, and white where it has one alone")
{
	Crates stage;
	if (!stage.pRenderer)
		return;
	entt::registry &registry = stage.scene.Registry();

	// A box has one, of which the white says so.
	const std::optional<CostAtPointer> box = stage.At(DebugView::Levels, 0.0);
	REQUIRE(box);
	CHECK(box->entity == stage.box);
	CHECK(box->levels == 1);
	CHECK(box->texture.empty());
	const TextureData white = stage.Shot();
	CHECK(Shows(white, kOneLevelColour, white.width / 2));

	// A sphere's are what SelectLod picks.
	registry.get<Scene::MeshComponent>(stage.box).shape = Scene::Shape::Sphere;
	stage.Nearer(4.0);
	const std::optional<CostAtPointer> near = stage.At(DebugView::Levels, 0.0);
	REQUIRE(near);
	CHECK(near->levels == 5);
	stage.Nearer(150.0);
	const std::optional<CostAtPointer> far = stage.At(DebugView::Levels, 0.0);
	REQUIRE(far);
	CHECK(far->amount > near->amount);
	REQUIRE(far->amount < static_cast<float>(kCostSteps));
	const TextureData shot = stage.Shot();
	CHECK(Shows(
	    shot, kCostColours[kCostSteps - 1 - static_cast<std::size_t>(far->amount)], shot.width / 2));

	// What is drawn by meshlets has them at one each, and the whole by how deep they go.
	stage.Nearer(4.0);
	stage.PutModel("models/debug/cost-ball-dense.glb");
	const std::optional<CostAtPointer> fine = stage.At(DebugView::Levels, 0.0);
	REQUIRE(fine);
	CHECK(fine->levels > 1);
	stage.Nearer(150.0);
	const std::optional<CostAtPointer> coarse = stage.At(DebugView::Levels, 0.0);
	REQUIRE(coarse);
	CHECK(coarse->levels == fine->levels);
	CHECK(coarse->amount > fine->amount);
	CHECK(coarse->amount < static_cast<float>(coarse->levels));
}


TEST_CASE("Views of cost: the scene is measured thing by thing, a texture counted once in the whole")
{
	Crates stage;
	if (!stage.pRenderer)
		return;
	entt::registry &registry = stage.scene.Registry();
	const entt::entity third = registry.create();
	registry.emplace<Scene::MeshComponent>(third, registry.get<Scene::MeshComponent>(stage.beside));
	registry.emplace<Scene::WorldTransformComponent>(third).matrix =
	    glm::translate(glm::dmat4{1.0}, glm::dvec3{-3.0, 0.0, 0.0});
	stage.Frames(Stage::kLoaded);
	const SceneCosts costs = stage.pRenderer->MeasureScene(stage.scene);
	REQUIRE(costs.things.size() == 2);
	const auto of = [&](entt::entity entity)
	{
		return *std::ranges::find_if(
		    costs.things, [&](const ThingCost &thing)
		    { return std::ranges::find(thing.entities, entity) != thing.entities.end(); });
	};
	const ThingCost fine = of(stage.box);
	const ThingCost plain = of(stage.beside);
	CHECK(fine.count == 1);
	CHECK(fine.material == "materials/debug/cost-crate-fine.material.yaml");
	CHECK(plain.count == 2);
	CHECK(plain.entities.size() == 2);
	CHECK(fine.costs.triangles == 12);
	CHECK(plain.costs.triangles == 24);

	// Each is a draw of its own, the two alike one between them.
	CHECK(fine.costs.draws == 1);
	CHECK(plain.costs.draws == 1);
	CHECK(
	    static_cast<double>(fine.costs.textureBytes) ==
	    doctest::Approx(4.0 * static_cast<double>(plain.costs.textureBytes)).epsilon(0.001));
	CHECK(costs.all.textureBytes == fine.costs.textureBytes + plain.costs.textureBytes);
	CHECK(costs.all.triangles == 36);
	CHECK(costs.all.draws == 2);

	// One taken out of sight is no cost.
	registry.emplace<Scene::HiddenComponent>(stage.box);
	stage.Frames(1);
	CHECK(stage.pRenderer->MeasureScene(stage.scene).things.size() == 1);
}


TEST_CASE("Views of cost: a stack of panes, a bush and a fire are as many layers as there are of them")
{
	Crates stage;
	if (!stage.pRenderer)
		return;
	entt::registry &registry = stage.scene.Registry();
	registry.get<Scene::WorldTransformComponent>(stage.beside).matrix[3].x = 30.0;
	stage.Put(
	    "base/materials/pane.material.yaml", "version: 1\nprogram: mesh\nparameters:\n"
	                                         "  - {name: baseColor, value: [1, 1, 1, 0.1]}\n"
	                                         "  - {name: alphaBlend, value: [1, 0, 0, 0]}\n");

	// All hole, which is worked out as dearly as leaf.
	stage.Put(
	    "base/materials/card.material.yaml", "version: 1\nprogram: mesh\nparameters:\n"
	                                         "  - {name: baseColor, value: [1, 1, 1, 0]}\n"
	                                         "  - {name: alphaTest, value: [0.5, 0, 0, 0]}\n");
	const auto sheet = [&](const char *material, const glm::dvec3 &at, double turned)
	{
		const entt::entity entity = registry.create();
		auto &mesh = registry.emplace<Scene::MeshComponent>(entity);
		mesh.shape = Scene::Shape::Box;
		mesh.material = material;
		registry.emplace<Scene::WorldTransformComponent>(entity).matrix = glm::scale(
		    glm::rotate(glm::translate(glm::dmat4{1.0}, at), turned, glm::dvec3{0.0, 1.0, 0.0}),
		    glm::dvec3{0.5, 0.5, 0.01});
		return entity;
	};

	// Ten before the box, and one behind it.
	constexpr std::uint32_t kPanes = 10;
	entt::entity nearest{entt::null};
	for (std::uint32_t pane = 0; pane < kPanes; ++pane)
		nearest = sheet("materials/pane.material.yaml", {0.0, 0.0, 1.2 + 0.1 * pane}, 0.0);
	sheet("materials/pane.material.yaml", {0.0, 0.0, -2.0}, 0.0);

	// Six cards through one stem, with the sky behind them.
	constexpr std::uint32_t kCards = 6;
	constexpr double kBushAt = -2.2;
	for (std::uint32_t card = 0; card < kCards; ++card)
		sheet("materials/card.material.yaml", {kBushAt, 0.0, 1.0}, card * std::numbers::pi / kCards);

	constexpr std::uint32_t kFlames = 12;
	constexpr double kFireAt = 2.2;
	const entt::entity fire = registry.create();
	registry.emplace<Scene::WorldTransformComponent>(fire).matrix =
	    glm::translate(glm::dmat4{1.0}, glm::dvec3{kFireAt, 0.0, 1.0});
	auto &emitter = registry.emplace<Scene::ParticleEmitterComponent>(fire);
	emitter.rate = 0.0f;
	emitter.burst = kFlames;
	emitter.capacity = kFlames;
	emitter.lifetime = 1.0e5f;
	emitter.speed = 0.0f;
	emitter.size = glm::vec2{0.8f};
	stage.Frames(Stage::kSettled);

	using Layers = std::array<std::uint32_t, 3>;
	const std::optional<CostAtPointer> panes = stage.At(DebugView::Overdraw, 0.0);
	REQUIRE(panes);
	CHECK(panes->layers == Layers{0, kPanes, 0});
	CHECK(panes->amount == 1.0f + kPanes);
	CHECK(panes->entity == nearest);
	const std::optional<CostAtPointer> bush = stage.At(DebugView::Overdraw, kBushAt);
	REQUIRE(bush);
	CHECK(bush->layers == Layers{kCards, 0, 0});
	const std::optional<CostAtPointer> flames = stage.At(DebugView::Overdraw, kFireAt);
	REQUIRE(flames);
	CHECK(flames->layers == Layers{0, 0, kFlames});
	CHECK(flames->entity == fire);

	// The box beside the panes, and the sky, are worked out once.
	const std::optional<CostAtPointer> box = stage.At(DebugView::Overdraw, 0.9);
	REQUIRE(box);
	CHECK(box->layers == Layers{});
	CHECK(box->entity == stage.box);
	CHECK(Shows(stage.Shot(), kCostColours[0], 4));
}


TEST_CASE("Views of cost: a thing that moves and one that stands still are told apart by their shadows")
{
	for (const bool rays : {false, true})
	{
		CAPTURE(rays);
		RendererOptions options = StageOptions();
		options.paths.rayShadows = rays;
		Crates stage{options};
		if (!stage.pRenderer)
			return;
		entt::registry &registry = stage.scene.Registry();
		const entt::entity sun = registry.create();
		registry.emplace<Scene::SunComponent>(sun);
		auto &sunAt = registry.emplace<Scene::WorldTransformComponent>(sun).matrix[3];
		sunAt = {1.0e11, 1.0e11, 1.0e11, 1.0};
		constexpr std::uint32_t kLamps = 3;
		for (std::uint32_t lamp = 0; lamp < kLamps; ++lamp)
		{
			const entt::entity entity = registry.create();
			registry.emplace<Scene::LightComponent>(entity).castsShadows = true;
			registry.emplace<Scene::WorldTransformComponent>(entity).matrix[3] = {0.0, lamp, 4.0, 1.0};
		}
		const auto after = [&](double metresRight, auto &&between)
		{
			stage.At(DebugView::ShadowCost, metresRight);
			for (int frame = 0; frame < Crates::kUntilSaid; ++frame)
			{
				between();
				stage.Frames(1);
			}
			const std::optional<CostAtPointer> at = stage.pRenderer->CostUnderPointer();
			REQUIRE(at);
			REQUIRE(at->shadow);
			return *at;
		};
		const auto move = [&]
		{ registry.get<Scene::WorldTransformComponent>(stage.beside).matrix[3].x += 0.001; };
		const CostAtPointer still = after(0.0, move);
		CHECK(still.entity == stage.box);
		CHECK(still.shadow->why == ShadowDrawn::Still);
		CHECK(still.shadow->maps.value_or(0) >= 1);
		CHECK(still.shadow->lampRays == (stage.pRenderer->Paths().rayShadows.enabled ? kLamps : 0));
		const CostAtPointer moved = after(2.6, move);
		CHECK(moved.entity == stage.beside);
		CHECK(moved.shadow->why == ShadowDrawn::Moved);
		CHECK(Shows(stage.Shot(), kCostColours[0], StageOptions().windowWidth / 2 + 2));

		// Neither the camera's way nor the sun's is the thing's own.
		const CostAtPointer passed =
		    after(0.0, [&] { registry.get<Scene::CameraComponent>(stage.camera).position.x += 0.003; });
		CHECK(passed.shadow->why == ShadowDrawn::Still);
		const CostAtPointer sunlit = after(0.0, [&] { sunAt.x += 1.0e8; });
		CHECK(sunlit.shadow->why == ShadowDrawn::SunMoved);
	}
}


TEST_CASE("Views of cost: the picture is the same once one has been on and off as with none")
{
	Crates stage;
	if (!stage.pRenderer)
		return;
	stage.Restart();
	stage.Frames(Stage::kLoaded);
	const TextureData before = stage.Shot();
	for (const DebugViewInfo &view : kDebugViews)
		if (IsCostView(view.view))
			stage.At(view.view, 0.0);
	stage.pRenderer->SetDebugView(DebugView::Shaded);
	stage.Restart();
	stage.Frames(Stage::kLoaded);
	CHECK(Difference(before, stage.Shot()) == 0);
}


TEST_CASE("Views of cost: a debug line is seen over one, and over what rays meet")
{
	Crates stage;
	if (!stage.pRenderer)
		return;
	stage.pRenderer->SetDebugView(DebugView::TexelsAMetre);
	DebugDraw lines;
	constexpr double kBefore = 1.1;
	for (int row = -3; row <= 3; ++row)
		lines.Line(
		    {-0.5, row * 0.005, kBefore}, {0.5, row * 0.005, kBefore}, {1.0f, 1.0f, 1.0f, 1.0f},
		    DebugDepth::Tested);
	const std::filesystem::path path = stage.Path("lines.png");
	stage.pRenderer->RequestScreenshot(path);
	stage.pRenderer->BeginUi();
	stage.pRenderer->EndUi();
	stage.pRenderer->Render(stage.scene, lines, stage.frameUi, stage.screens, stage.seconds + 1.0);
	stage.pRenderer->Finish();
	const TextureData shot = DecodeImageTopLevel(Core::ReadFile(path), false, "lines.png");
	CHECK(Shows(shot, glm::vec3{1.0f}, shot.width / 2));
}


TEST_CASE("Views of cost: a mark's colours are at its amounts")
{
	const std::array<float, kCostSteps> steps = CostSteps({512.0f, 4.0f});
	CHECK(steps == std::array<float, kCostSteps>{128.0f, 256.0f, 512.0f, 1024.0f, 2048.0f});
	CHECK(
	    CostSteps({16.0f, 4.0f}, true) ==
	    std::array<float, kCostSteps>{64.0f, 32.0f, 16.0f, 8.0f, 4.0f});
	for (const DebugViewInfo &view : kDebugViews)
	{
		CAPTURE(view.name);
		CHECK((view.pMark == nullptr || view.key.size() >= kCostSteps));
		CHECK((view.pMark == nullptr) == view.unit.empty());
		CHECK((!IsCostView(view.view) || view.pNeeds == &RenderPaths::costViews));
	}
}
