#include "Wood.h"

#include <entt/entity/registry.hpp>
#include <glm/common.hpp>
#include <glm/gtc/constants.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>

#include <jettison/geometry/Terrain.h>
#include <jettison/math/Random.h>
#include <jettison/physics/CollisionFile.h>
#include <jettison/physics/Components.h>
#include <jettison/physics/PhysicsWorld.h>
#include <jettison/physics/Shape.h>
#include <jettison/reflect/Reflect.h>
#include <jettison/sim/Snapshot.h>

#include "Ground.h"
#include "Vehicles.h"

namespace Jettison::Sample
{
namespace
{
// Its body's shape.
constexpr std::string_view kWood = "wood";

// A trunk as its model has it (scripts/make-tree-models.py), in metres: from the ground to its fork.
constexpr float kTrunkRadius = 0.24f;
constexpr float kTrunkHeight = 4.4f;

// The cluster it stands on.
constexpr std::int32_t kRow = -1;
constexpr std::int32_t kColumn = -1;

// Its squares, a tree in each, in whole metres from the cluster's corner: how many, along a side of
// one, and how much of that a tree may stand on, which leaves room between any two for a rover.
constexpr std::int32_t kColumns = 28;
constexpr std::int32_t kRows = 38;
constexpr std::int32_t kFirstX = 24;
constexpr std::int32_t kFirstZ = 16;
constexpr std::int32_t kApart = 6;
constexpr std::int32_t kStray = 3;

constexpr std::uint64_t kSeed = 173;
constexpr std::int32_t kLeastPercent = 75;
constexpr std::int32_t kMostPercent = 125;

// The course's hall that stands there (Course.cpp), and half the clearing round it.
constexpr glm::dvec3 kHall{-180.0, 0.0, -70.0};
constexpr glm::dvec3 kClearing{20.0, 0.0, 12.0};
} // namespace


void RegisterWoodTypes()
{
	static const bool registered = []
	{
		Reflect::RegisterType<GrowWood>("Ground.GrowWood")
		    .Field<&GrowWood::on>("on", Reflect::Attribute::Saved);
		return true;
	}();
	(void)registered;
}


std::vector<WoodTree> Wood(const Vfs::FileSystem &files, const Geometry::TerrainIndex &hills)
{
	const auto cluster = std::ranges::find_if(
	    hills.clusters,
	    [](const Geometry::TerrainCluster &one) { return one.row == kRow && one.column == kColumn; });
	if (cluster == hills.clusters.end())
		throw std::runtime_error("the hills have no ground for the wood");
	const glm::dvec3 corner = Geometry::PlaceOf(hills, *cluster);
	const Physics::ShapeDefinition shape = Physics::ReadCollisionFile(files, cluster->collision);
	const Physics::HeightField &ground = shape.parts.front().heightField.value();
	const std::vector<std::optional<float>> heights =
	    Physics::SampleHeights(cluster->collision, shape.parts.front());

	std::vector<WoodTree> trees;
	for (std::int32_t row = 0; row < kRows; ++row)
		for (std::int32_t column = 0; column < kColumns; ++column)
		{
			Math::Random random =
			    Math::Random::FromKeys(kSeed, static_cast<std::uint64_t>((row * kColumns) + column));
			const std::int32_t x = kFirstX + (column * kApart) + random.Range(0, kStray);
			const std::int32_t z = kFirstZ + (row * kApart) + random.Range(0, kStray);
			const float turn = random.NextFloat() * glm::two_pi<float>();
			const float scale = static_cast<float>(random.Range(kLeastPercent, kMostPercent)) / 100.0f;
			const std::size_t sample =
			    (static_cast<std::size_t>(z) * ground.samples) + static_cast<std::size_t>(x);
			const glm::dvec3 foot = corner + glm::dvec3{
			                                     x * double{ground.spacing}, heights.at(sample).value(),
			                                     z * double{ground.spacing}};
			const glm::dvec3 off = glm::abs(foot - kHall);
			if (off.x > kClearing.x || off.z > kClearing.z)
				trees.push_back({foot, turn, scale});
		}
	return trees;
}


void DefineWood(
    Physics::PhysicsWorld &physics, const Vfs::FileSystem &files, const Geometry::TerrainIndex &hills)
{
	Physics::ShapeDefinition wood;
	wood.kind = Physics::ShapeKind::Compound;
	for (const WoodTree &tree : Wood(files, hills))
	{
		Physics::ShapeDefinition &trunk = wood.parts.emplace_back();
		trunk.kind = Physics::ShapeKind::Capsule;
		trunk.radius = kTrunkRadius * tree.scale;
		trunk.halfHeight = (kTrunkHeight / 2.0f * tree.scale) - trunk.radius;
		trunk.offset = glm::vec3{tree.foot} + glm::vec3{0.0f, kTrunkHeight / 2.0f * tree.scale, 0.0f};
	}
	physics.DefineShape(std::string{kWood}, wood);
}


void Grow(entt::registry &world, bool on)
{
	const entt::entity was = FindWood(world);
	if (on == (was != entt::null))
		return;
	if (!on)
	{
		world.destroy(was);
		return;
	}
	const entt::entity wood = world.create();
	world.emplace<Sim::Transform>(wood);
	world.emplace<Sim::InFrame>(wood, GroundFrame());
	world.emplace<Physics::Body>(wood, Physics::Body{Physics::BodyKind::Static, std::string{kWood}});
}


entt::entity FindWood(const entt::registry &world)
{
	return FindShaped(world, kWood);
}
} // namespace Jettison::Sample
