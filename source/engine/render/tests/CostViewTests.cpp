#include <jettison/animation/Components.h>
#include <jettison/animation/RigLoader.h>
#include <jettison/render/DebugViews.h>

#include <doctest/doctest.h>
#include <glm/ext/matrix_transform.hpp>

#include <algorithm>
#include <cmath>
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
	Crates() : Stage{StageOptions(), 0}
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


TEST_CASE("Views of cost: the picture is the same once one has been on and off as with none")
{
	Crates stage;
	if (!stage.pRenderer)
		return;
	stage.Restart();
	stage.Frames(Stage::kLoaded);
	const TextureData before = stage.Shot();
	stage.At(DebugView::TexelsAMetre, 0.0);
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
