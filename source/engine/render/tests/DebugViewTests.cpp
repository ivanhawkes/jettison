#include <jettison/render/DebugViews.h>

#include <doctest/doctest.h>

#include <array>
#include <cstddef>
#include <vector>

#include "Stage.h"

using namespace Jettison;
using namespace Jettison::Render;

TEST_CASE("Every view is in the list once, by a name of its own, with what it shows in words")
{
	std::array<bool, kDebugViews.size()> listed{};
	for (const DebugViewInfo &info : kDebugViews)
	{
		CAPTURE(info.name);
		const auto value = static_cast<std::size_t>(info.view);
		REQUIRE(value < listed.size());
		CHECK_FALSE(listed[value]);
		listed[value] = true;
		CHECK_FALSE(info.title.empty());
		CHECK_FALSE(info.shows.empty());
		for (const DebugViewInfo &other : kDebugViews)
			CHECK((&other == &info || (other.name != info.name && other.title != info.title)));
		CHECK(&InfoOf(info.view) == &info);
	}
	CHECK(kDebugViews.front().view == DebugView::Shaded);
}


TEST_CASE("Views: the balls an entity is culled by are where it is drawn, and none once it is gone")
{
	Stage stage{StageOptions(), Stage::kLoaded};
	if (!stage.pRenderer)
		return;
	entt::registry &registry = stage.scene.Registry();
	const entt::entity thing = registry.create();
	registry.emplace<Scene::MeshComponent>(thing).shape = Scene::Shape::Sphere;
	registry.emplace<Scene::WorldTransformComponent>(thing).matrix =
	    glm::translate(glm::dmat4{1.0}, glm::dvec3{1.5, 0.5, -2.0});
	stage.Frames(1);
	const std::vector<Math::DSphere> balls = stage.pRenderer->DrawnBounds(thing);
	REQUIRE(balls.size() == 1);
	CHECK(glm::distance(balls[0].centre, glm::dvec3{1.5, 0.5, -2.0}) < 1e-6);
	CHECK(balls[0].radius == doctest::Approx(1.0).epsilon(0.01));
	registry.destroy(thing);
	stage.Frames(1);
	CHECK(stage.pRenderer->DrawnBounds(thing).empty());
}
