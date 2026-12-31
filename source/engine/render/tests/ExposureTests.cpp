#include <jettison/render/Exposure.h>

#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <numbers>
#include <stdexcept>
#include <string>
#include <vector>

#include <glm/ext/matrix_transform.hpp>
#include <glm/glm.hpp>
#include <glm/gtc/color_space.hpp>

#include <jettison/render/Clusters.h>
#include <jettison/render/IRenderer.h>
#include <jettison/scene/Components.h>
#include <jettison/scene/Scene.h>

#include "Stage.h"

// exposure.glsl compiled as C++, the source the passes run.
namespace ExposureGlsl
{
using namespace glm;
#include "exposure.glsl"
} // namespace ExposureGlsl

namespace Glsl = ExposureGlsl;

namespace Jettison::Render
{
namespace
{
using doctest::Approx;

Scene::LightComponent Lamp(float lumens, float inner, float outer)
{
	Scene::LightComponent lamp;
	lamp.lumens = lumens;
	lamp.range = 1000.0f;
	if (outer <= 0.0f)
		return lamp;
	lamp.type = Scene::LightType::Spot;
	lamp.innerConeAngle = inner;
	lamp.outerConeAngle = outer;
	return lamp;
}


// The exposure value a meter gives for a luminance.
float Metered(float nits)
{
	return Glsl::MeteredValue(std::log2(nits));
}


// A stage whose box is a glow seen against black, and whose scene has an exposure.
class ExposedStage : public Stage
{
  public:
	// Seen at 90 degrees, for what is metered is by its share of the view.
	explicit ExposedStage(const Scene::ExposureComponent &exposure) : Stage{StageOptions(), kLoaded}
	{
		if (!pRenderer)
			return;
		entt::registry &registry = scene.Registry();
		registry.get<Scene::CameraComponent>(camera).verticalFovDegrees = 90.0f;
		registry.emplace<Scene::ExposureComponent>(registry.create(), exposure);
	}

	// A flat glow that size about a place, facing the camera.
	entt::entity Glow(const glm::dvec3 &at, const glm::dvec3 &half, float nits)
	{
		const std::string path = "materials/glow-" + std::to_string(m_glows++) + ".material.yaml";
		Put("base/" + path,
		    "version: 1\nprogram: unlit\nparameters:\n  - {name: color, value: [1, 1, 1, " +
		        std::to_string(nits) + "]}\n");
		entt::registry &registry = scene.Registry();
		const entt::entity entity = registry.create();
		auto &mesh = registry.emplace<Scene::MeshComponent>(entity);
		mesh.shape = Scene::Shape::Box;
		mesh.material = path;
		registry.emplace<Scene::WorldTransformComponent>(entity).matrix =
		    glm::scale(glm::translate(glm::dmat4{1.0}, at), half);
		return entity;
	}

	float Shown() const
	{
		return pRenderer->GetFrameStats().exposureValue;
	}

  private:
	int m_glows{0};
};

// Adapting far enough either way for any light here.
constexpr Scene::ExposureComponent kAdapts{.value = 10.0f, .least = -4.0f, .most = 20.0f};

// Frames enough, at so long a step, for either speed to be all but done: ten seconds.
constexpr int kAdapted = 50;
constexpr double kStep = 0.2;

// And at one the exposure moves gradually by.
constexpr double kWalkStep = 1.0 / 15.0;
} // namespace


TEST_CASE("Exposure: a scene that gives none shows its white at a thousand nits")
{
	CHECK(ExposureOf(Scene::kDefaultExposureValue) * Glsl::kNitsPerWhite == Approx(1.0f).epsilon(1e-5));

	// One more is half as much light, and 15 is the sunny day's: a white card in full sun is near
	// white.
	CHECK(ExposureOf(9.0f) == Approx(2.0f * ExposureOf(10.0f)));
	const float card = 100'000.0f / std::numbers::pi_v<float>;
	CHECK(ExposureOf(15.0f) * card > 0.7f);
	CHECK(ExposureOf(15.0f) * card < 1.0f);

	// What is metered is shown at about a tenth of white.
	CHECK(ExposureOf(Metered(400.0f)) * 400.0f == Approx(0.125f / 1.2f).epsilon(1e-4));
}


TEST_CASE("Exposure: it closes on what is metered, sooner towards the brighter, and never past it")
{
	CHECK(Glsl::AdaptedValue(5.0f, 10.0f, 0.0f) == 5.0f);
	const float up = Glsl::AdaptedValue(5.0f, 10.0f, 0.25f) - 5.0f;
	const float down = 10.0f - Glsl::AdaptedValue(10.0f, 5.0f, 0.25f);
	CHECK(up > down);
	CHECK(down > 0.0f);
	CHECK(Glsl::AdaptedValue(5.0f, 10.0f, 1000.0f) == Approx(10.0f));

	// By the seconds alone, in however many steps.
	float value = 5.0f;
	for (int step = 0; step < 30; ++step)
		value = Glsl::AdaptedValue(value, 10.0f, 1.0f / 30.0f);
	CHECK(value == Approx(Glsl::AdaptedValue(5.0f, 10.0f, 1.0f)).epsilon(1e-5));
}


TEST_CASE("Exposure: the metering leaves out the darkest and the brightest shares and no others")
{
	// A hundred pixels over four bins.
	const std::vector<float> held{50.0f, 30.0f, 19.0f, 1.0f};
	std::vector<float> taken;
	float darker = 0.0f;
	for (const float bin : held)
	{
		taken.push_back(Glsl::MeteredShare(darker, bin, 100.0f));
		darker += bin;
	}
	CHECK(taken[0] == 0.0f);
	CHECK(taken[1] == Approx(10.0f));
	CHECK(taken[2] == Approx(18.0f));
	CHECK(taken[3] == 0.0f);

	for (const float nits : {0.01f, 1.0f, 250.0f, 1.0e5f})
	{
		const float middle = Glsl::MeterBinPower(Glsl::MeterBin(nits));
		CHECK(std::abs(middle - std::log2(nits)) <= 32.0f / 256.0f);
	}
	CHECK(Glsl::MeterBin(1.0e30f) == Glsl::kMeterBins - 1u);
	CHECK(Glsl::MeterWeight({0.5f, 0.5f}) == 8u);
	CHECK(Glsl::MeterWeight({0.0f, 1.0f}) == 1u);
}


TEST_CASE("Exposure: all the light a lamp sends out, over every way it sends it, is its lumens")
{
	const float turn = 2.0f * std::numbers::pi_v<float>;
	for (const auto &[inner, outer] : std::vector<std::pair<float, float>>{
	         {0.0f, 0.0f}, {0.0f, 0.785f}, {0.3f, 0.6f}, {0.02f, 0.05f}, {1.0f, turn / 4.0f}})
	{
		CAPTURE(outer);
		const Scene::LightComponent lamp = Lamp(1200.0f, inner, outer);
		const GpuLight packed = PackLight(lamp, glm::vec3{0.0f}, {0.0f, 0.0f, -1.0f});
		constexpr int kSteps = 200'000;
		const double reach = outer > 0.0f ? outer : std::numbers::pi;
		double lumens = 0.0;
		for (int step = 0; step < kSteps; ++step)
		{
			const double angle = reach * (step + 0.5) / kSteps;
			const glm::vec3 way{std::sin(angle), 0.0, -std::cos(angle)};
			const float falloff = SpotAttenuation(packed, way);
			lumens += double{packed.colorCandelas.a} * falloff * 2.0 * std::numbers::pi *
			          std::sin(angle) * (reach / kSteps);
		}
		CHECK(lumens == Approx(1200.0).epsilon(0.002));
	}
}


TEST_CASE("Exposure: a lamp of known lumens lights a card at a known distance to the lux it should")
{
	Stage stage{StageOptions(), Stage::kLoaded};
	if (!stage.pRenderer)
		return;
	stage.pRenderer->SetDebugView(DebugView::Linear);

	// A matt half-white card with no sheen, square to the lamp: it shows its lux by its albedo over pi.
	stage.Put(
	    "base/materials/card.material.yaml", "version: 1\nprogram: mesh\nparameters:\n"
	                                         "  - {name: baseColor, value: [0.5, 0.5, 0.5, 1]}\n"
	                                         "  - {name: metallicRoughness, value: [0, 1, 0, 0]}\n"
	                                         "  - {name: ior, value: [1, 0, 0, 0]}\n");
	entt::registry &registry = stage.scene.Registry();
	registry.get<Scene::MeshComponent>(stage.box).material = "materials/card.material.yaml";
	const entt::entity lamp = registry.create();
	registry.emplace<Scene::LightComponent>(lamp);

	// Three metres before the card's face, which is at z = 1.
	registry.emplace<Scene::WorldTransformComponent>(lamp).matrix =
	    glm::translate(glm::dmat4{1.0}, {0.0, 0.0, 4.0});
	const float pi = std::numbers::pi_v<float>;
	struct Case
	{
		Scene::LightComponent lamp;
		float lux;
	};

	// A bulb's lux are its lumens over the sphere it is in the middle of; a spot's of a hard-edged
	// cone, all but, are its lumens over the cap the cone cuts of that sphere.
	const std::vector<Case> cases{
	    {Lamp(100'000.0f, 0.0f, 0.0f), 100'000.0f / (4.0f * pi * 9.0f)},
	    {Lamp(12'000.0f, 0.4999f, 0.5f), 12'000.0f / (2.0f * pi * (1.0f - std::cos(0.5f)) * 9.0f)}};
	for (const Case &each : cases)
	{
		registry.get<Scene::LightComponent>(lamp) = each.lamp;
		stage.Frames(Stage::kSettled);
		const TextureData frame = stage.Shot();
		const float encoded =
		    static_cast<float>(Channel(frame, frame.width / 2, frame.height / 2, 0)) / 255.0f;
		const float shown = glm::convertSRGBToLinear(glm::vec3{encoded}).x;
		const float nits = shown / ExposureOf(Scene::kDefaultExposureValue);
		CHECK(nits * pi / 0.5f == Approx(each.lux).epsilon(0.02));
	}
}


TEST_CASE("Exposure: a frame after a hard change of it is the one that always had it")
{
	// The box is turned, so its edges are the history's: at the wrong exposure they would be as bright
	// as the box, or black, some sixty of the display's steps off one way and thirty the other. It is
	// shown dim, at a tenth of white, since the resolve weighs what is bright by how it is shown, and
	// so what it kept while it was shown brighter it kept by other weights.
	const float to = ExposureShowing(0.1f);
	Stage stage{StageOptions(), Stage::kLoaded};
	if (!stage.pRenderer)
		return;
	stage.scene.Registry().get<Scene::WorldTransformComponent>(stage.box).matrix =
	    glm::rotate(glm::dmat4{1.0}, 0.2, {0.0, 0.0, 1.0});
	std::vector<TextureData> frames;
	for (const float from : {to, to - 2.0f, to + 5.0f})
	{
		stage.pRenderer->SetExposure(from, 1.0f);
		stage.Restart();
		stage.Frames(Stage::kSettled);
		stage.pRenderer->SetExposure(to, 1.0f);
		frames.push_back(stage.Shot());
	}
	CHECK(Channel(frames[0], frames[0].width / 2, frames[0].height / 2, 0) > 60);
	CHECK(Difference(frames[1], frames[0]) <= 5);
	CHECK(Difference(frames[2], frames[0]) <= 5);
}


TEST_CASE("Exposure: a scene's is fixed unless its least is under its most, and a held one is over it")
{
	ExposedStage stage{{.value = 12.0f}};
	if (!stage.pRenderer)
		return;
	stage.Frames(20);
	CHECK(stage.Shown() == Approx(12.0f));

	stage.pRenderer->SetExposure(8.0f, 0.5f);
	stage.Frames(4);
	CHECK(stage.Shown() == Approx(10.0f));
	stage.pRenderer->SetExposure(8.0f, 1.0f);
	stage.Frames(4);
	CHECK(stage.Shown() == Approx(8.0f));
	stage.pRenderer->SetExposure(0.0f, 0.0f);
	stage.Frames(4);
	CHECK(stage.Shown() == Approx(12.0f));
	CHECK_THROWS_AS(stage.pRenderer->SetExposure(1000.0f, 1.0f), std::invalid_argument);
}


TEST_CASE("Exposure: a bright hull in black space, and a dark cabin about a bright windscreen")
{
	ExposedStage stage{kAdapts};
	if (!stage.pRenderer)
		return;

	// The stage's box alone, a hundredth of the frame at a thousand nits, is what is metered.
	stage.Frames(kAdapted, kStep);
	CHECK(std::abs(stage.Shown() - Metered(1000.0f)) < 0.15f);

	// A cabin of two nits round a windscreen that is a fifth of the view: the windscreen is.
	stage.scene.Registry().destroy(stage.box);
	stage.Glow({0.0, 0.0, -1.1}, {30.0, 30.0, 0.1}, 2.0f);
	stage.Glow({0.0, 0.0, -0.9}, {6.4, 3.6, 0.1}, 3000.0f);
	stage.Frames(kAdapted, kStep);
	CHECK(std::abs(stage.Shown() - Metered(3000.0f)) < 0.5f);
}


TEST_CASE("Exposure: from a bright window to a dark passage it adapts one way, the same in every run")
{
	// The camera moves from before one wall to before the other over two seconds, and is no leap at
	// either end.
	std::vector<std::vector<float>> runs;
	for (int run = 0; run < 2; ++run)
	{
		ExposedStage stage{kAdapts};
		if (!stage.pRenderer)
			return;
		entt::registry &registry = stage.scene.Registry();
		registry.destroy(stage.box);
		stage.Glow({0.0, 0.0, 0.0}, {30.0, 30.0, 0.1}, 4000.0f);
		stage.Glow({60.0, 0.0, 0.0}, {30.0, 30.0, 0.1}, 20.0f);
		stage.Frames(kAdapted, kStep);
		std::vector<float> &values = runs.emplace_back();
		CHECK(std::abs(stage.Shown() - Metered(4000.0f)) < 0.15f);
		constexpr int kWalk = 30;
		for (int frame = 0; frame < 5 * kWalk; ++frame)
		{
			registry.get<Scene::CameraComponent>(stage.camera).position.x =
			    60.0 * glm::smoothstep(0.0, 1.0, static_cast<double>(frame) / kWalk);
			stage.Frames(1, kWalkStep);
			values.push_back(stage.Shown());
		}
		CHECK(std::ranges::is_sorted(values, std::greater{}));
		CHECK(std::abs(values.back() - Metered(20.0f)) < 0.15f);

		// Gradually: no more a frame than the speed takes of what is left to go.
		float most = 0.0f;
		for (std::size_t frame = 1; frame < values.size(); ++frame)
			most = std::max(most, values[frame - 1] - values[frame]);
		CHECK(most < (values.front() - values.back()) * Glsl::kAdaptToDark * kWalkStep * 1.05);
	}
	CHECK(runs[0] == runs[1]);
}


TEST_CASE("Exposure: a shot starts at its own light's, brighter or darker, and one for an eye does not")
{
	ExposedStage stage{kAdapts};
	if (!stage.pRenderer)
		return;
	entt::registry &registry = stage.scene.Registry();
	registry.destroy(stage.box);
	struct Wall
	{
		double x;
		float nits;
	};
	constexpr Wall kBright{0.0, 4000.0f};
	constexpr Wall kDark{60.0, 20.0f};
	for (const Wall &wall : {kBright, kDark})
		stage.Glow({wall.x, 0.0, 0.0}, {30.0, 30.0, 0.1}, wall.nits);
	auto &player = registry.emplace<Scene::SequencePlayerComponent>(stage.camera);
	player.started = true;
	player.weight = 1.0f;
	player.verticalFovDegrees = 90.0f;
	const auto shot = [&](const Wall &wall)
	{
		player.pose.position = {wall.x, 0.0, Stage::kCameraDistance};
		player.cut = true;
		const TextureData first = stage.Shot();
		player.cut = false;
		return Channel(first, first.width / 2, first.height / 2, 0);
	};
	const auto settled = [&]
	{
		stage.Frames(kAdapted, kStep);
		const TextureData frame = stage.Shot();
		return Channel(frame, frame.width / 2, frame.height / 2, 0);
	};
	(void)shot(kBright);
	(void)settled();
	for (const Wall &wall : {kDark, kBright})
	{
		CAPTURE(wall.nits);
		const int first = shot(wall);
		stage.Frames(4);
		CHECK(std::abs(stage.Shown() - Metered(wall.nits)) < 0.15f);
		CHECK(std::abs(first - settled()) <= 1);
	}
	player.eyeAdapts = true;
	for (const Wall &wall : {kDark, kBright})
	{
		CAPTURE(wall.nits);
		const int first = shot(wall);
		stage.Frames(4);
		CHECK(std::abs(stage.Shown() - Metered(wall.nits)) > 3.0f);
		CHECK(std::abs(first - settled()) > 50);
	}
}


TEST_CASE("Exposure: nothing adapts while the clock is held")
{
	ExposedStage stage{kAdapts};
	if (!stage.pRenderer)
		return;
	stage.Frames(20, 0.0);
	const float held = stage.Shown();
	stage.Frames(20, 0.0);
	CHECK(stage.Shown() == held);
	stage.Frames(20, kStep);
	CHECK(stage.Shown() > held + 0.5f);
}
} // namespace Jettison::Render
