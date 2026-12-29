#include <doctest/doctest.h>

#include <glm/gtc/matrix_transform.hpp>

#include <string>
#include <vector>

#include <entt/entity/registry.hpp>
#include <jettison/scene/Decals.h>
#include <jettison/scene/Scene.h>
#include <jettison/scene/SceneSystems.h>

using namespace Jettison::Scene;

namespace
{
void CheckNear(const glm::dvec3 &a, const glm::dvec3 &b)
{
	CHECK(glm::distance(a, b) == doctest::Approx(0.0).epsilon(1e-5));
}
} // namespace


TEST_CASE("A decal put down lies on what was hit, and goes where that goes")
{
	entt::registry registry;
	SceneUpdateSystem update;
	const entt::entity door = registry.create();
	registry.emplace<TransformComponent>(
	    door, TransformComponent{{3.0, 1.0, -2.0}, {0.4f, 0.9f, -0.3f}, glm::vec3{2.0f}});
	update.Update(registry, 0.0f);

	// Every way a wall may face, those along X among them, where the turn about Y is a right angle.
	for (const glm::dvec3 &normal :
	     {glm::dvec3{1, 0, 0}, glm::dvec3{-1, 0, 0}, glm::dvec3{0, 1, 0}, glm::dvec3{0, -1, 0},
	      glm::dvec3{0, 0, 1}, glm::dvec3{0, 0, -1}, glm::normalize(glm::dvec3{1, 2, -3})})
		for (const entt::entity onto : {door, entt::entity{entt::null}})
		{
			const glm::dvec3 point{5.0, 2.0, 1.0};
			const entt::entity mark =
			    LayDecal(registry, onto, {.material = "m"}, point, normal, {0.2f, 0.1f, 0.05f}, 0.7f);
			update.Update(registry, 0.0f);
			const glm::dmat4 world = registry.get<WorldTransformComponent>(mark).matrix;
			CheckNear(glm::dvec3{world[3]}, point);
			CheckNear(glm::dvec3{world[2]}, normal * 0.05);
			CHECK(glm::length(glm::dvec3{world[0]}) == doctest::Approx(0.2).epsilon(1e-5));
			CHECK(glm::length(glm::dvec3{world[1]}) == doctest::Approx(0.1).epsilon(1e-5));
			CHECK(glm::determinant(glm::dmat3{world}) > 0.0);
		}

	const entt::entity mark =
	    LayDecal(registry, door, {.material = "m"}, {4.0, 1.0, -2.0}, {1, 0, 0}, glm::vec3{0.1f});
	registry.get<TransformComponent>(door).translation.x += 1.5;
	update.Update(registry, 0.0f);
	CheckNear(glm::dvec3{registry.get<WorldTransformComponent>(mark).matrix[3]}, {5.5, 1.0, -2.0});
}


TEST_CASE("The oldest decal put down goes over a while once there are more than the most")
{
	entt::registry registry;
	const entt::entity authored = registry.create();
	registry.emplace<DecalComponent>(authored);
	std::vector<entt::entity> marks;
	for (int mark = 0; mark < 5; ++mark)
		marks.push_back(LayDecal(registry, entt::null, {}, {}, {0, 1, 0}, glm::vec3{0.1f}, 0.0f, 3));
	const auto shows = [&](std::size_t mark)
	{ return registry.get<LaidDecalComponent>(marks[mark]).shows; };
	CHECK(registry.get<LaidDecalComponent>(marks[4]).number == 5);
	FadeLaidDecals(registry, 0.5f * kLaidDecalFade);
	CHECK(shows(0) == doctest::Approx(0.5f));
	CHECK(shows(1) == doctest::Approx(0.5f));
	CHECK(shows(2) == 1.0f);
	FadeLaidDecals(registry, 0.6f * kLaidDecalFade);
	CHECK_FALSE(registry.valid(marks[0]));
	CHECK_FALSE(registry.valid(marks[1]));
	CHECK(registry.valid(marks[2]));
	CHECK(registry.valid(authored));
}


TEST_CASE("A decal is written as it was read, and one put down in play is not")
{
	const char *text = R"(version: 3
entities:
  - id: stripe
    transform: {scale: [2, 0.1, 0.05]}
    decal: {material: materials/decals/stripe.material.yaml, order: 3, repeats: [8, 1]}
)";
	Scene scene;
	scene.LoadText(text);
	LayDecal(scene.Registry(), entt::null, {.material = "m"}, {}, {0, 1, 0}, glm::vec3{0.1f});
	Scene again;
	again.LoadText(scene.SaveText());
	const auto decals = again.Registry().view<const DecalComponent>();
	REQUIRE(decals.size() == 1);
	const auto &decal = decals.get<const DecalComponent>(*decals.begin());
	CHECK(decal.material == "materials/decals/stripe.material.yaml");
	CHECK(decal.order == 3);
	CHECK(decal.repeats == glm::vec2{8.0f, 1.0f});

	const auto refuses = [](const char *decalText)
	{
		Scene refused;
		CHECK_THROWS(
		    refused.LoadText(std::string{"version: 3\nentities:\n  - id: a\n    "} + decalText + "\n"));
	};
	refuses("decal: {material: ''}");
	refuses("decal: {material: ../a.yaml}");
	refuses("decal: {material: a.yaml, repeats: [0, 1]}");
	refuses("{transform: {scale: [1, 0, 1]}, decal: {material: a.yaml}}");
}
