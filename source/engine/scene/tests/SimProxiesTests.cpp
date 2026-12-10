#include <jettison/scene/SimProxies.h>

#include <doctest/doctest.h>

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>

#include <cmath>

#include <jettison/scene/Components.h>
#include <jettison/scene/SceneSystems.h>
#include <jettison/sim/Snapshot.h>

using namespace Jettison;

namespace
{
bool Near(const glm::dmat4 &a, const glm::dmat4 &b)
{
	for (int column = 0; column < 4; ++column)
	{
		for (int row = 0; row < 4; ++row)
		{
			// Absolute: the translation is a trillion metres, held to the metre's fraction.
			if (std::abs(a[column][row] - b[column][row]) > 1e-5)
				return false;
		}
	}
	return true;
}
} // namespace


TEST_CASE(
    "Sim proxies: a proxy shows its simulation entity's interpolated transform, in double precision")
{
	const auto ship = entt::entity{7};
	const glm::dquat from = glm::angleAxis(0.2, glm::normalize(glm::dvec3{1.0, 2.0, 3.0}));
	const glm::dquat to = glm::angleAxis(1.4, glm::normalize(glm::dvec3{-3.0, 1.0, 0.5}));

	// A system position a float cannot hold to the metre: the scene keeps it whole.
	const Sim::Snapshot previous{4, 0.4, {{ship, {{1.0e12, 2.0, -4.0}, from}}}, {}, {}};
	const Sim::Snapshot current{5, 0.5, {{ship, {{1.0e12 + 10.0, 4.0, -8.0}, to}}}, {}, {}};

	entt::registry presentation;
	const entt::entity proxy = presentation.create();
	presentation.emplace<Scene::SimProxyComponent>(proxy, ship);
	presentation.emplace<Scene::TransformComponent>(proxy);

	// A proxy whose entity the snapshots do not hold stays where it was.
	const entt::entity orphan = presentation.create();
	presentation.emplace<Scene::SimProxyComponent>(orphan, entt::entity{8});
	presentation.emplace<Scene::TransformComponent>(orphan, glm::dvec3{1.0, 2.0, 3.0});

	Scene::SyncSimProxies(presentation, previous, current, 0.25, 0.0);
	const auto &shown = presentation.get<Scene::SimProxyComponent>(proxy);
	REQUIRE(shown.shown);
	CHECK(shown.position.x == 1.0e12 + 2.5);
	CHECK(shown.position.y == doctest::Approx(2.5));
	CHECK(shown.position.z == doctest::Approx(-5.0));
	CHECK_FALSE(presentation.get<Scene::SimProxyComponent>(orphan).shown);
	CHECK(presentation.get<Scene::TransformComponent>(orphan).translation == glm::dvec3{1.0, 2.0, 3.0});

	// The authored transform is left as it was, and the placement's turn is the one composed.
	CHECK(presentation.get<Scene::TransformComponent>(proxy).translation == glm::dvec3{0.0});
	Scene::SceneUpdateSystem{}.Update(presentation, 0.0f);
	const glm::dquat expected = glm::slerp(from, to, 0.25);
	const glm::dmat4 world =
	    glm::translate(glm::dmat4{1.0}, glm::dvec3{1.0e12 + 2.5, 2.5, -5.0}) * glm::mat4_cast(expected);
	CHECK(Near(presentation.get<Scene::WorldTransformComponent>(proxy).matrix, world));
}


TEST_CASE("Sim proxies: a game's placement still comes before the proxy's, which goes with it")
{
	const auto ship = entt::entity{7};
	const Sim::Snapshot snapshot{
	    1, 0.1, {{ship, {{10.0, 0.0, 0.0}, glm::dquat{1.0, 0.0, 0.0, 0.0}}}}, {}, {}};
	entt::registry presentation;
	const entt::entity placed = presentation.create();
	presentation.emplace<Scene::SimProxyComponent>(placed, ship);
	presentation.emplace<Scene::TransformComponent>(placed);
	presentation.emplace<Scene::PlacementComponent>(placed, glm::dvec3{0.0, 5.0, 0.0});
	const entt::entity proxy = presentation.create();
	presentation.emplace<Scene::SimProxyComponent>(proxy, ship);
	presentation.emplace<Scene::TransformComponent>(proxy);

	Scene::SyncSimProxies(presentation, snapshot, snapshot, 0.0, 0.0);
	Scene::SceneUpdateSystem{}.Update(presentation, 0.0f);
	CHECK(
	    glm::dvec3{presentation.get<Scene::WorldTransformComponent>(placed).matrix[3]} ==
	    glm::dvec3{0.0, 5.0, 0.0});
	CHECK(
	    glm::dvec3{presentation.get<Scene::WorldTransformComponent>(proxy).matrix[3]} ==
	    glm::dvec3{10.0, 0.0, 0.0});

	// Without the component the proxy's place goes with it, and the transform is as authored.
	presentation.remove<Scene::SimProxyComponent>(proxy);
	Scene::SceneUpdateSystem{}.Update(presentation, 0.0f);
	CHECK(
	    glm::dvec3{presentation.get<Scene::WorldTransformComponent>(proxy).matrix[3]} ==
	    glm::dvec3{0.0});
}

TEST_CASE("Sim proxies: a correction is drawn pulled back over about 100 ms, and one past 25 m at once")
{
	const auto rover = entt::entity{3};
	const glm::dquat facing = glm::angleAxis(0.5, glm::dvec3{0.0, 1.0, 0.0});
	const Sim::Snapshot corrected{10, 1.0, {{rover, {{0.0, 0.0, -4.0}, facing}}}, {}, {}};
	entt::registry presentation;
	const entt::entity proxy = presentation.create();
	auto &component = presentation.emplace<Scene::SimProxyComponent>(proxy, rover);

	// The prediction had it 2 m further on and turned 0.3 rad less; the server's state put it back.
	const Sim::Transform before{{0.0, 0.0, -6.0}, glm::angleAxis(0.2, glm::dvec3{0.0, 1.0, 0.0})};
	Scene::CorrectSimProxy(component, before, corrected.transforms[0].transform);
	Scene::SyncSimProxies(presentation, corrected, corrected, 0.0, 0.0);
	CHECK(component.position.z == doctest::Approx(-6.0));
	CHECK(glm::angle(component.orientation) == doctest::Approx(0.2));

	// A frame of 1/60 s pulls it part of the way, and 100 ms of them all but a twentieth.
	Scene::SyncSimProxies(presentation, corrected, corrected, 0.0, 1.0 / 60.0);
	CHECK(component.position.z > -6.0);
	CHECK(component.position.z < -5.0);
	for (int frame = 1; frame < 6; ++frame)
		Scene::SyncSimProxies(presentation, corrected, corrected, 0.0, 1.0 / 60.0);
	CHECK(component.position.z == doctest::Approx(-4.0 - 2.0 * std::exp(-3.0)));
	CHECK(std::abs(glm::angle(component.orientation) - 0.5) < 0.3 * 0.06);

	// A correction on top of one still fading adds to it; one past 25 m is not drawn as a pull.
	Scene::CorrectSimProxy(component, {{0.0, 0.0, -4.0}, facing}, {{0.0, 0.0, 26.0}, facing});
	CHECK(component.correction == glm::dvec3{0.0});
	CHECK(component.correctionTurn == glm::dquat{1.0, 0.0, 0.0, 0.0});
}
