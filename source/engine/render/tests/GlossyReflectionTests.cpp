#include <doctest/doctest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <numbers>
#include <optional>
#include <string>
#include <vector>

#include <glm/ext/matrix_transform.hpp>
#include <glm/glm.hpp>
#include <glm/gtc/color_space.hpp>

#include <jettison/render/Screenshot.h>

#include "Stage.h"

// glossy.glsl compiled as C++, the source the lit programs and the passes run: it is written in the
// subset of GLSL that GLM accepts. A namespace of its own: the soft shadows' tests define the first of
// them too.
namespace GlossyGlsl
{
using namespace glm;
#include "soft_shadows.glsl"

#include "glossy.glsl"
} // namespace GlossyGlsl

namespace Glsl = GlossyGlsl;
using namespace Jettison;
using namespace Jettison::Render;

namespace
{
// How many times as rough as that they reach.
constexpr float kReach = 2.0f;

// What a material traces sharply to where it names nothing (reflectionRoughness).
constexpr float kLimit = 0.3f;

constexpr std::array<GlossyReflections, 2> kLevels{GlossyReflections::On, GlossyReflections::High};


// The rays a reference is the mean of: within 0.011 of white of what four times as many give.
constexpr int kManyRays = 4096;


// The middle of one of as many equal parts of the unit disc.
glm::vec2 EvenPlace(int index)
{
	const float radius = std::sqrt((static_cast<float>(index) + 0.5f) / static_cast<float>(kManyRays));
	const float angle = 2.39996323f * static_cast<float>(index);
	return radius * glm::vec2{std::cos(angle), std::sin(angle)};
}


struct Slab
{
	glm::dvec3 least{0.0};
	glm::dvec3 most{0.0};

	bool Met(const glm::dvec3 &from, const glm::dvec3 &direction) const
	{
		const glm::dvec3 a = (least - from) / direction;
		const glm::dvec3 b = (most - from) / direction;
		const glm::dvec3 near = glm::min(a, b);
		const glm::dvec3 far = glm::max(a, b);
		const double enters = std::max({near.x, near.y, near.z, 0.0});
		return enters <= std::min({far.x, far.y, far.z});
	}
};


// A rough mirror of a white metal, or of as much of one as is asked for, squarely before the camera,
// and glowing plates before it, each beginning so far right of the middle: what the mirror shows of one
// is left of where it is seen itself.
class MirrorStage : public Stage
{
  public:
	static constexpr std::array<double, 3> kRows{-1.9, 0.0, 1.9};
	static constexpr std::array<double, 3> kHeights{0.25, 1.0, 2.0};
	static constexpr double kEdge = 3.0;
	static constexpr glm::dvec3 kPlate{1.0, 0.8, 0.02};

	static PathSettings Paths(GlossyReflections level)
	{
		return {
		    .rayShadows = true,
		    .rayOcclusion = false,
		    .rayReflections = true,
		    .glossyReflections = level};
	}

	static RendererOptions Options(
	    GlossyReflections level = GlossyReflections::High,
	    std::uint32_t height = StageOptions().windowHeight)
	{
		RendererOptions options = StageOptions();
		options.windowHeight = height;
		options.ambientOcclusion = false;
		options.paths = Paths(level);
		return options;
	}

	// The frame's height for a case about the middle row alone.
	static constexpr std::uint32_t kMiddle = 180;

	explicit MirrorStage(std::uint32_t height = StageOptions().windowHeight)
	    : Stage{Options(GlossyReflections::High, height), kLoaded}
	{
		if (!pRenderer)
			return;
		if (!pRenderer->Paths().glossyReflections.enabled)
		{
			MESSAGE("Not run: " << pRenderer->Paths().glossyReflections.why);
			pRenderer.reset();
			return;
		}
		pRenderer->SetFadeInSeconds(0.0f);
		pRenderer->SetDebugView(DebugView::Linear);
	}

	struct Setting
	{
		float roughness{0.45f};
		float glow{1.0f};
		float metallic{1.0f};
	};

	// The mirror and the plates as they are to be, and so many frames of them with nothing before: a
	// renderer takes longer to make than those to draw, so a case has one for all of its settings.
	void Set(GlossyReflections level, const Setting &setting, int frames = kSettled)
	{
		const std::string number = std::to_string(m_settings++);
		const std::string mirror = "materials/mirror-" + number + ".material.yaml";
		const std::string glow = "materials/glow-" + number + ".material.yaml";
		Put("base/" + mirror, "version: 1\nprogram: mesh\nparameters:\n"
		                      "  - {name: baseColor, value: [1, 1, 1, 1]}\n"
		                      "  - {name: metallicRoughness, value: [" +
		                          std::to_string(setting.metallic) + ", " +
		                          std::to_string(setting.roughness) + ", 0, 0]}\n");
		const std::string light = std::to_string(setting.glow);
		Put("base/" + glow, "version: 1\nprogram: mesh\nparameters:\n"
		                    "  - {name: baseColor, value: [0, 0, 0, 1]}\n"
		                    "  - {name: metallicRoughness, value: [1, 1, 0, 0]}\n"
		                    "  - {name: emissive, value: [" +
		                        light + ", " + light + ", " + light + ", 1000]}\n");
		pRenderer->SetPaths(Paths(level));
		pRenderer->SetExposure(0.0f, 0.0f);
		PlaceBox(box, {0.0, 0.0, -0.1}, {15.0, 9.0, 0.1}, mirror);
		for (std::size_t plate = 0; plate < plates.size(); ++plate)
		{
			if (!scene.Registry().valid(plates[plate]))
				plates[plate] = scene.Registry().create();
			PlaceBox(plates[plate], PlatePlace(plate), kPlate, glow);
		}
		Frames(kLoaded);
		Restart();
		Frames(frames - 1);
	}

	static glm::dvec3 PlatePlace(std::size_t plate)
	{
		return {kEdge + kPlate.x, kRows[plate], kHeights[plate]};
	}

	void PlaceBox(
	    entt::entity entity, const glm::dvec3 &at, const glm::dvec3 &half, const std::string &material)
	{
		entt::registry &registry = scene.Registry();
		auto &mesh = registry.get_or_emplace<Scene::MeshComponent>(entity);
		mesh.shape = Scene::Shape::Box;
		mesh.material = material;
		registry.get_or_emplace<Scene::WorldTransformComponent>(entity).matrix =
		    glm::scale(glm::translate(glm::dmat4{1.0}, at), half);
	}

	static float LightAt(const TextureData &frame, std::uint32_t x, std::uint32_t y)
	{
		const float shown = static_cast<float>(Channel(frame, x, y, 0)) / 255.0f;
		return glm::convertSRGBToLinear(glm::vec3{shown}).x;
	}

	// The place on the wall a pixel shows, in metres from its middle.
	static glm::dvec3 PlaceOf(const TextureData &frame, std::uint32_t x, std::uint32_t y)
	{
		const double metres = kCameraDistance / kFocal;
		return {(x + 0.5 - frame.width * 0.5) * metres, (frame.height * 0.5 - y - 0.5) * metres, 0.0};
	}

	static std::uint32_t Column(const TextureData &frame, double x)
	{
		return static_cast<std::uint32_t>(frame.width * 0.5 + x * kFocal / kCameraDistance);
	}

	static std::uint32_t Row(const TextureData &frame, double y)
	{
		return static_cast<std::uint32_t>(frame.height * 0.5 - y * kFocal / kCameraDistance);
	}

	// What the wall shows there of slabs so placed, of what light they have, by many rays.
	static float Reference(const glm::dvec3 &place, float roughness, const std::vector<Slab> &slabs)
	{
		const glm::vec3 normal{0.0f, 0.0f, 1.0f};
		const glm::vec3 toViewer{glm::normalize(glm::dvec3{0.0, 0.0, kCameraDistance} - place)};
		const float alpha = roughness * roughness;
		float met = 0.0f;
		float whole = 0.0f;
		for (int ray = 0; ray < kManyRays; ++ray)
		{
			const glm::vec3 direction =
			    glm::reflect(-toViewer, Glsl::LobeNormal(normal, toViewer, alpha, EvenPlace(ray)));
			const float worth = Glsl::LobeWeight(direction.z, toViewer.z, alpha);
			whole += worth;
			const auto stops = [&](const Slab &slab) { return slab.Met(place, direction); };
			if (std::ranges::any_of(slabs, stops))
				met += worth;
		}
		return met / whole;
	}

	// Not there until the first setting.
	std::array<entt::entity, 3> plates{entt::null, entt::null, entt::null};

  private:
	int m_settings{0};
};
} // namespace


TEST_CASE("Glossy reflections: a lobe's rays are of its own shape, and worth what it hides of itself")
{
	// Against the lobe itself, summed over the whole hemisphere: the share of its light that comes from
	// beyond some lines across it, and how much of it there is.
	const glm::vec3 normal{0.0f, 0.0f, 1.0f};
	for (const float roughness : {0.25f, 0.45f, 0.6f})
		for (const float cosine : {0.95f, 0.6f, 0.25f})
		{
			CAPTURE(roughness);
			CAPTURE(cosine);
			const float alpha = roughness * roughness;
			const glm::vec3 toViewer{std::sqrt(1.0f - cosine * cosine), 0.0f, cosine};
			const std::array<glm::vec4, 4> lines{
			    glm::vec4{1.0f, 0.0f, 0.0f, -toViewer.x},
			    glm::vec4{1.0f, 0.0f, 0.0f, -toViewer.x - 0.2f}, glm::vec4{0.0f, 1.0f, 0.0f, 0.1f},
			    glm::vec4{0.0f, 0.0f, 1.0f, cosine + 0.05f}};
			const auto beyond = [&](const glm::vec3 &light)
			{
				glm::dvec4 is{0.0};
				for (int line = 0; line < 4; ++line)
				{
					const glm::vec4 &across = lines.at(static_cast<std::size_t>(line));
					is[line] = glm::dot(glm::vec3{across}, light) > across.w ? 1.0 : 0.0;
				}
				return is;
			};

			glm::dvec4 exact{0.0};
			double whole = 0.0;
			constexpr int kSteps = 1200;
			const auto smith = [&](double c)
			{ return 0.5 * (std::sqrt(1.0 + alpha * alpha * (1.0 - c * c) / (c * c)) - 1.0); };
			for (int ring = 0; ring < kSteps; ++ring)
				for (int turn = 0; turn < kSteps; ++turn)
				{
					// Even over the microsurface's normals, closer where the lobe is.
					const double u = (ring + 0.5) / kSteps;
					const double tilt = std::atan(double{alpha} * std::sqrt(u / (1.0 - u)));
					const double way = 2.0 * std::numbers::pi * (turn + 0.5) / kSteps;
					const glm::dvec3 half{
					    std::sin(tilt) * std::cos(way), std::sin(tilt) * std::sin(way), std::cos(tilt)};
					const double seen = glm::dot(half, glm::dvec3{toViewer});
					const glm::dvec3 light = 2.0 * seen * half - glm::dvec3{toViewer};
					if (seen <= 0.0 || light.z <= 0.0)
						continue;
					const double worth =
					    seen / (half.z * cosine * (1.0 + smith(cosine) + smith(light.z)));
					whole += worth;
					exact += worth * beyond(glm::vec3{light});
				}

			glm::dvec4 drawn{0.0};
			double worths = 0.0;
			for (int ray = 0; ray < kManyRays; ++ray)
			{
				const glm::vec3 half = Glsl::LobeNormal(normal, toViewer, alpha, EvenPlace(ray));
				CHECK(glm::length(half) == doctest::Approx(1.0f));
				const glm::vec3 light = glm::reflect(-toViewer, half);
				const float worth = Glsl::LobeWeight(light.z, cosine, alpha);
				worths += worth;
				drawn += double{worth} * beyond(light);
			}
			CHECK(
			    worths / kManyRays ==
			    doctest::Approx(whole / (double{kSteps} * kSteps)).epsilon(0.005));
			for (int line = 0; line < 4; ++line)
				CHECK(std::abs(drawn[line] / worths - exact[line] / whole) < 0.01);
		}
}


TEST_CASE("Glossy reflections: any few neighbours' rays are spread over the whole lobe")
{
	// The rays of every 8 by 8 pixels in a frame, by which eighth of the disc each is in.
	for (const glm::ivec2 corner : {glm::ivec2{0, 0}, glm::ivec2{8, 40}, glm::ivec2{1272, 704}})
		for (int turn = 0; turn < Glsl::kDiscPlaces; ++turn)
		{
			std::array<int, 8> met{};
			for (int y = 0; y < 8; ++y)
				for (int x = 0; x < 8; ++x)
				{
					const glm::vec2 place =
					    Glsl::DiscPlace(turn, Glsl::LobeShares(corner.x + x, corner.y + y));
					const float around =
					    std::atan2(place.y, place.x) * std::numbers::inv_pi_v<float> + 1.0f;
					const float out = glm::dot(place, place);
					++met.at(
					    static_cast<std::size_t>(
					        std::min(static_cast<int>(around * 2.0f), 3) + (out < 0.5f ? 0 : 4)));
				}
			CHECK(*std::ranges::min_element(met) >= 4);
			CHECK(*std::ranges::max_element(met) <= 12);
		}
}


TEST_CASE("Glossy reflections: they begin where a sharp ray is whole and end at the cube, with no step")
{
	CHECK(Glsl::LobeShare(Glsl::kMirroredWhole * kLimit, kLimit) == 0.0f);
	CHECK(Glsl::LobeShare(Glsl::kLobeWhole * kLimit, kLimit) == 1.0f);
	CHECK(Glsl::GlossyShare(Glsl::kGlossyWhole * kReach * kLimit, kLimit, kReach) == 1.0f);
	CHECK(Glsl::GlossyShare(kReach * kLimit, kLimit, kReach) == 0.0f);

	// A material that refuses the rays.
	CHECK(Glsl::GlossyShare(0.0f, 0.0f, kReach) == 0.0f);
	for (float roughness = 0.0f; roughness < 0.7f; roughness += 0.001f)
	{
		const float next = roughness + 0.001f;
		CHECK(std::abs(Glsl::LobeShare(next, kLimit) - Glsl::LobeShare(roughness, kLimit)) < 0.03f);
		CHECK(
		    std::abs(
		        Glsl::GlossyShare(next, kLimit, kReach) -
		        Glsl::GlossyShare(roughness, kLimit, kReach)) < 0.03f);
	}
}


TEST_CASE("Glossy reflections: what a pixel leaves of its ray, and a history of its surface, is kept")
{
	for (const glm::vec3 light :
	     {glm::vec3{0.0f}, glm::vec3{1.0f, 0.5f, 0.25f}, glm::vec3{0.001f, 0.0007f, 0.0009f},
	      glm::vec3{511.9f, 3.0f, 40.0f}, glm::vec3{60000.0f, 0.0f, 100.0f}})
	{
		const glm::vec3 kept = Glsl::UnpackLight(Glsl::PackLight(light));
		const float brightest = std::max({light.x, light.y, light.z});
		for (int channel = 0; channel < 3; ++channel)
			CHECK(std::abs(kept[channel] - light[channel]) <= brightest / 500.0f);
	}
	CHECK(Glsl::UnpackLight(Glsl::PackLight(glm::vec3{1e9f})).x == Glsl::kMostPackedLight);

	for (const glm::vec3 way :
	     {glm::vec3{0.0f, 0.0f, 1.0f}, glm::vec3{0.0f, 0.0f, -1.0f}, glm::vec3{1.0f, 0.0f, 0.0f},
	      glm::vec3{-0.3f, 0.5f, -0.8f}, glm::vec3{0.6f, -0.7f, 0.2f}, glm::vec3{-1.0f, -1.0f, -1.0f}})
	{
		const glm::vec3 normal = glm::normalize(way);
		const glm::uvec2 pixel = Glsl::PackGlossyPixel(normal, 0.35f, true, 0.7f, 0.004f);
		CHECK((pixel.x & Glsl::kGlossyShown) != 0u);
		CHECK((Glsl::PackGlossyPixel(normal, 1.0f, false, 1.0f, 0.0f).x & Glsl::kGlossyShown) == 0u);
		CHECK(Glsl::PixelRoughness(pixel) == doctest::Approx(0.35f).epsilon(0.02));
		CHECK(Glsl::PixelLobeShare(pixel) == doctest::Approx(0.7f).epsilon(0.001));
		CHECK(Glsl::PixelLift(pixel) == doctest::Approx(0.004f).epsilon(0.001));
		CHECK(Glsl::PixelLobe(pixel) == doctest::Approx(0.35f * std::sqrt(0.7f)).epsilon(0.02));
		CHECK(glm::dot(Glsl::PixelNormal(pixel), normal) > 0.99999f);
		const std::uint32_t surface = Glsl::PackGlossySurface(17.0f, 5.0f, 0.35f, normal);
		CHECK(Glsl::SurfaceAge(surface) == 17.0f);
		CHECK(Glsl::SurfaceDepth(surface) == doctest::Approx(5.0f).epsilon(0.006));
		CHECK(Glsl::SurfaceLobe(surface) == doctest::Approx(0.35f).epsilon(0.03));
		CHECK(glm::dot(Glsl::SurfaceNormal(surface), normal) > 0.994f);
		CHECK(
		    Glsl::AlikeLobes(0.35f, normal, Glsl::SurfaceLobe(surface), Glsl::SurfaceNormal(surface)) ==
		    1.0f);
	}

	// A lobe that is all but none is still one, and nothing at all is none.
	CHECK(Glsl::PackGlossyPixel({0.0f, 0.0f, 1.0f}, 0.2f, false, 1e-6f, 0.0f).y != 0u);
	CHECK(Glsl::ReachBehind(Glsl::ReachShare(3.0f, 5.0f), 5.0f) == doctest::Approx(3.0f));
	const glm::vec3 weight = Glsl::UnpackWeight(Glsl::PackWeight(glm::vec3{0.04f}));
	CHECK(weight.x == doctest::Approx(0.04f).epsilon(0.001));
}


TEST_CASE("Glossy reflections: another lobe's or another way's is not blended with a surface's own")
{
	const glm::vec3 ahead{0.0f, 0.0f, 1.0f};
	const auto leaning = [](float degrees)
	{ return glm::vec3{std::sin(glm::radians(degrees)), 0.0f, std::cos(glm::radians(degrees))}; };
	CHECK(Glsl::AlikeLobes(0.4f, ahead, 0.45f, leaning(8.0f)) == 1.0f);
	CHECK(Glsl::AlikeLobes(0.4f, ahead, 0.4f + Glsl::kOtherLobe, ahead) == doctest::Approx(0.0f));
	CHECK(Glsl::AlikeLobes(0.4f, ahead, 0.4f, leaning(35.0f)) == 0.0f);
}


TEST_CASE("Glossy reflections: chance costs a history nothing, and a change all of it")
{
	CHECK(Glsl::GlossyWorth(0.0f, 1.0f, 32.0f) == Glsl::kStillGlossyFrames);
	CHECK(Glsl::GlossyWorth(0.3f, 1.0f, 32.0f) == Glsl::kStillGlossyFrames);
	CHECK(Glsl::GlossyWorth(-0.8f, 1.0f, 32.0f) < 1.0f);

	// At the frame's edge the tiles read are the same few over again, and count for no more: at its
	// corner, by the squares of the reads' weights, fewer than two.
	const glm::vec2 tiles{240.0f, 135.0f};
	CHECK(Glsl::GlossyTilesTold(tiles * 0.5f, tiles) == Glsl::kGlossyTilesAbout);
	CHECK(Glsl::GlossyTilesTold({0.06f, 0.06f}, tiles) == doctest::Approx(1.84f).epsilon(0.05));
	CHECK(
	    Glsl::GlossyTilesTold(tiles - 0.06f, tiles) ==
	    doctest::Approx(Glsl::GlossyTilesTold({0.06f, 0.06f}, tiles)).epsilon(0.001));
	CHECK(Glsl::GlossyWorth(0.0f, 0.0f, 0.0f) == Glsl::kStillGlossyFrames);

	// The blur gives way as the noise does, to a share of the lobe's own width.
	CHECK(Glsl::GlossyNoise(1.0f, 0.0f, 1.0f) == 0.0f);
	CHECK(Glsl::GlossyNoise(1.0f, 1.0f, 1.0f) == 1.0f);
	CHECK(Glsl::GlossyNoise(1.0f, 1.0f, 0.0f) == 1.0f);
	CHECK(Glsl::GlossyNoise(1.0f, 0.2f, 32.0f) < Glsl::GlossyNoise(1.0f, 0.2f, 2.0f));
	CHECK(Glsl::GlossyBlurRadius(10.0f, 1.0f) == 10.0f);
	CHECK(Glsl::GlossyBlurRadius(10.0f, 0.0f) == 10.0f * Glsl::kSettledGlossyBlur);
	CHECK(Glsl::GlossyBlurRadius(1.0f, 0.0f) < 0.5f);

	// Across and then down it is round: as much at a distance along the diagonal as along an axis.
	for (const float off : {1.0f, 3.0f, 6.0f})
	{
		const float aside = off * std::numbers::sqrt2_v<float> * 0.5f;
		const float diagonal =
		    Glsl::GlossyBlurWeight(aside, 3.0f) * Glsl::GlossyBlurWeight(aside, 3.0f);
		CHECK(diagonal == doctest::Approx(Glsl::GlossyBlurWeight(off, 3.0f)).epsilon(0.001));
	}
	CHECK(Glsl::MostGlossyFrames(0.4f, glm::vec2{0.0f}) == Glsl::kStillGlossyFrames);
	CHECK(Glsl::MostGlossyFrames(0.4f, glm::vec2{9.0f, 0.0f}) == Glsl::kMovingGlossyFrames);
}


TEST_CASE("Glossy reflections: the frame of a cut has them")
{
	MirrorStage stage;
	if (!stage.pRenderer)
		return;
	stage.Set(GlossyReflections::On, {});
	stage.Frames(1);
	REQUIRE(stage.pRenderer->GetFrameStats().glossyReflections);
	entt::registry &registry = stage.scene.Registry();
	const Scene::CameraComponent other = registry.get<Scene::CameraComponent>(stage.camera);
	SUBCASE("to a place near")
	{
		registry.get<Scene::CameraComponent>(stage.camera).position.x += 2.0;
	}
	SUBCASE("to another camera")
	{
		registry.remove<Scene::CameraComponent>(stage.camera);
		registry.emplace<Scene::CameraComponent>(registry.create(), other);
	}
	stage.Frames(1);
	CHECK(stage.pRenderer->GetFrameStats().glossyReflections);
}


TEST_CASE("Glossy reflections: a rough mirror shows what many rays do, sharper the nearer it is")
{
	MirrorStage stage;
	if (!stage.pRenderer)
		return;
	for (const GlossyReflections level : kLevels)
		for (const float roughness : {0.3f, 0.45f})
		{
			CAPTURE(level == GlossyReflections::On);
			CAPTURE(roughness);
			stage.Set(level, {.roughness = roughness});
			const TextureData frame = stage.Shot();
			CHECK(stage.pRenderer->GetFrameStats().glossyReflections);
			std::vector<Slab> slabs;
			for (std::size_t plate = 0; plate < stage.plates.size(); ++plate)
				slabs.push_back(
				    {MirrorStage::PlatePlace(plate) - MirrorStage::kPlate,
				     MirrorStage::PlatePlace(plate) + MirrorStage::kPlate});
			std::array<double, 3> widths{};
			std::array<double, 3> wide{};
			for (std::size_t plate = 0; plate < stage.plates.size(); ++plate)
			{
				CAPTURE(plate);

				// Through the middle of what is seen of it in the mirror, as far behind that as it is
				// before.
				const double height = MirrorStage::kHeights[plate];
				const std::uint32_t row = MirrorStage::Row(
				    frame, MirrorStage::kRows[plate] * Stage::kCameraDistance /
				               (Stage::kCameraDistance + height));

				// Up to where the plate itself is seen, less a pixel for its edge.
				const double near = Stage::kCameraDistance - height - MirrorStage::kPlate.z;
				const std::uint32_t end =
				    MirrorStage::Column(frame, MirrorStage::kEdge * Stage::kCameraDistance / near) - 2;
				double drawn = 0.0;
				double reference = 0.0;
				double most = 0.0;
				for (std::uint32_t x = MirrorStage::Column(frame, 0.0); x < end; ++x)
				{
					const float is = MirrorStage::LightAt(frame, x, row);
					const float should =
					    MirrorStage::Reference(MirrorStage::PlaceOf(frame, x, row), roughness, slabs);
					drawn += is;
					reference += should;
					most = std::max(most, std::abs(double{is} - should));
					widths[plate] += is > 0.1f && is < 0.5f ? 1.0 : 0.0;
					wide[plate] += should > 0.1f && should < 0.5f ? 1.0 : 0.0;
				}

				// The nearest's edge is a few pixels wide, less than its blur.
				CHECK(drawn / reference == doctest::Approx(1.0).epsilon(plate == 0 ? 0.08 : 0.03));
				CHECK(most < (plate == 0 ? 0.25 : 0.07));
				CHECK(widths[plate] >= wide[plate] - 1.0);
				CHECK(widths[plate] < wide[plate] + 8.0);
			}
			CHECK(widths[0] < widths[1]);
			CHECK(widths[1] < widths[2]);
		}
}


TEST_CASE("Glossy reflections of a light: a small bright thing is no sparks, and its light is not lost")
{
	// Ten times the display's white, and a tenth as wide and high as the others.
	constexpr float kGlow = 10.0f;
	constexpr float kRoughness = 0.45f;
	constexpr glm::dvec3 kSmall{0.1, 0.1, 0.02};
	MirrorStage stage;
	if (!stage.pRenderer)
		return;
	for (const GlossyReflections level : kLevels)
	{
		CAPTURE(level == GlossyReflections::On);
		stage.Set(level, {.roughness = kRoughness, .glow = kGlow}, 1);
		const glm::dvec3 at{1.0, 0.0, 2.0};
		for (std::size_t plate = 1; plate < stage.plates.size(); ++plate)
			stage.scene.Registry().destroy(stage.plates[plate]);
		stage.PlaceBox(
		    stage.plates[0], at, kSmall,
		    stage.scene.Registry().get<Scene::MeshComponent>(stage.plates[0]).material);
		stage.Frames(4 * Stage::kSettled);
		const TextureData frame = stage.Shot();
		const std::uint32_t row = MirrorStage::Row(frame, 0.0);
		const double near = Stage::kCameraDistance - at.z - kSmall.z;
		const std::uint32_t end =
		    MirrorStage::Column(frame, (at.x - kSmall.x) * Stage::kCameraDistance / near) - 2;
		const auto lit = [&](std::uint32_t x, std::uint32_t y)
		{
			const std::vector<Slab> small{{at - kSmall, at + kSmall}};
			return kGlow * MirrorStage::Reference(MirrorStage::PlaceOf(frame, x, y), kRoughness, small);
		};
		double drawn = 0.0;
		double reference = 0.0;
		double most = 0.0;
		double step = 0.0;
		for (std::uint32_t x = MirrorStage::Column(frame, -1.0); x < end; ++x)
		{
			const float is = MirrorStage::LightAt(frame, x, row);
			const float should = lit(x, row);
			drawn += is;
			reference += should;
			most = std::max(most, std::abs(double{is} - should));
			step = std::max(step, double{std::abs(is - MirrorStage::LightAt(frame, x + 1, row))});
		}

		// And over the whole of its image.
		double all = 0.0;
		double many = 0.0;
		for (std::uint32_t y = row - 160; y <= row + 160; y += 8)
			for (std::uint32_t x = MirrorStage::Column(frame, -1.0); x < end; x += 4)
			{
				all += MirrorStage::LightAt(frame, x, y);
				many += lit(x, y);
			}
		CHECK(all / many == doctest::Approx(1.0).epsilon(0.05));
		CHECK(drawn / reference == doctest::Approx(1.0).epsilon(0.05));
		CHECK(most < 0.05);
		CHECK(step < 0.02);

		// Taken away, its light is gone as soon as chance allows: most of what it lit is met by few
		// rays.
		stage.scene.Registry().destroy(stage.plates[0]);
		stage.Frames(15);
		const TextureData gone = stage.Shot();
		float left = 0.0f;
		for (std::uint32_t y = row - 160; y <= row + 160; ++y)
			for (std::uint32_t x = MirrorStage::Column(frame, -1.0); x < end; ++x)
				left = std::max(left, MirrorStage::LightAt(gone, x, y));
		CHECK(left < 0.02f);
	}
}


TEST_CASE("Glossy reflections over time: a still scene's are still")
{
	MirrorStage stage;
	if (!stage.pRenderer)
		return;
	for (const GlossyReflections level : kLevels)
	{
		CAPTURE(level == GlossyReflections::On);
		stage.Set(level, {});
		const TextureData settled = stage.Shot();
		const TextureData next = stage.Shot();
		stage.Frames(12);
		const TextureData later = stage.Shot();
		const auto most = [&](const TextureData &other)
		{
			// Left of the plates, whose own edges are the anti-aliasing's to steady.
			float off = 0.0f;
			for (std::uint32_t y = 0; y < settled.height; ++y)
				for (std::uint32_t x = 0; x < MirrorStage::Column(settled, MirrorStage::kEdge); ++x)
					off = std::max(
					    off,
					    std::abs(
					        MirrorStage::LightAt(settled, x, y) - MirrorStage::LightAt(other, x, y)));
			return off;
		};
		CHECK(most(next) < 0.02f);
		CHECK(most(later) < 0.04f);
	}
}


TEST_CASE("Glossy reflections over time: what has moved on is gone from the mirror, and is where it is")
{
	MirrorStage stage{MirrorStage::kMiddle};
	if (!stage.pRenderer)
		return;
	for (const GlossyReflections level : kLevels)
	{
		CAPTURE(level == GlossyReflections::On);
		stage.Set(level, {}, 1);

		// The others' light would be where this one's was.
		stage.scene.Registry().destroy(stage.plates[0]);
		stage.scene.Registry().destroy(stage.plates[2]);
		stage.Frames(Stage::kSettled);
		const auto place = [&](double x, double y)
		{
			stage.scene.Registry().get<Scene::WorldTransformComponent>(stage.plates[1]).matrix[3] =
			    glm::dvec4{x, y, MirrorStage::kHeights[1], 1.0};
		};
		const auto light = [](const TextureData &frame, double x)
		{
			return MirrorStage::LightAt(
			    frame, MirrorStage::Column(frame, x), MirrorStage::Row(frame, 0.0));
		};
		const double shown = (MirrorStage::kEdge + 0.2) * Stage::kCameraDistance /
		                     (Stage::kCameraDistance + MirrorStage::kHeights[1]);
		const float before = light(stage.Shot(), shown);
		CHECK(before > 0.5f);
		place(-MirrorStage::kEdge - MirrorStage::kPlate.x, 0.0);
		for (int frames = 1; frames <= 16; frames *= 2)
		{
			stage.Frames(frames == 1 ? 0 : frames / 2 - 1);
			const TextureData frame = stage.Shot();
			if (frames == 8)
			{
				CHECK(light(frame, shown) < 0.03f);
				CHECK(light(frame, -shown) == doctest::Approx(before).epsilon(0.1));
			}
		}
	}
}


TEST_CASE("Glossy reflections over time: a mirror passed by shows what it does to a camera that stays")
{
	MirrorStage stage{MirrorStage::kMiddle};
	if (!stage.pRenderer)
		return;
	for (const GlossyReflections level : kLevels)
	{
		CAPTURE(level == GlossyReflections::On);
		stage.Set(level, {});
		auto &camera = stage.scene.Registry().get<Scene::CameraComponent>(stage.camera);
		const TextureData never = stage.Shot();
		constexpr int kSteps = 24;
		for (int step = kSteps; step >= 0; --step)
		{
			camera.position.x = -0.03 * step;
			if (step > 0)
				stage.Frames(1);
		}
		const TextureData passing = stage.Shot();
		stage.Frames(Stage::kSettled);
		const TextureData still = stage.Shot();
		const std::uint32_t row = MirrorStage::Row(still, 0.0);
		float most = 0.0f;
		const double height = MirrorStage::kHeights[1];
		const double edge =
		    MirrorStage::kEdge * Stage::kCameraDistance / (Stage::kCameraDistance - height);
		const std::uint32_t end = MirrorStage::Column(still, edge) - 4;
		for (std::uint32_t x = MirrorStage::Column(still, 0.0); x < end; ++x)
		{
			const float was = MirrorStage::LightAt(passing, x, row);
			most = std::max(most, std::abs(was - MirrorStage::LightAt(still, x, row)));
		}
		CHECK(most < 0.08f);

		// And what it did before the camera moved, all over it: where a history had nothing behind it
		// there is none, and nothing of one is left.
		float kept = 0.0f;
		for (std::uint32_t y = 0; y < still.height; ++y)
			for (std::uint32_t x = 0; x < end; ++x)
				kept = std::max(
				    kept,
				    std::abs(MirrorStage::LightAt(still, x, y) - MirrorStage::LightAt(never, x, y)));
		CHECK(kept < 0.08f);
	}
}


TEST_CASE(
    "Glossy reflections over time: a change of level shows the same at once, not the other's history")
{
	MirrorStage stage{MirrorStage::kMiddle};
	if (!stage.pRenderer)
		return;
	stage.Set(GlossyReflections::High, {});
	TextureData before = stage.Shot();
	for (const GlossyReflections level : {GlossyReflections::On, GlossyReflections::High})
	{
		stage.pRenderer->SetPaths(MirrorStage::Paths(level));
		const TextureData after = stage.Shot();
		const std::uint32_t row = MirrorStage::Row(after, 0.0);
		float most = 0.0f;
		for (std::uint32_t x = 0; x < MirrorStage::Column(after, MirrorStage::kEdge); ++x)
			most = std::max(
			    most,
			    std::abs(MirrorStage::LightAt(before, x, row) - MirrorStage::LightAt(after, x, row)));
		CHECK(most < 0.15f);
		stage.Frames(Stage::kSettled);
		before = stage.Shot();
	}
}


TEST_CASE("Glossy reflections: a frame with no history has none, and so has every frame without them")
{
	MirrorStage stage{MirrorStage::kMiddle};
	if (!stage.pRenderer)
		return;
	stage.Set(GlossyReflections::High, {});

	// The clock held, a frame has no history.
	const TextureData glossy = stage.Shot();
	const TextureData first = stage.Shot(0.0);
	CHECK_FALSE(stage.pRenderer->GetFrameStats().glossyReflections);
	stage.pRenderer->SetPaths(MirrorStage::Paths(GlossyReflections::Off));
	CHECK_FALSE(stage.pRenderer->Paths().glossyReflections.enabled);
	const TextureData sharp = stage.Shot(0.0);
	CHECK(Difference(first, sharp) == 0);
	CHECK(Difference(glossy, sharp) > 0);
}


TEST_CASE("Glossy reflections: a mirror sharp enough for one ray, and one past the end, have none")
{
	MirrorStage stage{MirrorStage::kMiddle};
	if (!stage.pRenderer)
		return;

	// The roughest of them is the roughness a lobe begins to spread from itself.
	for (const float roughness : {0.1f, Glsl::kMirroredWhole * kLimit, 0.6f})
	{
		CAPTURE(roughness);
		std::array<TextureData, 2> frames;
		for (const GlossyReflections level : {GlossyReflections::Off, GlossyReflections::High})
		{
			const bool glossy = level != GlossyReflections::Off;
			stage.Set(level, {.roughness = roughness});
			frames.at(glossy ? 1 : 0) = stage.Shot();

			// Past the end not a pass is run for it.
			CHECK(stage.pRenderer->GetFrameStats().glossyReflections == (glossy && roughness < 0.6f));
		}
		CHECK(Difference(frames[0], frames[1]) == 0);
	}
}


TEST_CASE("Glossy reflections over time: what keeps moving leaves no trail")
{
	// A plate that slides by a tenth of a metre a frame, and what is left of its light where it has
	// passed: more than there is once it has stood where it is now, for what the mirror is off by
	// itself is another test's. The bounds hold for the turn it stops on, of the four a ray at `on`
	// has: on two of the others it leaves up to 0.11 of white there, and up to 0.054 at `high`.
	constexpr double kSlide = 0.1;
	constexpr int kSlides = 20;
	constexpr double kStops = -4.3;
	MirrorStage stage{MirrorStage::kMiddle};
	if (!stage.pRenderer)
		return;
	for (const GlossyReflections level : kLevels)
		for (const float roughness : {0.3f, 0.45f})
		{
			CAPTURE(level == GlossyReflections::On);
			CAPTURE(roughness);
			stage.Set(level, {.roughness = roughness});
			glm::dvec3 at{0.0, MirrorStage::kRows[1], MirrorStage::kHeights[1]};
			TextureData sliding;
			for (int left = kSlides; left >= 0; --left)
			{
				at.x = kStops + kSlide * left;
				stage.scene.Registry().get<Scene::WorldTransformComponent>(stage.plates[1]).matrix[3] =
				    glm::dvec4{at, 1.0};
				if (left > 0)
					stage.Frames(1);
				else
					sliding = stage.Shot();
			}
			stage.Frames(Stage::kSettled);
			const TextureData stood = stage.Shot();

			// From where the plate itself is seen, less a few pixels for its edge.
			const double near = Stage::kCameraDistance - at.z - MirrorStage::kPlate.z;
			const std::uint32_t from =
			    MirrorStage::Column(
			        stood, (at.x + MirrorStage::kPlate.x) * Stage::kCameraDistance / near) +
			    4;
			const std::uint32_t end = MirrorStage::Column(stood, 0.0);

			// A trail is the same all along the plate's edge, and noise is not.
			const std::uint32_t top = MirrorStage::Row(stood, 0.6);
			const std::uint32_t bottom = MirrorStage::Row(stood, -0.6);
			double trail = 0.0;
			float most = 0.0f;
			for (std::uint32_t x = from; x < end; ++x)
			{
				double over = 0.0;
				for (std::uint32_t y = top; y < bottom; ++y)
				{
					const float left =
					    MirrorStage::LightAt(sliding, x, y) - MirrorStage::LightAt(stood, x, y);
					over += left;
					most = std::max(most, left);
				}
				trail = std::max(trail, over / (bottom - top));
			}
			const float limit = level == GlossyReflections::On ? 0.08f : 0.05f;
			CHECK(trail < limit);
			CHECK(most < 2.0f * limit);
		}
}


TEST_CASE(
    "Glossy reflections of a light: the sun in a polished floor, seen in a rough mirror, does not come "
    "and go")
{
	// The sun behind the camera and high, so dim that nothing is past white: few of the mirror's rays
	// find its highlight in the floor.
	constexpr float kSun = 300.0f;
	MirrorStage stage;
	if (!stage.pRenderer)
		return;
	entt::registry &registry = stage.scene.Registry();
	stage.Put(
	    "base/materials/polished.material.yaml",
	    "version: 1\nprogram: mesh\nparameters:\n"
	    "  - {name: baseColor, value: [0.5, 0.5, 0.5, 1]}\n"
	    "  - {name: metallicRoughness, value: [1, 0.15, 0, 0]}\n");
	stage.PlaceBox(
	    registry.create(), {0.0, -2.5, 4.0}, {15.0, 0.1, 4.0}, "materials/polished.material.yaml");
	const entt::entity sun = registry.create();
	registry.emplace<Scene::SunComponent>(sun, Scene::SunComponent{.lux = kSun});
	registry.emplace<Scene::WorldTransformComponent>(sun).matrix =
	    glm::translate(glm::dmat4{1.0}, glm::dvec3{0.0, 5.2e10, 8.0e10});
	for (const GlossyReflections level : kLevels)
	{
		CAPTURE(level == GlossyReflections::On);
		stage.Set(level, {}, 1);
		registry.destroy(stage.plates.begin(), stage.plates.end());
		stage.Frames(Stage::kSettled);

		TextureData last = stage.Shot();
		const std::uint32_t top = MirrorStage::Row(last, 0.0);
		const std::uint32_t bottom = MirrorStage::Row(last, -2.1);
		const std::uint32_t from = MirrorStage::Column(last, -4.0);
		const std::uint32_t end = MirrorStage::Column(last, 4.0);
		int most = 0;
		double light = 0.0;
		for (int frame = 0; frame < 12; ++frame)
		{
			const TextureData next = stage.Shot();
			for (std::uint32_t y = top; y < bottom; ++y)
				for (std::uint32_t x = from; x < end; ++x)
				{
					most = std::max(most, std::abs(Channel(next, x, y, 1) - Channel(last, x, y, 1)));
					light += MirrorStage::LightAt(next, x, y);
				}
			last = next;
		}
		light /= 12.0 * (bottom - top) * (end - from);
		CHECK(most < 3);
		CHECK(light > 0.065);
	}
}


TEST_CASE("Glossy reflections: a mirror a little too rough for one ray shows what one ray did")
{
	MirrorStage stage{MirrorStage::kMiddle};
	if (!stage.pRenderer)
		return;

	// Just past the roughness a lobe begins to spread from, the middle of a plate is as bright in the
	// mirror by the rays of its lobe as by the sharp one.
	std::array<float, 2> lights{};
	for (const GlossyReflections level : {GlossyReflections::Off, GlossyReflections::High})
	{
		stage.Set(level, {.roughness = 0.16f});
		const TextureData frame = stage.Shot();
		const double shown = (MirrorStage::kEdge + 0.2) * Stage::kCameraDistance /
		                     (Stage::kCameraDistance + MirrorStage::kHeights[1]);
		lights.at(level == GlossyReflections::Off ? 0 : 1) = MirrorStage::LightAt(
		    frame, MirrorStage::Column(frame, shown), MirrorStage::Row(frame, 0.0));
	}
	CHECK(lights[0] > 0.5f);
	CHECK(lights[1] == doctest::Approx(lights[0]).epsilon(0.1));
}


TEST_CASE("Glossy reflections: a strip a pixel wide has no light but its own")
{
	// A ray for two pixels by two: a texel is of one pixel of its square in a frame, and a strip a
	// pixel wide is that pixel in one frame of two. The strips mirror nothing, on a frame of an odd
	// size, and there is a bright plate where half their places are: where a texel no pass drew into
	// was read from.
	RendererOptions options = MirrorStage::Options(GlossyReflections::On);
	options.windowWidth = 641;
	options.windowHeight = 361;
	Stage stage{options, Stage::kLoaded};
	if (!stage.pRenderer)
		return;
	if (!stage.pRenderer->Paths().glossyReflections.enabled)
	{
		MESSAGE("Not run: " << stage.pRenderer->Paths().glossyReflections.why);
		return;
	}
	stage.Put(
	    "base/materials/mirror.material.yaml",
	    "version: 1\nprogram: mesh\nparameters:\n"
	    "  - {name: baseColor, value: [1, 1, 1, 1]}\n"
	    "  - {name: metallicRoughness, value: [1, 0.3, 0, 0]}\n");
	stage.pRenderer->SetFadeInSeconds(0.0f);
	stage.pRenderer->SetDebugView(DebugView::Linear);

	// In pixels, from the frame's left and top.
	const double metres = Stage::kCameraDistance / Stage::kFocal;
	const auto place = [&](entt::entity entity, double left, double top, double width, double height,
	                       const char *material)
	{
		entt::registry &registry = stage.scene.Registry();
		auto &mesh = registry.get_or_emplace<Scene::MeshComponent>(entity);
		mesh.shape = Scene::Shape::Box;
		mesh.material = material;
		const glm::dvec3 at{
		    (left + 0.5 * width - 0.5 * options.windowWidth) * metres,
		    (0.5 * options.windowHeight - top - 0.5 * height) * metres, 0.0};
		registry.get_or_emplace<Scene::WorldTransformComponent>(entity).matrix = glm::scale(
		    glm::translate(glm::dmat4{1.0}, at), {0.5 * width * metres, 0.5 * height * metres, 0.01});
	};
	place(stage.box, 190.0, 90.0, 140.0, 100.0, "materials/lit.material.yaml");

	// Down and across, on an even and an odd pixel each, and on the last, which is alone in its square.
	for (const double column : {500.0, 503.0, 640.0})
		place(
		    stage.scene.Registry().create(), column, 220.0, 1.0, 120.0,
		    "materials/mirror.material.yaml");
	for (const double row : {300.0, 303.0, 360.0})
		place(
		    stage.scene.Registry().create(), 420.0, row, 200.0, 1.0, "materials/mirror.material.yaml");
	stage.Frames(Stage::kSettled);
	float most = 0.0f;
	for (int shot = 0; shot < 8; ++shot)
	{
		const TextureData frame = stage.Shot();
		for (std::uint32_t y = 200; y < frame.height; ++y)
			for (std::uint32_t x = 400; x < frame.width; ++x)
				most = std::max(most, MirrorStage::LightAt(frame, x, y));
	}
	CHECK(stage.pRenderer->GetFrameStats().glossyReflections);
	CHECK(most < 0.05f);
}


TEST_CASE("Exposure: a glossy reflection a frame after a hard change is the one that always had it")
{
	// Dim, for the resolve's weights to be alike before and after (Exposure's own test of it).
	MirrorStage stage{MirrorStage::kMiddle};
	if (!stage.pRenderer)
		return;
	for (const GlossyReflections level : kLevels)
	{
		CAPTURE(level == GlossyReflections::On);
		std::vector<TextureData> frames;
		for (const float before : {1.0f, 1.0f / 8.0f, 4.0f})
		{
			stage.Set(level, {.roughness = 0.4f, .glow = 0.1f}, 1);
			stage.pRenderer->SetExposure(ExposureShowing(before), 1.0f);
			stage.Frames(Stage::kSettled);
			stage.pRenderer->SetExposure(ExposureShowing(1.0f), 1.0f);
			frames.push_back(stage.Shot());
			CHECK(stage.pRenderer->GetFrameStats().glossyReflections);
		}
		CHECK(Difference(frames[1], frames[0]) <= 5);
		CHECK(Difference(frames[2], frames[0]) <= 5);
	}
}


TEST_CASE("Exposure: a change leaves no light in a glossy reflection that the new one has not")
{
	MirrorStage stage{MirrorStage::kMiddle};
	if (!stage.pRenderer)
		return;
	const auto light = [](const TextureData &frame, double x)
	{
		return MirrorStage::LightAt(frame, MirrorStage::Column(frame, x), MirrorStage::Row(frame, 0.0));
	};

	for (const GlossyReflections level : kLevels)
	{
		CAPTURE(level == GlossyReflections::On);

		// Four times brighter, a plate's light is over what a ray may bring, and so is the history of
		// it: the frame after shows what frames enough at that exposure do, deep in the plate's
		// reflection in a mirror that is no metal, which shows little enough of it for the display to
		// tell.
		{
			constexpr double kDeep = 3.3;
			stage.Set(level, {.roughness = 0.3f, .glow = 8.0f, .metallic = 0.0f});
			stage.pRenderer->SetExposure(ExposureShowing(4.0f), 1.0f);
			const float jumped = light(stage.Shot(), kDeep);
			stage.Frames(Stage::kSettled);
			const float settled = light(stage.Shot(), kDeep);
			CHECK(settled > 0.2f);
			CHECK(settled < 0.9f);
			CHECK(jumped == doctest::Approx(settled).epsilon(0.1));
		}

		// Sixteen times darker as a plate moves on, what its rays differed by is told in the new
		// whites: two frames later it is gone from where it was.
		stage.Set(level, {.glow = 16.0f});
		const double shown = (MirrorStage::kEdge + 0.2) * Stage::kCameraDistance /
		                     (Stage::kCameraDistance + MirrorStage::kHeights[1]);
		CHECK(light(stage.Shot(), shown) > 0.5f);
		stage.scene.Registry().get<Scene::WorldTransformComponent>(stage.plates[1]).matrix[3] =
		    glm::dvec4{-MirrorStage::kEdge - MirrorStage::kPlate.x, 0.0, MirrorStage::kHeights[1], 1.0};
		stage.pRenderer->SetExposure(ExposureShowing(1.0f / 16.0f), 1.0f);
		stage.Frames(1);
		CHECK(light(stage.Shot(), shown) < 0.05f);
	}
}


TEST_CASE(
    "Glossy reflections of a light: a lamp's fitting is mirrored once, and what is no lamp's still is")
{
	MirrorStage stage{MirrorStage::kMiddle};
	if (!stage.pRenderer)
		return;
	constexpr float kGlow = 0.4f;
	constexpr double kFront = 0.021;
	entt::registry &registry = stage.scene.Registry();
	const entt::entity lamp = registry.create();
	const glm::dvec3 face = MirrorStage::PlatePlace(1) - glm::dvec3{0.0, 0.0, kFront};
	registry.emplace<Scene::WorldTransformComponent>(lamp);
	const auto shine = [&](const glm::dvec3 &at)
	{
		registry.get<Scene::WorldTransformComponent>(lamp).matrix = glm::translate(glm::dmat4{1.0}, at);
	};

	// As bright as the plate, whose face towards the mirror it is.
	Scene::LightComponent light;
	light.shape = Scene::LightShape::Panel;
	light.length = static_cast<float>(2.0 * MirrorStage::kPlate.x);
	light.width = static_cast<float>(2.0 * MirrorStage::kPlate.y);
	light.range = 1000.0f;
	light.lumens = std::numbers::pi_v<float> * 1000.0f * kGlow * light.length * light.width;

	// By a sharp ray, and by a lobe's.
	for (const float roughness : {0.1f, 0.4f})
	{
		CAPTURE(roughness);
		stage.Set(GlossyReflections::High, {.roughness = roughness, .glow = kGlow});
		registry.destroy(stage.plates[0]);
		registry.destroy(stage.plates[2]);
		const auto mirrored = [&]
		{
			stage.Frames(Stage::kSettled);
			const TextureData frame = stage.Shot();
			const std::uint32_t row = MirrorStage::Row(frame, 0.0);
			float sum = 0.0f;
			for (std::uint32_t x = MirrorStage::Column(frame, 2.2); x < MirrorStage::Column(frame, 3.0);
			     ++x)
				sum += MirrorStage::LightAt(frame, x, row);
			return sum;
		};
		const float plate = mirrored();
		CHECK(plate > 1.0f);

		// A lamp elsewhere leaves the plate its reflection, but for what little of its own light is
		// there.
		registry.emplace_or_replace<Scene::LightComponent>(lamp, light);
		shine(face + glm::dvec3{0.0, 60.0, 0.0});
		CHECK(mirrored() == doctest::Approx(plate).epsilon(0.03));
		shine(face);
		const float both = mirrored();
		registry.remove<Scene::MeshComponent>(stage.plates[1]);
		const float highlight = mirrored();
		CHECK(both == doctest::Approx(highlight).epsilon(0.03));
		CHECK(both == doctest::Approx(plate).epsilon(0.1));
		registry.remove<Scene::LightComponent>(lamp);
	}

	// Its middle hidden from the mirror, by which its light is shadowed there, and not its near end:
	// the end is mirrored as if there were no lamp.
	stage.Put(
	    "base/materials/dark.material.yaml", "version: 1\nprogram: mesh\nparameters:\n"
	                                         "  - {name: baseColor, value: [0, 0, 0, 1]}\n"
	                                         "  - {name: metallicRoughness, value: [1, 1, 0, 0]}\n");
	stage.PlaceBox(
	    registry.create(), {3.44, 0.0, 0.6}, {0.25, 0.8, 0.02}, "materials/dark.material.yaml");
	stage.Set(GlossyReflections::High, {.roughness = 0.1f, .glow = kGlow});
	const auto end = [&]
	{
		stage.Frames(Stage::kSettled);
		const TextureData frame = stage.Shot();
		return MirrorStage::LightAt(
		    frame, MirrorStage::Column(frame, 2.85), MirrorStage::Row(frame, 0.0));
	};
	const float alone = end();
	CHECK(alone > 0.8f * kGlow);
	light.castsShadows = true;
	registry.emplace_or_replace<Scene::LightComponent>(lamp, light);
	CHECK(end() == doctest::Approx(alone).epsilon(0.03));
}


TEST_CASE("Glossy reflections: a sheet seen from behind does not mirror itself")
{
	MirrorStage stage{MirrorStage::kMiddle};
	if (!stage.pRenderer)
		return;

	// The far wall of a room that glows, seen from within the room, turned so that its triangles are at
	// no round numbers; and a dark room about that wall and the camera. What the wall mirrors is the
	// back of a dark one.
	constexpr float kGlow = 0.4f;
	const auto sheet = [&](const std::string &name, float color, float roughness, float glow)
	{
		stage.Put(
		    "base/" + name,
		    "version: 1\nprogram: mesh\nparameters:\n  - {name: baseColor, value: [" +
		        std::to_string(color) + ", " + std::to_string(color) + ", " + std::to_string(color) +
		        ", 1]}\n  - {name: metallicRoughness, value: [1, " + std::to_string(roughness) +
		        ", 0, 0]}\n  - {name: emissive, value: [" + std::to_string(glow) + ", " +
		        std::to_string(glow) + ", " + std::to_string(glow) +
		        ", 1000]}\n  - {name: doubleSided, value: [1, 0, 0, 0]}\n");
	};
	sheet("materials/dark-sheet.material.yaml", 0.0f, 1.0f, 0.0f);
	stage.PlaceBox(
	    stage.scene.Registry().create(), {0.0, 0.0, 8.0}, glm::dvec3{12.0},
	    "materials/dark-sheet.material.yaml");
	stage.pRenderer->SetExposure(0.0f, 0.0f);
	for (const float roughness : {0.1f, 0.4f})
	{
		CAPTURE(roughness);
		const std::string mirror =
		    "materials/mirror-sheet-" + std::to_string(roughness) + ".material.yaml";
		sheet(mirror, 1.0f, roughness, kGlow);
		stage.PlaceBox(stage.box, {0.0, 0.0, 14.5}, glm::dvec3{15.5}, mirror);
		glm::dmat4 &matrix =
		    stage.scene.Registry().get<Scene::WorldTransformComponent>(stage.box).matrix;
		matrix = glm::rotate(glm::dmat4{1.0}, 0.1, glm::normalize(glm::dvec3{1.0, 2.0, 0.5})) * matrix;
		stage.Frames(Stage::kSettled);
		const TextureData frame = stage.Shot();
		float least = 1.0f;
		float most = 0.0f;
		for (std::uint32_t y = 20; y < frame.height - 20; ++y)
			for (std::uint32_t x = 20; x < frame.width - 20; ++x)
			{
				least = std::min(least, MirrorStage::LightAt(frame, x, y));
				most = std::max(most, MirrorStage::LightAt(frame, x, y));
			}
		CHECK(least > 0.95f * kGlow);
		CHECK(most < 1.05f * kGlow);
	}
}


TEST_CASE("Glossy reflections over time: a picture of eight samples is as still as a frame of its own")
{
	// A thing that few of a lobe's rays meet, and a picture of so many samples, each a step on.
	constexpr std::uint32_t kSamples = 8;
	MirrorStage stage{MirrorStage::kMiddle};
	if (!stage.pRenderer)
		return;
	for (const GlossyReflections level : kLevels)
	{
		CAPTURE(level == GlossyReflections::On);
		stage.Set(level, {.glow = 4.0f});
		stage.scene.Registry().destroy(stage.plates[0]);
		stage.scene.Registry().destroy(stage.plates[2]);
		stage.PlaceBox(
		    stage.plates[1], MirrorStage::PlatePlace(1), {1.0, 0.1, 0.02},
		    stage.scene.Registry().get<Scene::MeshComponent>(stage.plates[1]).material);
		std::uint32_t turn = 0;
		const auto picture = [&]
		{
			for (std::uint32_t index = 0; index < kSamples; ++index)
			{
				stage.pRenderer->SetSample(
				    {.written = index + 1 == kSamples,
				     .index = index,
				     .count = kSamples,
				     .turn = turn++});
				stage.Frames(1, 1.0 / 60.0 / (2.0 * kSamples));
				REQUIRE(stage.pRenderer->SampleWants(true).empty());
				stage.pRenderer->KeepSample();
				if (index + 1 < kSamples)
					stage.pRenderer->TakeSample(true);
			}
			const std::optional<TakenSample> taken = stage.pRenderer->TakeSample(true);
			REQUIRE(taken);
			REQUIRE(taken->pPicture != nullptr);
			return *taken->pPicture;
		};
		for (std::uint32_t frames = 0; frames < Stage::kSettled; frames += kSamples)
			picture();
		const Screenshot one = picture();
		const Screenshot next = picture();

		// Where the mirror shows it, short of where it is seen itself.
		double off = 0.0;
		double light = 0.0;
		TextureData shape;
		shape.width = one.width;
		shape.height = one.height;
		for (std::uint32_t y = MirrorStage::Row(shape, 0.4); y < MirrorStage::Row(shape, -0.4); ++y)
			for (std::uint32_t x = MirrorStage::Column(shape, 2.4); x < MirrorStage::Column(shape, 3.0);
			     ++x)
			{
				const std::size_t at = (std::size_t{y} * one.width + x) * 4;
				off += std::abs(int{one.pixels[at]} - int{next.pixels[at]});
				light += one.pixels[at];
			}
		CHECK(light > 0.0);
		CHECK(off / light < (level == GlossyReflections::On ? 0.02 : 0.004));
	}
}
