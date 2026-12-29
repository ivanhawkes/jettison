#include <doctest/doctest.h>

#include <glm/gtc/matrix_transform.hpp>

#include <array>
#include <cmath>
#include <string>
#include <vector>

#include <jettison/render/Decals.h>

#include "Stage.h"

using namespace Jettison;
using namespace Jettison::Render;

namespace
{
// A stripe four metres long, turned out of every axis, far enough out that floats would lose it.
glm::dmat4 Stripe()
{
	glm::dmat4 world = glm::translate(glm::dmat4{1.0}, glm::dvec3{1.0e7 + 2.0, -3.0, 1.0e7 - 9.0});
	world = glm::rotate(world, 0.6, glm::normalize(glm::dvec3{1.0, 2.0, 0.5}));
	return glm::scale(world, glm::dvec3{2.0, 0.2, 0.1});
}

const glm::dvec3 kCamera{1.0e7, 0.0, 1.0e7};


glm::dvec3 InBox(const GpuDecal &decal, const glm::vec3 &at)
{
	return {
	    glm::dot(glm::vec3{decal.across}, at) + decal.across.w,
	    glm::dot(glm::vec3{decal.up}, at) + decal.up.w,
	    glm::dot(glm::vec3{decal.outward}, at) + decal.outward.w};
}
} // namespace


TEST_CASE("A decal's rows take a point from the camera's space to its box")
{
	const glm::dmat4 world = Stripe();
	const GpuDecal decal = PackDecal(world, kCamera);
	for (const glm::dvec3 &corner : {glm::dvec3{1, 1, 1}, glm::dvec3{-1, 1, 0}, glm::dvec3{0, 0, 0}})
	{
		const glm::vec3 at{glm::dvec3{world * glm::dvec4{corner, 1.0}} - kCamera};
		CHECK(glm::distance(InBox(decal, at), corner) < 1e-4);
	}
}


TEST_CASE("A decal lies whole on both sides of a corner, and not down a side square to it")
{
	GpuDecal decal;
	decal.outward = {0.0f, 0.0f, 5.0f, 0.0f};
	const auto at = [&](float degrees, float depth = 0.0f)
	{
		const float angle = glm::radians(degrees);
		return DecalShare({std::sin(angle), 0.0f, std::cos(angle)}, decal, depth);
	};
	CHECK(at(0.0f) == 1.0f);
	CHECK(at(45.0f) == 1.0f);
	CHECK(at(-45.0f) == 1.0f);
	CHECK(at(68.0f) > 0.0f);
	CHECK(at(68.0f) < 1.0f);
	CHECK(at(80.0f) == 0.0f);
	CHECK(at(90.0f) == 0.0f);
	CHECK(at(180.0f) == 0.0f);
	CHECK(at(0.0f, 0.6f) == 1.0f);
	CHECK(at(0.0f, -1.0f) == 0.0f);
}


TEST_CASE("Every cluster any of a decal is in lists it, and few that none of it is")
{
	const ClusterView view{
	    .viewport = {1280.0f, 720.0f},
	    .projectionScale = {1.0f, -1.7f},
	    .nearPlane = 0.1f,
	    .range = 200.0f};
	const glm::mat3 turn{glm::rotate(glm::mat4{1.0f}, 0.3f, glm::vec3{0.0f, 1.0f, 0.0f})};
	const glm::dmat4 world = Stripe();
	const GpuDecal decal = PackDecal(world, kCamera);

	std::vector<bool> holds(kClusterCount);
	constexpr int kSteps = 60;
	for (int x = -kSteps; x <= kSteps; ++x)
		for (int y = -6; y <= 6; ++y)
			for (int z = -4; z <= 4; ++z)
			{
				const glm::dvec4 inBox{x / double{kSteps}, y / 6.0, z / 4.0, 1.0};
				const glm::vec3 at = turn * glm::vec3{glm::dvec3{world * inBox} - kCamera};
				if (at.z >= 0.0f)
					continue;
				const glm::vec2 ndc = glm::vec2{at} * view.projectionScale / -at.z;
				if (std::abs(ndc.x) >= 1.0f || std::abs(ndc.y) >= 1.0f)
					continue;
				const glm::vec2 pixel = (ndc * 0.5f + 0.5f) * view.viewport;
				const std::uint32_t cluster = ClusterAt(pixel, -at.z, view);
				if (cluster < kClusterCount)
					holds[cluster] = true;
			}
	std::uint32_t held = 0;
	std::uint32_t listed = 0;
	std::uint32_t missed = 0;
	for (std::uint32_t cluster = 0; cluster < kClusterCount; ++cluster)
	{
		const bool lists = DecalReachesCluster(decal, turn, ClusterBoundsOf(cluster, view));
		held += holds[cluster] ? 1 : 0;
		listed += lists ? 1 : 0;
		missed += holds[cluster] && !lists ? 1 : 0;
	}
	CHECK(held > 20);
	CHECK(missed == 0);
	CHECK(listed < 4 * held);
}


TEST_CASE("The slabs find each decal wherever its box is, and few others there")
{
	std::vector<DecalReach> decals;
	for (int index = 0; index < 100; ++index)
	{
		const auto number = static_cast<float>(index);
		decals.push_back(
		    {{std::fmod(number * 7.3f, 40.0f) - 20.0f, std::fmod(number * 1.7f, 3.0f),
		      std::fmod(number * 11.9f, 30.0f) - 50.0f},
		     glm::vec3{0.1f + 0.01f * number}});
	}
	std::vector<std::uint32_t> bits;
	const GpuDecalSlabs slabs = SlabDecals(decals, bits);
	CHECK(slabs.words == 4);
	std::size_t missed = 0;
	std::size_t others = 0;
	for (std::size_t in = 0; in < decals.size(); ++in)
		for (int corner = 0; corner < 8; ++corner)
		{
			const glm::vec3 way{corner & 1 ? 1 : -1, corner & 2 ? 1 : -1, corner & 4 ? 1 : -1};
			const glm::vec3 at = decals[in].centre + way * decals[in].extent;
			for (std::size_t decal = 0; decal < decals.size(); ++decal)
			{
				const bool holds = SlabsHold(slabs, bits, decal, at);
				missed += decal == in && !holds ? 1 : 0;
				others += decal != in && holds ? 1 : 0;
			}
		}
	CHECK(missed == 0);
	CHECK(others < 8 * decals.size());
	CHECK(SlabDecals({}, bits).words == 0);
}


TEST_CASE("Decals: laid in their order on what faces them, and on nothing that refuses them")
{
	// Each colour of the frame is a glow, so that what is seen is what was laid, and no light's.
	Stage stage{StageOptions(), Stage::kLoaded};
	if (!stage.pRenderer)
		return;
	const auto glows =
	    [&](const std::string &name, const std::string &colour, const std::string &more = "")
	{
		stage.Put(
		    "base/materials/" + name + ".material.yaml",
		    "version: 1\nprogram: mesh\nparameters:\n  - {name: baseColor, value: [0, 0, 0, 1]}\n"
		    "  - {name: emissive, value: [" +
		        colour + ", 1000]}\n" + more);
		return "materials/" + name + ".material.yaml";
	};
	const std::string red = glows("red", "1, 0, 0");
	const std::string blue = glows("blue", "0, 0, 1");
	const std::string bare = glows("bare", "1, 1, 1", "  - {name: decals, value: [0, 0, 0, 0]}\n");
	const std::string wrong = "materials/wrong.material.yaml";
	stage.Put("base/" + wrong, "version: 1\nprogram: unlit\n");

	entt::registry &registry = stage.scene.Registry();
	const auto lay = [&](const std::string &material, int order, const glm::dvec3 &at, double half)
	{
		const entt::entity entity = registry.create();
		registry.emplace<Scene::DecalComponent>(entity, material, order);
		registry.emplace<Scene::WorldTransformComponent>(entity).matrix =
		    glm::scale(glm::translate(glm::dmat4{1.0}, at), glm::dvec3{half, half, 0.1});
		return entity;
	};

	// The box's face is at a metre on Z, seven from the camera: a pixel's colour, by where on it.
	const auto seen = [&]
	{
		stage.Frames(Stage::kLoaded);
		stage.Restart();
		const TextureData shot = stage.Shot();
		return [shot](double x, double y)
		{
			const auto pixel = [](double middle, double metres)
			{
				return static_cast<std::size_t>(middle + metres * Stage::kFocal / Stage::kFaceDistance);
			};
			const std::size_t at = 4 * (pixel(180.0, -y) * shot.width + pixel(320.0, x));
			const auto lit = [&](std::size_t channel)
			{ return shot.bytes[at + channel] > std::byte{128}; };
			return std::array{lit(0), lit(1), lit(2)};
		};
	};
	using Seen = std::array<bool, 3>;
	const Seen kWhite{true, true, true};
	const Seen kRed{true, false, false};
	const Seen kBlue{false, false, true};

	auto none = seen();
	CHECK(none(0.0, 0.0) == kWhite);
	CHECK(stage.pRenderer->GetFrameStats().decals == 0);

	const entt::entity over = lay(red, 1, {0.4, 0.0, 1.0}, 0.2);
	const entt::entity under = lay(blue, 0, {0.4, 0.0, 1.0}, 0.4);
	lay(wrong, 5, {0.0, 0.0, 1.0}, 0.9);
	auto both = seen();
	CHECK(stage.pRenderer->GetFrameStats().decals == 2);
	CHECK(both(0.4, 0.0) == kRed);
	CHECK(both(0.57, 0.17) == kRed);
	CHECK(both(0.63, 0.0) == kBlue);
	CHECK(both(0.4, -0.37) == kBlue);
	CHECK(both(-0.05, 0.0) == kWhite);
	CHECK(both(0.4, 0.45) == kWhite);

	registry.get<Scene::DecalComponent>(under).order = 2;
	CHECK(seen()(0.4, 0.0) == kBlue);

	// Of one order, the later put down in play.
	registry.get<Scene::DecalComponent>(under).order = 1;
	registry.emplace<Scene::LaidDecalComponent>(over).number = 2;
	registry.emplace<Scene::LaidDecalComponent>(under).number = 1;
	CHECK(seen()(0.4, 0.0) == kRed);
	registry.get<Scene::LaidDecalComponent>(over).shows = 0.0f;
	CHECK(seen()(0.4, 0.0) == kBlue);

	// Turned to lie on what is above and below, it is none of the face's.
	auto &turned = registry.get<Scene::WorldTransformComponent>(under).matrix;
	const glm::dmat4 flat = turned;
	turned = glm::rotate(flat, glm::radians(90.0), glm::dvec3{1.0, 0.0, 0.0});
	turned[1] = {0.0, 0.0, 0.4, 0.0};
	turned[2] = {0.0, -0.4, 0.0, 0.0};
	CHECK(seen()(0.4, 0.0) == kWhite);
	turned = flat;

	registry.get<Scene::MeshComponent>(stage.box).material = bare;
	CHECK(seen()(0.4, 0.0) == kWhite);
}
