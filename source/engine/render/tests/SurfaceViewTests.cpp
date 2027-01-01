#include <jettison/animation/RigLoader.h>
#include <jettison/render/DebugViews.h>

#include <doctest/doctest.h>
#include <glm/ext/matrix_transform.hpp>
#include <glm/gtc/color_space.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <format>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "Stage.h"

using namespace Jettison;
using namespace Jettison::Render;

namespace
{
// The box a camera looks at, in any material.
struct Surfaces : Stage
{
	Surfaces() : Stage{StageOptions(), 0}
	{
		if (!pRenderer)
			return;
		files.AddMount({"test", JETTISON_COOKED_CONTENT_DIR, false});

		// The parse a model is made from.
		Animation::RegisterRigLoader(resources);
		Frames(kLoaded);
	}

	void Wear(const std::string &material)
	{
		scene.Registry().get<Scene::MeshComponent>(box).material = material;
		Frames(kLoaded);
	}

	// A material of a program by its numbers alone.
	void Make(const char *program, const glm::vec3 &colour, float metal, float roughness)
	{
		const std::string name = std::format("materials/made-{}.material.yaml", made++);
		Put("base/" + name, std::format(
		                        "version: 1\nprogram: {}\nparameters:\n  - {{name: baseColor, value: "
		                        "[{}, {}, {}, 1]}}\n"
		                        "  - {{name: metallicRoughness, value: [{}, {}, 0, 0]}}\n",
		                        program, colour.r, colour.g, colour.b, metal, roughness));
		Wear(name);
	}

	CostAtPointer At(DebugView view, const CostMarks &marks = {})
	{
		pRenderer->SetDebugView(view);
		pRenderer->SetCosts(marks, glm::vec2{0.5f});
		constexpr int kUntilSaid = 4;
		Frames(kUntilSaid);
		const std::optional<CostAtPointer> at = pRenderer->CostUnderPointer();
		REQUIRE(at);
		return *at;
	}

	SurfaceValues Values()
	{
		const CostAtPointer at = At(DebugView::Albedo);
		REQUIRE(at.surface);
		return *at.surface;
	}

	int made{0};
};


std::array<int, 3> Middle(const TextureData &frame)
{
	return {
	    Channel(frame, frame.width / 2, frame.height / 2, 0),
	    Channel(frame, frame.width / 2, frame.height / 2, 1),
	    Channel(frame, frame.width / 2, frame.height / 2, 2)};
}


bool Near(const std::array<int, 3> &shown, const glm::vec3 &encoded)
{
	for (std::size_t channel = 0; channel < shown.size(); ++channel)
		if (std::abs(
		        static_cast<float>(shown[channel]) -
		        encoded[static_cast<glm::length_t>(channel)] * 255.0f) > 1.01f)
			return false;
	return true;
}


// The share of the box's face that is striped as what no real surface is.
double Striped(const TextureData &frame)
{
	constexpr std::uint32_t kHalfFace = 70;
	int striped = 0;
	for (std::uint32_t y = frame.height / 2 - kHalfFace; y < frame.height / 2 + kHalfFace; ++y)
		for (std::uint32_t x = frame.width / 2 - kHalfFace; x < frame.width / 2 + kHalfFace; ++x)
			striped += Channel(frame, x, y, 0) == 255 && Channel(frame, x, y, 1) == 0 &&
			                   Channel(frame, x, y, 2) == 255
			               ? 1
			               : 0;

	// A quarter of what is marked.
	return striped * 4.0 / (4.0 * kHalfFace * kHalfFace);
}
} // namespace


TEST_CASE("Views of cost: a surface's own values are its material's numbers, whatever its light")
{
	Surfaces stage;
	if (!stage.pRenderer)
		return;
	const glm::vec3 colour{0.5f, 0.2f, 0.1f};
	const glm::vec3 encoded = glm::convertLinearToSRGB(colour);
	for (const char *program : {"mesh", "mesh_triplanar"})
	{
		CAPTURE(program);
		stage.Make(program, colour, 0.9f, 0.4f);
		const SurfaceValues values = stage.Values();
		for (glm::length_t channel = 0; channel < 3; ++channel)
			CHECK(values.colour[channel] == doctest::Approx(encoded[channel]).epsilon(0.01));
		CHECK(values.roughness == doctest::Approx(0.4).epsilon(0.01));
		CHECK(values.metal == doctest::Approx(0.9));
		CHECK_FALSE(values.halfMetal);
		CHECK(Near(Middle(stage.Shot()), encoded));
		stage.At(DebugView::Roughness);
		CHECK(Near(Middle(stage.Shot()), glm::vec3{0.4f}));
		stage.At(DebugView::Metal);
		CHECK(Near(Middle(stage.Shot()), glm::vec3{0.9f}));
	}

	// What is laid over it is what is seen, as it is with light on it.
	stage.Put(
	    "base/materials/mark.material.yaml", "version: 1\nprogram: mesh\nparameters:\n"
	                                         "  - {name: baseColor, value: [0.05, 0.3, 0.6, 1]}\n"
	                                         "  - {name: metallicRoughness, value: [0, 0.7, 0, 0]}\n");
	stage.Make("mesh", colour, 0.0f, 0.4f);
	entt::registry &registry = stage.scene.Registry();
	const entt::entity decal = registry.create();
	registry.emplace<Scene::WorldTransformComponent>(decal).matrix =
	    glm::translate(glm::dmat4{1.0}, glm::dvec3{0.0, 0.0, 1.0});
	registry.emplace<Scene::DecalComponent>(decal, "materials/mark.material.yaml", 0);
	stage.Frames(Stage::kLoaded);
	CHECK(stage.Values().roughness == doctest::Approx(0.7).epsilon(0.01));
	CHECK(Near(Middle(stage.Shot()), glm::convertLinearToSRGB(glm::vec3{0.05f, 0.3f, 0.6f})));
}


TEST_CASE(
    "Views of cost: what no real surface has is marked, by the game's own numbers where it has any")
{
	Surfaces stage;
	if (!stage.pRenderer)
		return;
	const auto faults = [&](const glm::vec3 &colour, float metal)
	{
		stage.Make("mesh", colour, metal, 0.5f);
		const SurfaceValues values = stage.Values();
		const bool striped = Striped(stage.Shot()) > 0.5;
		CHECK(striped == (values.blackerThanCoal || values.whiterThanSnow));
		stage.At(DebugView::Metal);
		CHECK((Striped(stage.Shot()) > 0.5) == values.halfMetal);
		return std::array{values.blackerThanCoal, values.whiterThanSnow, values.halfMetal};
	};
	using Faults = std::array<bool, 3>;
	CHECK(faults(glm::vec3{0.01f}, 0.0f) == Faults{true, false, false});
	CHECK(faults(glm::vec3{0.95f}, 0.0f) == Faults{false, true, false});
	CHECK(faults(glm::vec3{0.5f}, 0.5f) == Faults{false, false, true});

	// A deep red, paper, and silver.
	CHECK(faults({0.2f, 0.005f, 0.005f}, 0.0f) == Faults{});
	CHECK(faults(glm::vec3{0.8f}, 0.0f) == Faults{});
	CHECK(faults(glm::vec3{0.95f}, 1.0f) == Faults{});
	CostMarks strict;
	strict.surfaces.snow = 0.4f;
	stage.Make("mesh", glm::vec3{0.5f}, 0.0f, 0.5f);
	CHECK(stage.At(DebugView::Albedo, strict).surface->whiterThanSnow);
}


TEST_CASE("Views of cost: a checker's squares are as wide as its texture's texels have them")
{
	Surfaces stage;
	if (!stage.pRenderer)
		return;
	stage.Wear("materials/debug/cost-crate-fine.material.yaml");
	CHECK(stage.At(DebugView::Checker).amount == doctest::Approx(0.25).epsilon(0.01));

	// How many pixels from one square to the next, along the middle's row and its column.
	const auto pitch = [](const TextureData &frame, bool across)
	{
		constexpr int kHalfFace = 70;
		int turns = 0;
		bool light = false;
		for (int at = -kHalfFace; at < kHalfFace; ++at)
		{
			// Beside the arrows, which are in the middles of their squares.
			constexpr int kBeside = 3;
			const auto x =
			    static_cast<std::uint32_t>(static_cast<int>(frame.width / 2) + (across ? at : kBeside));
			const auto y = static_cast<std::uint32_t>(
			    static_cast<int>(frame.height / 2) + (across ? kBeside : at));
			const bool now = Channel(frame, x, y, 0) > 150;
			turns += at != -kHalfFace && now != light ? 1 : 0;
			light = now;
		}
		return 2.0 * kHalfFace / std::max(turns, 1);
	};
	const TextureData plain = stage.Shot();
	CHECK(pitch(plain, true) == doctest::Approx(pitch(plain, false)).epsilon(0.15));
	stage.scene.Registry().get<Scene::WorldTransformComponent>(stage.box).matrix =
	    glm::scale(glm::dmat4{1.0}, glm::dvec3{2.0, 1.0, 1.0});
	stage.At(DebugView::Checker);
	const TextureData stretched = stage.Shot();
	CHECK(pitch(stretched, true) == doctest::Approx(2.0 * pitch(stretched, false)).epsilon(0.25));
	stage.Make("mesh", glm::vec3{0.5f}, 0.0f, 0.5f);
	CHECK(stage.At(DebugView::Checker).amount == 0.0f);
}


TEST_CASE("Views of cost: none of the test content's materials is marked but for a reason written here")
{
	Surfaces stage;
	if (!stage.pRenderer)
		return;
	// By a material's name, without the model's it was made for.
	constexpr std::string_view kSceneColours = "plain white, which a scene gives a dark colour";
	constexpr std::string_view kPainted = "painted plate of one number all over: part metal, for want "
	                                      "of a map of where its paint is worn";
	constexpr std::string_view kTested = "white, for what is tested to be all there is to see";
	constexpr std::string_view kMeant = "out of range on purpose, for scene/surfaces.yaml";
	const std::map<std::string, std::string_view> reasons{
	    {"too-black", kMeant},
	    {"too-white", kMeant},
	    {"half-metal", kMeant},
	    {"floor-polished", kSceneColours},
	    {"floor-rough", kSceneColours},
	    {"hall-floor", kSceneColours},
	    {"hall-lens", "a lamp's glass: its glow is what is seen, and a scene gives it a colour"},
	    {"blend-face", kTested},
	    {"blend-fade", kTested},
	    {"display", "a screen that is off: what it shows is its glow"},
	    {"eye-occlusion", "not a surface but the shadow under a lid, laid over an eye"},
	    {"scorch", "soot, which is blacker than coal in places"},
	    {"door-number", "ink as dark as print is, a decal's"},
	    {"deck-stripe", "the black of a hazard stripe"},
	    {"arm-paint", "the black bands painted round it"},
	    {"crate-sides", "the black of the hazard stripe painted on it"},
	    {"deck", kPainted},
	    {"hull", kPainted},
	    {"panels", kPainted},
	    {"station-hull", kPainted},
	    {"wok-iron", "iron under a skin of burnt oil, of one number all over"}};

	// As the cook left them. One that a model's own are made from, by its name after two dashes, has no
	// numbers itself.
	const std::filesystem::path root{JETTISON_COOKED_CONTENT_DIR};
	std::vector<std::string> materials;
	std::string made;
	for (const auto &entry : std::filesystem::recursive_directory_iterator{root})
	{
		const std::string name = entry.path().filename().string();
		if (!name.ends_with(".material.yaml") ||
		    Core::ReadTextFile(entry.path()).find("program: mesh") == std::string::npos)
			continue;
		materials.push_back(entry.path().lexically_relative(root).generic_string());
		if (const std::size_t dashes = name.find("--"); dashes != std::string::npos)
			made += "/" + name.substr(dashes + 2) + "\n";
	}
	std::erase_if(
	    materials, [&](const std::string &material)
	    { return made.find(material.substr(material.rfind('/')) + "\n") != std::string::npos; });
	std::ranges::sort(materials);
	REQUIRE(materials.size() > 50);
	for (const std::string &material : materials)
	{
		// Those read by a second set of coordinates are for the panel, which has one.
		const bool trim = Core::ReadTextFile(root / material).find("uv: trim") != std::string::npos;
		auto &mesh = stage.scene.Registry().get<Scene::MeshComponent>(stage.box);
		mesh.shape = trim ? std::optional<Scene::Shape>{} : Scene::Shape::Box;
		mesh.model = trim ? "models/station/station-panel.glb" : "";
		stage.Wear(material);
		const auto striped = [&](DebugView view)
		{
			stage.pRenderer->SetDebugView(view);
			stage.Frames(1);
			return Striped(stage.Shot());
		};
		const double colour = striped(DebugView::Albedo);
		const double metal = striped(DebugView::Metal);
		CAPTURE(material);
		CAPTURE(colour);
		CAPTURE(metal);
		std::string name = material.substr(material.rfind('/') + 1);
		name.resize(name.size() - std::string_view{".material.yaml"}.size());
		if (const std::size_t dashes = name.find("--"); dashes != std::string::npos)
			name.erase(0, dashes + 2);
		constexpr double kLeast = 0.01;
		CHECK(reasons.contains(name) == (colour > kLeast || metal > kLeast));
	}
}
