#include "Ground.h"
#include "Ramblers.h"

#include <doctest/doctest.h>
#include <glm/geometric.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <memory>
#include <vector>

#include <jettison/ai/Navigation.h>
#include <jettison/ai/Walking.h>
#include <jettison/host/Session.h>
#include <jettison/sample/GroundGame.h>
#include <jettison/sim/DefinitionRegistry.h>
#include <jettison/sim/Events.h>
#include <jettison/sim/SimWorld.h>
#include <jettison/sim/Snapshot.h>
#include <jettison/vfs/FileSystem.h>

// The hills' mesh as the cook bakes it, and the twenty who go round by it (docs/sample-game.md,
// "Walkers").
using namespace Jettison;

namespace
{
constexpr double kStep = 1.0 / 60.0;


std::unique_ptr<Host::Session> Started()
{
	return std::make_unique<Host::Session>(
	    Host::Options{{{"base", JETTISON_GROUND_COOKED, false}}, kStep, 1},
	    std::make_unique<Sample::GroundWorld>());
}


std::vector<Sim::Reason> Blocked(Sim::SimWorld &world)
{
	std::vector<Sim::Reason> reasons;
	for (const Ai::WalkBlocked &blocked : Sim::EventsOf<Ai::WalkBlocked>(world.Events().Take()))
		reasons.push_back(blocked.reason);
	return reasons;
}
} // namespace


TEST_CASE("Hills: their mesh goes over the bridge, through the tunnel, into the cave and up the slopes")
{
	Vfs::FileSystem files;
	files.AddMount({"base", JETTISON_GROUND_COOKED, false});
	Sim::DefinitionRegistry definitions{files};
	const Ai::NavigationMeshes meshes = Ai::LoadNavigation(files, definitions);
	const Ai::NavigationMesh &mesh = *meshes.at("hills/person");
	MESSAGE("the hills are ", mesh.PolygonCount(), " polygons");
	const auto way = [&](const glm::dvec3 &from, const glm::dvec3 &to)
	{
		CAPTURE(from.x);
		CAPTURE(from.z);
		CAPTURE(to.x);
		CAPTURE(to.z);
		const auto start = mesh.Nearest(from, 1.0);
		const auto end = mesh.Nearest(to, 1.0);
		REQUIRE(start);
		REQUIRE(end);
		Ai::Way found = mesh.FindWay(*start, *end);
		CHECK(found.whole);
		return found;
	};

	// Straight over, and not down into the dip under it, which is there to walk too.
	CHECK(way({72.0, 0.35, 98.0}, {23.0, 0.3, 87.0}).cost < 53.0);
	CHECK(mesh.Nearest({47.0, 1.2, 95.0}, 0.5));

	// By the road under the hill, and over it, by the ground above the same place.
	const double road = way({-100.5, -0.1, 72.0}, {-114.0, -1.6, 12.0}).cost +
	                    way({-114.0, -1.6, 12.0}, {-104.5, -0.1, -50.0}).cost;
	CHECK(road < 130.0);
	const auto above = mesh.Nearest({-114.0, 10.0, 12.0}, 8.0);
	REQUIRE(above);
	CHECK(above->point.y > 4.0);
	CHECK(way({-114.0, -1.6, 12.0}, above->point).cost > 40.0);
	CHECK(way({0.0, 0.0, 30.0}, {-165.0, 0.0, 25.0}).cost < 260.0);

	// Down the lake's two ways in from the start, no longer than it is straight by more than the road's
	// bridge costs, to where the water is a metre deep.
	CHECK(way({9.0, 0.0, 44.0}, {44.1, -4.0, 83.6}).cost < 60.0);
	CHECK(way({9.0, 0.0, 44.0}, {41.4, -4.0, 109.8}).cost < 90.0);

	// Over both joins of the clusters.
	CHECK(way({-3.0, 0.0, 30.0}, {3.0, 0.0, 30.0}).cost < 6.5);
	CHECK(way({30.0, 0.0, 3.0}, {30.0, 0.0, -3.0}).cost < 6.5);
}


TEST_CASE("Hills: twenty set out together and none is held up, and a save on the way goes on alike")
{
	const std::unique_ptr<Host::Session> pSession = Started();
	Sim::SimWorld &world = pSession->World();
	world.Commands().Push(Sample::SendRamblers{true});
	for (int step = 0; step < 900; ++step)
		world.Step();
	const std::vector<entt::entity> ramblers = Sample::FindRamblers(world.Registry());
	REQUIRE(ramblers.size() == 20);
	CHECK(Blocked(world).empty());
	for (const entt::entity rambler : ramblers)
	{
		const glm::dvec3 &at = world.Registry().get<Sim::Transform>(rambler).position;
		CHECK(std::sqrt(((at.x - 7.5) * (at.x - 7.5)) + ((at.z - 24.0) * (at.z - 24.0))) > 12.0);
	}

	const std::unique_ptr<Host::Session> pLoaded = Started();
	pLoaded->World().Load(world.Save());
	for (int step = 0; step < 120; ++step)
	{
		world.Step();
		pLoaded->World().Step();
	}


	// To a hair, since the cones that rest there settle anew in a world loaded.
	for (const entt::entity rambler : ramblers)
		CHECK(
		    glm::distance(
		        pLoaded->World().Registry().get<Sim::Transform>(rambler).position,
		        world.Registry().get<Sim::Transform>(rambler).position) < 1.0e-3);

	// Taken away, nothing of theirs is left.
	world.Commands().Push(Sample::SendRamblers{false});
	world.Step();
	CHECK(Sample::FindRamblers(world.Registry()).empty());
	CHECK(world.Registry().view<Ai::Blocks>().empty());
}


// Run by name: eight minutes of the world, a round and more.
TEST_CASE("Hills: the twenty go all the way round, and none is held up" * doctest::skip())
{
	const std::unique_ptr<Host::Session> pSession = Started();
	Sim::SimWorld &world = pSession->World();
	world.Commands().Push(Sample::SendRamblers{true});
	std::size_t arrivals = 0;
	std::size_t blocked = 0;
	for (int step = 0; step < 8 * 60 * 60; ++step)
	{
		world.Step();
		const std::vector<Sim::SimEvent> events = world.Events().Take();
		arrivals += Sim::EventsOf<Ai::WalkArrived>(events).size();
		for (const Ai::WalkBlocked &one : Sim::EventsOf<Ai::WalkBlocked>(events))
		{
			++blocked;
			const glm::dvec3 &at = world.Registry().get<Sim::Transform>(one.walker).position;
			MESSAGE(step, ": ", Sim::Describe(one.reason), " at ", at.x, ", ", at.y, ", ", at.z);
		}
	}
	MESSAGE(arrivals, " arrivals, ", blocked, " held up");
	CHECK(arrivals >= 100);
	CHECK(blocked == 0);
}
