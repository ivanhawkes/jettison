#include <jettison/physics/CollisionFile.h>
#include <jettison/physics/Components.h>
#include <jettison/physics/PhysicsWorld.h>

#include <jettison/serialise/Archive.h>
#include <jettison/sim/SimWorld.h>
#include <jettison/sim/Snapshot.h>
#include <jettison/test/Checks.h>
#include <jettison/test/Scratch.h>
#include <jettison/vfs/FileSystem.h>

#include "Fixture.h"

#include <doctest/doctest.h>

#include <glm/geometric.hpp>
#include <glm/gtc/constants.hpp>
#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <functional>
#include <limits>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

using namespace Jettison;
using Physics::Body;
using Physics::BodyKind;
using Physics::ShapeDefinition;
using Physics::ShapeKind;

namespace
{
const std::uint64_t kHalcyon = Sim::FrameId("Halcyon");


std::vector<glm::vec3> Cube(glm::vec3 centre, glm::vec3 half)
{
	std::vector<glm::vec3> corners;
	for (const float x : {-1.0f, 1.0f})
		for (const float y : {-1.0f, 1.0f})
			for (const float z : {-1.0f, 1.0f})
				corners.push_back(centre + half * glm::vec3{x, y, z});
	return corners;
}


// Two pods 1 m on a side, 4 m apart along x, with nothing between them, and a keel under them: a
// floor 5 m long and 1 m wide at y = -0.5, facing up.
ShapeDefinition Pods(bool keel)
{
	ShapeDefinition shape;
	shape.kind = ShapeKind::Compound;
	for (const float x : {-2.0f, 2.0f})
	{
		ShapeDefinition pod;
		pod.kind = ShapeKind::ConvexHull;
		pod.points = Cube({x, 0.0f, 0.0f}, glm::vec3{0.5f});
		shape.parts.push_back(pod);
	}
	if (keel)
	{
		ShapeDefinition floor;
		floor.kind = ShapeKind::Mesh;
		floor.vertices = {
		    {-2.5f, -0.5f, -0.5f}, {2.5f, -0.5f, -0.5f}, {2.5f, -0.5f, 0.5f}, {-2.5f, -0.5f, 0.5f}};
		floor.indices = {0, 2, 1, 0, 3, 2};
		shape.parts.push_back(floor);
	}
	return shape;
}


std::string Refusal(const ShapeDefinition &shape)
{
	return Test::Refusal<Serialise::FormatError>(
	    [&] { (void)Physics::WriteCollisionFile(shape, "collision/odd.collision"); });
}


struct Scratch : Test::Scratch
{
	Scratch() : Test::Scratch{"physics-collision"}
	{
		std::filesystem::create_directories(Path("collision"));
	}
};
} // namespace


TEST_CASE("Physics: a collision file is written the same twice and reads back as written")
{
	const ShapeDefinition pods = Pods(true);
	const std::vector<std::byte> bytes = Physics::WriteCollisionFile(pods, "collision/pods.collision");
	CHECK(Physics::WriteCollisionFile(pods, "collision/pods.collision") == bytes);

	const ShapeDefinition read = Physics::ReadCollisionFile(bytes, "collision/pods.collision");
	CHECK(read.kind == ShapeKind::Compound);
	REQUIRE(read.parts.size() == 3);
	CHECK(read.parts[0].kind == ShapeKind::ConvexHull);
	CHECK(read.parts[0].points == pods.parts[0].points);
	CHECK(read.parts[2].kind == ShapeKind::Mesh);
	CHECK(read.parts[2].vertices == pods.parts[2].vertices);
	CHECK(read.parts[2].indices == pods.parts[2].indices);
	CHECK(Physics::WriteCollisionFile(read, "collision/pods.collision") == bytes);
}


TEST_CASE("Physics: a collision file is a compound of hulls, meshes and height fields, nothing else")
{
	ShapeDefinition box;
	box.kind = ShapeKind::Box;
	CHECK(Refusal(box).find("'collision/odd.collision' is not a compound") != std::string::npos);
	ShapeDefinition empty;
	empty.kind = ShapeKind::Compound;
	CHECK(Refusal(empty).find("is a compound of no parts") != std::string::npos);
	ShapeDefinition round = Pods(false);
	round.parts[1].kind = ShapeKind::Sphere;
	CHECK(
	    Refusal(round).find("has a part, 1, that is not a convex hull, a mesh or a height field") !=
	    std::string::npos);

	// Bytes that are not a collision file, and a file of another version, name the path.
	const std::vector<std::byte> junk(16, std::byte{7});
	CHECK_THROWS_WITH_AS(
	    Physics::ReadCollisionFile(junk, "collision/junk.collision"),
	    doctest::Contains("'collision/junk.collision' does not read"), Serialise::FormatError);
	const std::vector<std::byte> later = Serialise::BinaryArchive::Write(Pods(false), {2});
	CHECK_THROWS_WITH_AS(
	    Physics::ReadCollisionFile(later, "collision/later.collision"),
	    doctest::Contains("'collision/later.collision' does not read"), Serialise::FormatError);
	Vfs::FileSystem files;
	CHECK_THROWS_WITH_AS(
	    Physics::ReadCollisionFile(files, "collision/none.collision"),
	    doctest::Contains("no collision file at 'collision/none.collision'"), std::runtime_error);
}


TEST_CASE(
    "Physics: a shape's triangles are where its body has them, named and closed, and so its bounds")
{
	ShapeDefinition box;
	box.halfExtents = {1.0f, 2.0f, 3.0f};
	box.offset = {10.0f, 0.0f, 0.0f};
	box.turn = glm::angleAxis(glm::radians(90.0f), glm::vec3{0.0f, 1.0f, 0.0f});
	box.surface = "metal";
	ShapeDefinition ball;
	ball.kind = ShapeKind::Sphere;
	ball.radius = 1.0f;
	ShapeDefinition sheet;
	sheet.kind = ShapeKind::Mesh;
	sheet.vertices = {{0.0f, 5.0f, 0.0f}, {0.0f, 5.0f, 1.0f}, {1.0f, 5.0f, 0.0f}};
	sheet.indices = {0, 1, 2};

	// The box twice, once in a compound within, moved up.
	ShapeDefinition inner;
	inner.kind = ShapeKind::Compound;
	inner.parts = {box, ball};
	inner.offset = {0.0f, 20.0f, 0.0f};
	inner.surface = "rubber";
	ShapeDefinition whole;
	whole.kind = ShapeKind::Compound;
	whole.parts = {box, sheet, inner};

	struct Extent
	{
		glm::vec3 least{std::numeric_limits<float>::max()};
		glm::vec3 greatest{std::numeric_limits<float>::lowest()};
		std::set<std::string> surfaces;
	};
	std::map<std::uint32_t, Extent> solids;
	for (const Physics::SurfaceTriangle &triangle : Physics::SurfaceTriangles("whole", whole))
	{
		Extent &extent = solids[triangle.solid];
		extent.surfaces.emplace(triangle.surface);
		for (const glm::vec3 &corner : triangle.corners)
		{
			extent.least = glm::min(extent.least, corner);
			extent.greatest = glm::max(extent.greatest, corner);
		}
	}
	REQUIRE(solids.size() == 4);
	const auto spans = [&](std::uint32_t solid, const glm::vec3 &least, const glm::vec3 &greatest)
	{
		CAPTURE(solid);
		CHECK(glm::distance(solids.at(solid).least, least) < 1e-4f);
		CHECK(glm::distance(solids.at(solid).greatest, greatest) < 1e-4f);
	};
	spans(0, {0.0f, 5.0f, 0.0f}, {1.0f, 5.0f, 1.0f});
	spans(1, {7.0f, -2.0f, -1.0f}, {13.0f, 2.0f, 1.0f});
	spans(2, {7.0f, 18.0f, -1.0f}, {13.0f, 22.0f, 1.0f});
	CHECK(solids.at(0).surfaces == std::set<std::string>{""});
	CHECK(solids.at(1).surfaces == std::set<std::string>{"metal"});
	CHECK(solids.at(3).surfaces == std::set<std::string>{"rubber"});

	Sim::SimWorld world{PhysicsTests::kStep, 1};
	PhysicsTests::Prepare(world);
	Physics::PhysicsWorld &physics = Physics::PhysicsWorld::Attach(world);
	physics.DefineShape("whole", whole);
	const auto [least, greatest] = physics.ShapeBounds("whole");
	CHECK(glm::distance(least, glm::vec3{-1.0f, -2.0f, -1.0f}) < 0.01f);
	CHECK(glm::distance(greatest, glm::vec3{13.0f, 22.0f, 1.0f}) < 0.01f);
	CHECK_THROWS_AS((void)physics.ShapeBounds("none"), std::invalid_argument);
	whole.parts.clear();
	CHECK_THROWS_AS((void)Physics::SurfaceTriangles("whole", whole), std::invalid_argument);
}


TEST_CASE("Physics: a convex hull's points are those that shape it, at most as many as asked")
{
	// A cube's corners, with points inside it and on its faces: the corners alone are kept, in the
	// order given.
	std::vector<glm::vec3> points = Cube(glm::vec3{0.0f}, glm::vec3{1.0f});
	points.insert(points.begin() + 3, glm::vec3{0.1f, 0.2f, 0.3f});
	points.emplace_back(1.0f, 0.0f, 0.0f);
	std::vector<glm::vec3> corners = Cube(glm::vec3{0.0f}, glm::vec3{1.0f});
	CHECK(Physics::ConvexHullPoints(points, 32) == corners);

	// Its triangles hold its 8 cubic metres, so all face outward.
	const std::vector<std::uint32_t> triangles = Physics::ConvexHullTriangles(points);
	float volume = 0.0f;
	for (std::size_t corner = 0; corner + 2 < triangles.size(); corner += 3)
		volume += glm::dot(
		              points.at(triangles[corner]),
		              glm::cross(points.at(triangles[corner + 1]), points.at(triangles[corner + 2]))) /
		          6.0f;
	CHECK(volume == doctest::Approx(8.0f));

	// A sphere of 500 points is simplified to the bound, every point kept one of those given.
	std::vector<glm::vec3> sphere;
	for (int index = 0; index < 500; ++index)
	{
		const float y = 1.0f - 2.0f * (static_cast<float>(index) + 0.5f) / 500.0f;
		const float ring = std::sqrt(1.0f - y * y);
		const float angle = static_cast<float>(index) * glm::pi<float>() * (3.0f - std::sqrt(5.0f));
		sphere.emplace_back(ring * std::cos(angle), y, ring * std::sin(angle));
	}
	const std::vector<glm::vec3> simplified = Physics::ConvexHullPoints(sphere, 24);
	CHECK(simplified.size() <= 24);
	CHECK(simplified.size() >= 4);
	for (const glm::vec3 &point : simplified)
		CHECK(std::ranges::find(sphere, point) != sphere.end());
	CHECK(Physics::ConvexHullPoints(sphere, 24) == simplified);

	// Points on a plane make a flat convex hull of its outline; points on a line make none.
	const std::vector<glm::vec3> flat{{0, 0, 0}, {1, 0, 0}, {0.5f, 0, 0.5f}, {1, 0, 1}, {0, 0, 1}};
	CHECK(
	    Physics::ConvexHullPoints(flat, 32) ==
	    std::vector<glm::vec3>{flat[0], flat[1], flat[3], flat[4]});
	Sim::SimWorld world{1.0 / 60.0, 1};
	ShapeDefinition sheet;
	sheet.kind = ShapeKind::ConvexHull;
	sheet.points = Physics::ConvexHullPoints(flat, 32);
	CHECK_NOTHROW(Physics::PhysicsWorld::Attach(world).DefineShape("sheet", sheet));
	const std::vector<glm::vec3> line{{0, 0, 0}, {1, 0, 0}, {2, 0, 0}, {3, 0, 0}};
	CHECK_THROWS_AS(Physics::ConvexHullPoints(line, 32), std::invalid_argument);
	CHECK_THROWS_AS(Physics::ConvexHullPoints(corners, 3), std::invalid_argument);
}


TEST_CASE("Physics: a body collides as the collision file it is read from, where its box would not")
{
	const Scratch scratch;
	scratch.Put("collision/pods.collision", Physics::WriteCollisionFile(Pods(true), "pods"));
	Vfs::FileSystem files;
	files.AddMount({"base", scratch.Directory(), false});

	Sim::RegisterTypes();
	Sim::SimWorld world{1.0 / 60.0, 1};
	world.RegisterComponent<Sim::Transform>();
	world.RegisterComponent<Sim::InFrame>();
	Physics::PhysicsWorld &physics = Physics::PhysicsWorld::Attach(world);
	physics.DefineShape("pods", Physics::ReadCollisionFile(files, "collision/pods.collision"));
	ShapeDefinition box;
	box.kind = ShapeKind::Box;
	box.halfExtents = {2.5f, 0.5f, 0.5f};
	physics.DefineShape("box", box);

	entt::registry &registry = world.Registry();
	for (const auto &[shape, z] : {std::pair{"pods", 0.0}, std::pair{"box", 20.0}})
	{
		const entt::entity entity = registry.create();
		registry.emplace<Sim::Transform>(entity, Sim::Transform{{0.0, 0.0, z}});
		registry.emplace<Sim::InFrame>(entity, kHalcyon);
		registry.emplace<Body>(entity, Body{BodyKind::Static, shape});
	}

	world.Step();

	const std::optional<Physics::CastHit> pod =
	    physics.CastRay(kHalcyon, {2.0, 10.0, 0.0}, {0.0, -1.0, 0.0}, 20.0);
	REQUIRE(pod);
	CHECK(pod->distance == doctest::Approx(9.5).epsilon(1e-4));
	CHECK(pod->part == 1);
	const std::optional<Physics::CastHit> between =
	    physics.CastRay(kHalcyon, {0.0, 10.0, 0.0}, {0.0, -1.0, 0.0}, 20.0);
	REQUIRE(between);
	CHECK(between->distance == doctest::Approx(10.5).epsilon(1e-4));
	CHECK(between->part == 2);
	const std::optional<Physics::CastHit> boxed =
	    physics.CastRay(kHalcyon, {0.0, 10.0, 20.0}, {0.0, -1.0, 0.0}, 20.0);
	REQUIRE(boxed);
	CHECK(boxed->distance == doctest::Approx(9.5).epsilon(1e-4));

	// The shape alone, in its own axes, with no body of it: the same pod's top, the right pod's
	// outer side met by a ray in across it, and nothing above it all.
	const std::optional<Physics::CastHit> top =
	    physics.CastRayOnShape("pods", {2.0, 10.0, 0.0}, {0.0, -1.0, 0.0}, 20.0);
	REQUIRE(top);
	CHECK(top->entity == entt::null);
	CHECK(top->distance == doctest::Approx(9.5).epsilon(1e-4));
	CHECK(top->part == 1);
	const std::optional<Physics::CastHit> side =
	    physics.CastRayOnShape("pods", {10.0, 0.2, 0.1}, {-1.0, 0.0, 0.0}, 20.0);
	REQUIRE(side);
	CHECK(side->point.x == doctest::Approx(2.5).epsilon(1e-4));
	CHECK(side->point.y == doctest::Approx(0.2));
	CHECK(side->normal.x == doctest::Approx(1.0f));
	CHECK(side->part == 1);
	CHECK_FALSE(physics.CastRayOnShape("pods", {0.0, 10.0, 0.0}, {0.0, 1.0, 0.0}, 20.0));
	CHECK_THROWS_AS(
	    physics.CastRayOnShape("missing", {0.0, 10.0, 0.0}, {0.0, -1.0, 0.0}, 20.0),
	    std::invalid_argument);
	CHECK_THROWS_AS(
	    physics.CastRayOnShape("pods", {0.0, 10.0, 0.0}, {0.0, 0.0, 0.0}, 20.0), std::invalid_argument);

	// A crate dropped onto a pod rests on it, and one dropped between the pods falls past them to
	// the keel, a metre lower; the box of their size would hold both up at its top.
	ShapeDefinition crate;
	crate.kind = ShapeKind::Box;
	crate.halfExtents = glm::vec3{0.2f};
	physics.DefineShape("crate", crate);
	std::vector<entt::entity> crates;
	for (const double x : {2.0, 0.0})
	{
		const entt::entity entity = registry.create();
		registry.emplace<Sim::Transform>(entity, Sim::Transform{{x, 3.0, 0.0}});
		registry.emplace<Sim::InFrame>(entity, kHalcyon);
		Body body{BodyKind::Dynamic, "crate", 10.0f};
		registry.emplace<Body>(entity, body);
		crates.push_back(entity);
	}

	// Gravity is the game's frame model's, and this world has none: the crates are pushed down.
	for (const entt::entity entity : crates)
		registry.emplace_or_replace<Physics::Velocity>(
		    entity, glm::vec3{0.0f, -2.0f, 0.0f}, glm::vec3{0.0f});
	for (int step = 0; step < 180; ++step)
		world.Step();
	CHECK(registry.get<Sim::Transform>(crates[0]).position.y > 0.6);
	CHECK(registry.get<Sim::Transform>(crates[1]).position.y < 0.0);
	CHECK(registry.get<Sim::Transform>(crates[1]).position.y > -0.5);
}


TEST_CASE("Physics: a continuous body whose shape has a flat part is refused, made or loaded")
{
	ShapeDefinition flat = Pods(false);
	ShapeDefinition sheet;
	sheet.kind = ShapeKind::ConvexHull;
	sheet.points = {{-2.0f, 0.0f, -2.0f}, {2.0f, 0.0f, -2.0f}, {2.0f, 0.0f, 2.0f}, {-2.0f, 0.0f, 2.0f}};
	flat.parts.push_back(sheet);
	const auto make = [](Sim::SimWorld &world, const ShapeDefinition &shape)
	{
		world.RegisterComponent<Sim::Transform>();
		world.RegisterComponent<Sim::InFrame>();
		Physics::PhysicsWorld::Attach(world).DefineShape(
		    "rover", Physics::ReadCollisionFile(
		                 Physics::WriteCollisionFile(shape, "collision/rover.collision"),
		                 "collision/rover.collision"));
	};
	const auto add = [](Sim::SimWorld &world)
	{
		entt::registry &registry = world.Registry();
		const entt::entity rover = registry.create();
		registry.emplace<Sim::Transform>(rover);
		registry.emplace<Sim::InFrame>(rover, kHalcyon);
		registry.emplace<Physics::Velocity>(rover, glm::vec3{5.0f, 0.0f, 0.0f}, glm::vec3{0.0f});
		Body body{BodyKind::Dynamic, "rover", 10.0f};
		body.continuous = true;
		registry.emplace<Body>(rover, body);
		return rover;
	};
	Sim::RegisterTypes();

	Sim::SimWorld world{1.0 / 60.0, 1};
	make(world, flat);
	const entt::entity rover = add(world);
	CHECK_THROWS_WITH_AS(
	    world.Step(), doctest::Contains("its shape 'rover' has a flat part"), std::invalid_argument);

	// Not swept, it needs no thickness.
	world.Registry().get<Body>(rover).continuous = false;
	world.Step();
	CHECK(world.Registry().get<Sim::Transform>(rover).position.x > 0.0);

	// A save whose rover was solid, loaded where it is not.
	Sim::SimWorld solid{1.0 / 60.0, 1};
	make(solid, Pods(false));
	add(solid);
	solid.Step();
	Sim::SimWorld loaded{1.0 / 60.0, 1};
	make(loaded, flat);
	CHECK_THROWS_WITH_AS(
	    loaded.Load(solid.Save()), doctest::Contains("its shape 'rover' has a flat part"),
	    Serialise::FormatError);
}


namespace
{
// A dish of so many squares a side, a metre each, its corner at the origin.
ShapeDefinition Dish(int squares)
{
	ShapeDefinition dish;
	dish.kind = ShapeKind::Mesh;
	const auto across = static_cast<std::uint32_t>(squares) + 1;
	for (std::uint32_t z = 0; z < across; ++z)
		for (std::uint32_t x = 0; x < across; ++x)
		{
			const auto from = [&](std::uint32_t along)
			{ return static_cast<float>(along) - static_cast<float>(squares) / 2.0f; };
			dish.vertices.emplace_back(
			    x, 0.08f * (from(x) * from(x) + from(z) * from(z)) + 0.05f * static_cast<float>(x % 3),
			    z);
		}
	for (std::uint32_t z = 0; z + 1 < across; ++z)
		for (std::uint32_t x = 0; x + 1 < across; ++x)
		{
			const std::uint32_t at = (z * across) + x;
			for (const std::uint32_t corner :
			     {at, at + across, at + across + 1, at, at + across + 1, at + 1})
				dish.indices.push_back(corner);
		}
	return dish;
}


ShapeDefinition Whole(const ShapeDefinition &part)
{
	ShapeDefinition whole;
	whole.kind = ShapeKind::Compound;
	whole.parts = {part};
	return whole;
}


struct InDish
{
	explicit InDish(const ShapeDefinition &dish)
	{
		PhysicsTests::Prepare(world);
		physics.DefineFrame(kHalcyon, std::make_unique<Down>());
		physics.DefineShape("dish", dish);
		physics.DefineShape("crate", PhysicsTests::Box(glm::vec3{0.4f}));
		ShapeDefinition ball;
		ball.kind = ShapeKind::Sphere;
		physics.DefineShape("ball", ball);
		Add("dish", {}, BodyKind::Static);
	}


	void Add(const std::string &shape, const glm::dvec3 &at, BodyKind kind = BodyKind::Dynamic)
	{
		entt::registry &registry = world.Registry();
		const entt::entity entity = registry.create();
		registry.emplace<Sim::Transform>(entity, Sim::Transform{at});
		registry.emplace<Sim::InFrame>(entity, kHalcyon);
		registry.emplace<Body>(entity, Body{kind, shape, 20.0f});
		if (kind == BodyKind::Dynamic)
			registry.emplace<Physics::Velocity>(entity);
	}


	class Down final : public Physics::FrameModel
	{
	  public:
		bool HasBody(std::string_view /*body*/) const override
		{
			return false;
		}


		Sim::Transform BodyAt(std::string_view /*body*/, double /*simSeconds*/) const override
		{
			return {};
		}


		std::function<glm::dvec3(const glm::dvec3 &)> GravityAt(double /*simSeconds*/) const override
		{
			return [](const glm::dvec3 &) { return PhysicsTests::kGravity; };
		}
	};

	Sim::SimWorld world{PhysicsTests::kStep, 1};
	Physics::PhysicsWorld &physics{Physics::PhysicsWorld::Attach(world)};
};


// A number put at a place in what Jolt keeps of a mesh's tree, which comes after its kind, user data
// and length.
constexpr std::size_t kTree = 13;

void Put(ShapeDefinition &mesh, std::size_t at, std::uint32_t value)
{
	std::memcpy(mesh.built->bytes.data() + kTree + at, &value, sizeof value);
}


std::uint32_t Get(const ShapeDefinition &mesh, std::size_t at)
{
	std::uint32_t value = 0;
	std::memcpy(&value, mesh.built->bytes.data() + kTree + at, sizeof value);
	return value;
}


// Where the header has what leads to the root, the first node, and the first of its four ways on.
constexpr std::size_t kRoot = 24;
constexpr std::size_t kNodes = 56;
constexpr std::size_t kWays = 48;
constexpr std::uint32_t kNone = 0xf0000000;
} // namespace


TEST_CASE("Physics: a mesh kept as Jolt built it is the same to a ray, a triangle's reader and a world")
{
	ShapeDefinition dish = Dish(12);
	dish.surface = "rock";
	const ShapeDefinition kept = Physics::BuiltParts("dish", Whole(dish));
	CHECK(kept.parts[0].vertices.empty());
	CHECK(kept.parts[0].indices.empty());
	const std::vector<std::byte> bytes = Physics::WriteCollisionFile(kept, "collision/dish.collision");
	CHECK(
	    Physics::WriteCollisionFile(
	        Physics::BuiltParts("again", Whole(dish)), "collision/dish.collision") == bytes);
	const ShapeDefinition read = Physics::ReadCollisionFile(bytes, "collision/dish.collision");

	InDish built{Whole(dish)};
	InDish same{read};
	for (InDish *pWorld : {&built, &same})
		for (int index = 0; index < 12; ++index)
			pWorld->Add(
			    index % 2 == 0 ? "ball" : "crate",
			    {2.0 + index % 4 * 2.3, 5.0 + index * 0.5, 2.0 + index % 3 * 3.1});
	for (int step = 0; step < 300; ++step)
	{
		CAPTURE(step);
		built.world.Step();
		same.world.Step();
		REQUIRE(same.world.StateHash() == built.world.StateHash());
	}
	for (int index = 0; index < 300; ++index)
	{
		const glm::dvec3 from{0.1 + index * 0.039, 20.0, 11.9 - index * 0.031};
		const auto was = built.physics.CastRayOnShape("dish", from, {0.0, -1.0, 0.0}, 40.0);
		const auto now = same.physics.CastRayOnShape("dish", from, {0.0, -1.0, 0.0}, 40.0);
		REQUIRE(was);
		REQUIRE(now);
		CHECK(now->distance == was->distance);
	}
	const ShapeDefinition whole = Whole(dish);
	const std::vector<Physics::SurfaceTriangle> was = Physics::SurfaceTriangles("dish", whole);
	const std::vector<Physics::SurfaceTriangle> now = Physics::SurfaceTriangles("dish", read);
	CHECK(now.size() == 288);
	CHECK(
	    std::ranges::equal(
	        was, now, [](const auto &left, const auto &right)
	        { return left.corners == right.corners && left.surface == right.surface; }));

	// It holds all its vertices, if not as closely.
	for (const glm::vec3 &vertex : dish.vertices)
		CHECK(same.physics.ShapeRadius("dish") >= glm::length(glm::dvec3{vertex}) - 1.0e-4);
}


TEST_CASE(
    "Physics: a kept mesh of another Jolt is refused by name, and a damaged one before Jolt reads it")
{
	const ShapeDefinition kept = Physics::BuiltParts("dish", Whole(Dish(12))).parts.front();
	const ShapeDefinition leaf = Physics::BuiltParts("leaf", Whole(Dish(1))).parts.front();
	Sim::SimWorld world{PhysicsTests::kStep, 1};
	Physics::PhysicsWorld &physics = Physics::PhysicsWorld::Attach(world);
	const auto says = [&](ShapeDefinition odd, const auto &damage, std::string_view what)
	{
		damage(odd);
		const std::string said =
		    Test::Refusal<std::invalid_argument>([&] { physics.DefineShape("odd", odd); });
		CAPTURE(what);
		CAPTURE(said);
		CHECK(said.find("shape 'odd'") != std::string::npos);
		CHECK(said.find(what) != std::string::npos);
	};
	const auto put = [](std::size_t at, std::uint32_t value)
	{ return [=](ShapeDefinition &odd) { Put(odd, at, value); }; };

	// Another Jolt's, and before anything in it is looked at.
	says(kept, [](ShapeDefinition &odd) { odd.built->jolt += 0x100; }, "is of Jolt 5.7.0");
	says(
	    kept,
	    [](ShapeDefinition &odd)
	    {
		    odd.built->jolt += 0x100;
		    odd.built->bytes.clear();
	    },
	    "is of Jolt 5.7.0");
	says(kept, [](ShapeDefinition &odd) { odd.built->bytes[0] = 255; }, "is not of its kind");
	says(kept, [](ShapeDefinition &odd) { odd.kind = ShapeKind::ConvexHull; }, "is not of its kind");

	// A false length, and a short file.
	says(kept, [](ShapeDefinition &odd) { odd.built->bytes[12] = 0xff; }, "says it is");
	says(kept, [](ShapeDefinition &odd) { odd.built->bytes.pop_back(); }, "says it is");
	for (std::size_t length = 0; length < kept.built->bytes.size(); length += 5)
		says(kept, [&](ShapeDefinition &odd) { odd.built->bytes.resize(length); }, "as Jolt built it");
	for (std::size_t length = 0; length < leaf.built->bytes.size() - kTree; ++length)
		says(
		    leaf,
		    [&](ShapeDefinition &odd)
		    {
			    odd.built->bytes.resize(kTree + length);
			    odd.built->bytes[9] = static_cast<std::uint8_t>(length);
		    },
		    "as Jolt built it");

	// Its box, and where its vertices are.
	says(kept, put(0, 0x7fc00000), "has a box that is none");
	says(kept, put(12, 0xc2000000), "has a box that is none");
	says(kept, put(32, 0x7f800000), "has vertices that are nowhere");
	says(kept, put(44, 0xbf800000), "has vertices that are nowhere");
	says(kept, put(44, 0x7f000000), "has vertices that are nowhere");

	// Offsets: past the end, into the header, and to a node that runs past the end.
	const std::size_t ways = kNodes + kWays;
	says(kept, put(kRoot, 0x0fffffff), "which is not within");
	says(kept, put(ways, 0x0fffffff), "which is not within");
	says(kept, put(ways, 0), "leads to 0");
	const auto last = static_cast<std::uint32_t>((kept.built->bytes.size() - kTree) / 4 - 2);
	says(kept, put(ways, last), "a node at");
	says(kept, put(ways, last | 0x80000000), "has a leaf at");

	// A node reached twice: by itself, and by two ways.
	says(kept, put(ways, Get(kept, kRoot)), "leads to 56 twice");
	says(kept, put(ways + 4, Get(kept, ways)), "twice");

	// A chain of nodes, each leading to the next alone, as deep as Jolt walks and one deeper.
	const auto chain = [](std::uint32_t nodes)
	{
		return [=](ShapeDefinition &odd)
		{
			const auto start = static_cast<std::uint32_t>(odd.built->bytes.size() - kTree);
			odd.built->bytes.resize(odd.built->bytes.size() + nodes * 64);
			const auto length = static_cast<std::uint32_t>(odd.built->bytes.size() - kTree);
			std::memcpy(odd.built->bytes.data() + 9, &length, sizeof length);
			for (std::uint32_t node = 0; node < nodes; ++node)
				for (std::uint32_t way = 0; way < 4; ++way)
					Put(odd, start + node * 64 + kWays + way * 4,
					    way == 0 && node + 1 < nodes ? (start + (node + 1) * 64) / 4 : kNone);
			Put(odd, kRoot, start / 4);
		};
	};
	says(kept, chain(43), "is over 42 nodes deep");
	says(kept, chain(42), "names its leaves by");

	// A leaf: how many triangles, what is the user's, where its vertices are, which of them, and two
	// corners at one.
	REQUIRE(Get(leaf, kRoot) == (0x20000000 | kNodes / 4));
	says(leaf, put(kRoot, 0x90000000 | kNodes / 4), "has a leaf of 9 triangles");
	says(leaf, put(kNodes, Get(leaf, kNodes) | 0x20000000), "of the user's");
	says(leaf, put(kNodes, 0x1fffffff), "has a vertex at");
	says(
	    leaf, [](ShapeDefinition &odd) { odd.built->bytes[kTree + kNodes + 4] = 200; },
	    "has a vertex at");
	says(
	    leaf, [](ShapeDefinition &odd)
	    { odd.built->bytes[kTree + kNodes + 4] = odd.built->bytes[kTree + kNodes + 8]; },
	    "two corners at one place");
	says(
	    leaf, [](ShapeDefinition &odd) { odd.built->bytes[kTree + 28] = 31; },
	    "names its leaves by 31 bits");
}


TEST_CASE("Physics: with any byte of a kept mesh changed, it is refused or is a mesh of some triangles")
{
	const ShapeDefinition kept = Physics::BuiltParts("dish", Whole(Dish(4))).parts.front();
	std::size_t taken = 0;
	for (std::size_t at = 0; at < kept.built->bytes.size(); ++at)
		for (const std::uint8_t change : {std::uint8_t{1}, std::uint8_t{128}, std::uint8_t{255}})
		{
			CAPTURE(at);
			CAPTURE(change);
			ShapeDefinition odd = kept;
			odd.built->bytes[at] ^= change;
			std::optional<InDish> world;
			try
			{
				world.emplace(odd);
			}
			catch (const std::invalid_argument &)
			{
				continue;
			}
			++taken;
			world->Add("ball", {2.1, 2.0, 1.9});
			world->Add("crate", {1.2, 2.6, 2.4});
			PhysicsTests::Run(world->world, 0.5);
			for (double x = 0.1; x < 4.0; x += 0.7)
				(void)world->physics.CastRayOnShape(
				    "dish", {x, 20.0, 4.03 - x}, {0.0, -1.0, 0.0}, 40.0);
			CHECK(Physics::SurfaceTriangles("dish", odd).size() <= 32);
		}
	CHECK(taken > 100);
}
