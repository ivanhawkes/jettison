#include <jettison/spatial/FrameIndices.h>

#include <jettison/math/Random.h>
#include <jettison/sim/SimWorld.h>
#include <jettison/sim/Snapshot.h>

#include <doctest/doctest.h>

#include <algorithm>
#include <cstdint>
#include <vector>

using namespace Jettison;

namespace
{
constexpr double kStep = 1.0 / 60.0;
const std::uint64_t kHalcyon = Sim::FrameId("Halcyon");
const std::uint64_t kVesper = Sim::FrameId("Vesper");


double Coordinate(Math::Random &random)
{
	return (random.NextDouble() - 0.5) * 10000.0;
}

struct Fixture
{
	Sim::SimWorld world{kStep, 3};
	Spatial::FrameIndices &indices{Setup(world)};


	static Spatial::FrameIndices &Setup(Sim::SimWorld &world)
	{
		Sim::RegisterTypes();
		world.RegisterComponent<Sim::Transform>();
		world.RegisterComponent<Sim::InFrame>();
		return Spatial::FrameIndices::Attach(world);
	}


	entt::entity Add(const glm::dvec3 &position, std::uint64_t system)
	{
		entt::registry &registry = world.Registry();
		const entt::entity entity = registry.create();
		registry.emplace<Sim::Transform>(entity, Sim::Transform{position});
		registry.emplace<Sim::InFrame>(entity, system);
		return entity;
	}


	// What the index of a system should find within the radius: every entity in that system, by
	// its Transform, in identifier order.
	std::vector<entt::entity> Expected(
	    std::uint64_t system, const glm::dvec3 &centre, double radius) const
	{
		std::vector<entt::entity> found;
		const entt::registry &registry = world.Registry();
		for (const auto [entity, transform, inSystem] :
		     registry.view<const Sim::Transform, const Sim::InFrame>().each())
			if (inSystem.frame == system && Spatial::InSphere(transform.position, centre, radius))
				found.push_back(entity);
		std::ranges::sort(found, Spatial::IdentifierLess);
		return found;
	}


	std::vector<entt::entity> Found(std::uint64_t system, const glm::dvec3 &centre, double radius) const
	{
		const Spatial::Octree *index = indices.Find(system);
		return index ? index->QuerySphere(centre, radius) : std::vector<entt::entity>{};
	}
};
} // namespace


TEST_CASE("System indices: each system's entities are in its own index, as the step found them")
{
	Fixture fixture;
	entt::registry &registry = fixture.world.Registry();
	Math::Random random{11};
	const glm::dvec3 station{1.496e11, 2.0e7, -3.0e6};
	std::vector<entt::entity> ships;
	ships.reserve(400);
	for (int ship = 0; ship < 400; ++ship)
		ships.push_back(fixture.Add(
		    station + glm::dvec3{Coordinate(random), Coordinate(random), Coordinate(random)},
		    ship % 3 == 0 ? kVesper : kHalcyon));
	const entt::entity lane = fixture.Add(station, Sim::kNoFrame);
	CHECK(fixture.indices.Find(kHalcyon) == nullptr);
	CHECK(fixture.indices.Find(kVesper) == nullptr);

	fixture.world.Step();
	REQUIRE(fixture.indices.Find(kHalcyon) != nullptr);
	REQUIRE(fixture.indices.Find(kVesper) != nullptr);
	CHECK(
	    fixture.indices.Find(kHalcyon)->Count() + fixture.indices.Find(kVesper)->Count() ==
	    ships.size());
	CHECK_FALSE(fixture.indices.Find(kHalcyon)->Contains(lane));
	for (const double radius : {300.0, 2000.0, 1.0e5})
		for (const std::uint64_t system : {kHalcyon, kVesper})
			CHECK(fixture.Found(system, station, radius) == fixture.Expected(system, station, radius));

	// A step later the index follows what moved, changed system, lost a component, went onto a lane
	// or was destroyed; and an index reused at a later version is the new entity, not the old.
	for (std::size_t ship = 0; ship < ships.size(); ++ship)
		registry.get<Sim::Transform>(ships[ship]).position +=
		    glm::dvec3{3.0 * double(ship % 7), 0.0, -1.5};
	registry.replace<Sim::InFrame>(ships[1], kVesper);
	registry.remove<Sim::InFrame>(ships[2]);
	registry.remove<Sim::Transform>(ships[4]);
	registry.replace<Sim::InFrame>(ships[5], Sim::kNoFrame);
	registry.destroy(ships[7]);
	const entt::entity reused = fixture.Add(station, kVesper);
	CHECK(entt::to_entity(reused) == entt::to_entity(ships[7]));
	registry.replace<Sim::InFrame>(lane, kHalcyon);
	fixture.world.Step();

	CHECK(fixture.indices.Find(kVesper)->Contains(ships[1]));
	CHECK_FALSE(fixture.indices.Find(kHalcyon)->Contains(ships[1]));
	for (const entt::entity gone : {ships[2], ships[4], ships[5], ships[7]})
	{
		CHECK_FALSE(fixture.indices.Find(kHalcyon)->Contains(gone));
		CHECK_FALSE(fixture.indices.Find(kVesper)->Contains(gone));
	}
	CHECK(fixture.indices.Find(kVesper)->Contains(reused));
	CHECK(fixture.indices.Find(kHalcyon)->Contains(lane));
	for (const double radius : {300.0, 2000.0, 1.0e5})
		for (const std::uint64_t system : {kHalcyon, kVesper})
			CHECK(fixture.Found(system, station, radius) == fixture.Expected(system, station, radius));

	// A system everything has left has no index.
	for (const auto [entity, inSystem] : registry.view<Sim::InFrame>().each())
		if (inSystem.frame == kVesper)
			inSystem.frame = kHalcyon;
	fixture.world.Step();
	CHECK(fixture.indices.Find(kVesper) == nullptr);
	CHECK(fixture.Found(kHalcyon, station, 1.0e5) == fixture.Expected(kHalcyon, station, 1.0e5));
}


TEST_CASE("System indices: an entity that moves within its system is found where it went")
{
	Fixture fixture;
	const entt::entity ship = fixture.Add({}, kHalcyon);
	fixture.world.Step();
	fixture.world.Registry().get<Sim::Transform>(ship).position.x = 4.0;
	fixture.world.Step();
	CHECK(fixture.Found(kHalcyon, {}, 0.0).empty());
	CHECK(fixture.Found(kHalcyon, {4.0, 0.0, 0.0}, 0.0) == std::vector<entt::entity>{ship});
}


TEST_CASE("System indices: many systems' entities, interleaved, are each in their own index alone")
{
	constexpr std::uint64_t kSystems = 8;
	Fixture fixture;
	entt::registry &registry = fixture.world.Registry();
	Math::Random random{5};
	std::vector<entt::entity> ships;
	ships.reserve(400);
	for (std::uint64_t ship = 0; ship < 400; ++ship)
		ships.push_back(fixture.Add(
		    {Coordinate(random), Coordinate(random), Coordinate(random)}, 1 + (ship % kSystems)));

	// Each round, ships change system, and others are destroyed, their indices reused in another.
	for (int round = 0; round < 10; ++round)
	{
		CAPTURE(round);
		for (entt::entity &ship : ships)
		{
			const double roll = random.NextDouble();
			const auto system = 1 + static_cast<std::uint64_t>(random.Range(0, kSystems - 1));
			if (roll < 0.2)
				registry.replace<Sim::InFrame>(ship, system);
			else if (roll < 0.4)
			{
				registry.destroy(ship);
				ship = fixture.Add({Coordinate(random), 0.0, 0.0}, system);
			}
		}
		fixture.world.Step();
		for (std::uint64_t system = 1; system <= kSystems; ++system)
		{
			CHECK(fixture.Found(system, {}, 1.0e5) == fixture.Expected(system, {}, 1.0e5));
			const Spatial::Octree *pIndex = fixture.indices.Find(system);
			REQUIRE(pIndex != nullptr);
			CHECK(
			    std::ranges::all_of(
			        ships,
			        [&](entt::entity ship)
			        {
				        return pIndex->Contains(ship) ==
				               (registry.get<Sim::InFrame>(ship).frame == system);
			        }));
		}
	}
}


TEST_CASE("System indices: a world loaded from a save is indexed from its next step")
{
	Fixture saved;
	for (int ship = 0; ship < 20; ++ship)
		saved.Add({100.0 * ship, 0.0, 0.0}, ship < 10 ? kHalcyon : kVesper);
	saved.world.Step();
	const std::vector<std::byte> save = saved.world.Save();

	Fixture loaded;
	loaded.Add({0.0, 0.0, 0.0}, kHalcyon);
	loaded.world.Step();
	loaded.world.Load(save);
	loaded.world.Step();
	saved.world.Step();
	for (const std::uint64_t system : {kHalcyon, kVesper})
	{
		CHECK(loaded.Found(system, {}, 1.0e4) == saved.Found(system, {}, 1.0e4));
		CHECK(loaded.Found(system, {}, 1.0e4) == loaded.Expected(system, {}, 1.0e4));
	}
}
