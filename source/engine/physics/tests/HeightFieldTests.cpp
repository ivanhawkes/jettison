#include "Fixture.h"

#include <doctest/doctest.h>
#include <glm/geometric.hpp>

#include <jettison/core/Hash.h>
#include <jettison/physics/CollisionFile.h>
#include <jettison/physics/Components.h>
#include <jettison/physics/PhysicsWorld.h>
#include <jettison/physics/SnapshotPicker.h>
#include <jettison/serialise/Archive.h>
#include <jettison/sim/SimWorld.h>
#include <jettison/sim/Snapshot.h>
#include <jettison/test/Checks.h>

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <limits>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

using namespace Jettison;
using namespace Jettison::PhysicsTests;
using Physics::HeightField;
using Physics::ShapeDefinition;
using Physics::ShapeKind;

namespace
{
const std::uint64_t kHills = Sim::FrameId("hills");

// Two fields side by side along X, each this many squares of a metre: the join is at x = kSquares.
constexpr int kSquares = 32;
constexpr float kRange = 8.0f;

// Level within this of z = 0, and rolling past it.
constexpr int kLevel = 10;


class HillsModel final : public Physics::FrameModel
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
		return [](const glm::dvec3 &) { return kGravity; };
	}
};


std::uint16_t Sample(int x, int z)
{
	const double past = std::max(z - kLevel, 0) / 6.0;
	const double height = std::min(past, 1.0) * 1.5 * std::sin(x * 0.31) * std::cos(z * 0.23);
	return static_cast<std::uint16_t>(
	    std::lround((height + kRange) / (2.0 * kRange) * std::numeric_limits<std::uint16_t>::max()));
}


HeightField Field(int fromX)
{
	HeightField field{kSquares + 1, 1.0f, -kRange, kRange, {}};
	for (int z = 0; z <= kSquares; ++z)
		for (int x = 0; x <= kSquares; ++x)
			field.heights.push_back(Sample(fromX + x, z));
	return field;
}


ShapeDefinition Ground(HeightField field)
{
	ShapeDefinition shape;
	shape.kind = ShapeKind::HeightField;
	shape.heightField = std::move(field);
	return shape;
}


// It as Jolt builds it, as a file keeps it.
ShapeDefinition Kept(const ShapeDefinition &ground)
{
	ShapeDefinition whole;
	whole.kind = ShapeKind::Compound;
	whole.parts = {ground};
	return Physics::BuiltParts("kept", whole).parts.front();
}


struct Hills
{
	explicit Hills(bool kept = false)
	{
		const auto ground = [kept](int fromX)
		{
			const ShapeDefinition built = Ground(Field(fromX));
			return kept ? Kept(built) : built;
		};
		Prepare(world);
		physics = &Physics::PhysicsWorld::Attach(world);
		physics->DefineFrame(kHills, std::make_unique<HillsModel>());
		physics->DefineShape("left", ground(0));
		physics->DefineShape("right", ground(kSquares));
		physics->DefineShape("crate", Box(glm::vec3{0.4f}));
		ShapeDefinition ball;
		ball.kind = ShapeKind::Sphere;
		ball.radius = 0.5f;
		physics->DefineShape("ball", ball);
		Add("left", {0.0, 0.0, 0.0}, Physics::BodyKind::Static);
		Add("right", {kSquares, 0.0, 0.0}, Physics::BodyKind::Static);
	}


	entt::entity Add(
	    const std::string &shape, const glm::dvec3 &at,
	    Physics::BodyKind kind = Physics::BodyKind::Dynamic, const glm::vec3 &velocity = {})
	{
		entt::registry &registry = world.Registry();
		const entt::entity entity = registry.create();
		registry.emplace<Sim::Transform>(entity, Sim::Transform{at});
		registry.emplace<Sim::InFrame>(entity, kHills);
		registry.emplace<Physics::Body>(entity, Physics::Body{kind, shape, 20.0f});
		if (kind == Physics::BodyKind::Dynamic)
			registry.emplace<Physics::Velocity>(entity, velocity, glm::vec3{0.0f});
		return entity;
	}


	double Down(double x, double z) const
	{
		const auto hit = physics->CastRay(kHills, {x, 20.0, z}, {0.0, -1.0, 0.0}, 40.0);
		return hit ? 20.0 - hit->distance : std::numeric_limits<double>::quiet_NaN();
	}


	Sim::SimWorld world{kStep, 1};
	Physics::PhysicsWorld *physics{nullptr};
};


// Crates and balls over the join, down the slopes and into one another.
void Scatter(Hills &hills)
{
	for (int index = 0; index < 12; ++index)
		hills.Add(
		    index % 3 == 0 ? "ball" : "crate",
		    {kSquares - 9.0 + index * 1.5, 3.0 + index * 0.4, 14.0 + index % 4 * 3.0},
		    Physics::BodyKind::Dynamic, {index % 2 == 0 ? 3.0f : -3.0f, 0.0f, 0.5f});
}
} // namespace


TEST_CASE("Height field: a ray meets each triangle of a square where its samples put it")
{
	Hills hills;
	hills.world.Step();
	const HeightField field = Field(0);
	const auto sample = [&](int x, int z) { return double{Physics::HeightOf(field, Sample(x, z))}; };
	double furthest = 0.0;
	for (int z = 0; z < kSquares; ++z)
		for (int x = 0; x < 2 * kSquares; ++x)
		{
			// The square is cut from its corner of least X and Z to the one across.
			const double far = sample(x + 1, z + 1);
			const double beside = sample(x, z) * 0.25 + sample(x + 1, z) * 0.5 + far * 0.25;
			const double below = sample(x, z) * 0.25 + sample(x, z + 1) * 0.5 + far * 0.25;
			furthest = std::max(
			    {furthest, std::abs(hills.Down(x + 0.75, z + 0.25) - beside),
			     std::abs(hills.Down(x + 0.25, z + 0.75) - below)});
		}
	MESSAGE("a ray met the ground within ", furthest * 1000.0, " mm of its samples");
	CHECK(furthest < 0.0015);

	// Neither field reaches past its last sample.
	CHECK(std::isnan(hills.Down(-0.1, 5.0)));
	CHECK(std::isnan(hills.Down(2.0 * kSquares + 0.1, 5.0)));
	CHECK_FALSE(std::isnan(hills.Down(kSquares, 5.0)));

	// The least there is: one square.
	hills.physics->DefineShape("square", Ground({2, 1.0f, -kRange, kRange, {0, 0, 65535, 65535}}));
	const auto square =
	    hills.physics->CastRayOnShape("square", {0.5, 20.0, 0.5}, {0.0, -1.0, 0.0}, 40.0);
	REQUIRE(square);
	CHECK(std::abs(square->distance - 20.0) < 0.001);
}


TEST_CASE("Height field: a crate slides over the join of two without a bump, and a ball as over either")
{
	// Each the same way over the join and over the middle of one.
	struct Ride
	{
		double highest{0.0};
		float lift{0.0f};
		float turn{0.0f};
	};
	const auto ride = [](const std::string &shape, double stands, double from)
	{
		Hills hills;
		const entt::entity body =
		    hills.Add(shape, {from, stands, 5.3}, Physics::BodyKind::Dynamic, {8.0f, 0.0f, 0.3f});
		const entt::registry &registry = hills.world.Registry();
		Ride ride;
		for (int step = 0; step < 90; ++step)
		{
			hills.world.Step();
			const auto &velocity = registry.get<Physics::Velocity>(body);
			ride.highest =
			    std::max(ride.highest, registry.get<Sim::Transform>(body).position.y - stands);
			ride.lift = std::max(ride.lift, velocity.linear.y);
			ride.turn = std::max(ride.turn, glm::length(velocity.angular));
		}
		CHECK(registry.get<Sim::Transform>(body).position.x > from + 8.0);
		return ride;
	};
	const Ride crate = ride("crate", 0.4, kSquares - 4.0);
	MESSAGE(
	    "crate rose ", crate.highest * 1000.0, " mm, at ", crate.lift, " m/s, turning at ", crate.turn);
	CHECK(crate.highest < 0.0005);
	CHECK(crate.lift < 0.001f);
	CHECK(crate.turn < 0.001f);

	// Jolt lets a ball feel the edges between a flat floor's triangles, a join's no more than those.
	const Ride over = ride("ball", 0.5, kSquares - 4.0);
	const Ride within = ride("ball", 0.5, kSquares / 2.0 - 6.0);
	MESSAGE("ball rose ", over.highest * 1000.0, " mm over the join, ", within.highest * 1000.0);
	CHECK(over.highest < within.highest + 0.001);
	CHECK(over.lift < within.lift + 0.01f);
}


TEST_CASE("Height field: a world saved among them goes on to the bit, the same in every build")
{
	Hills before;
	Scatter(before);
	Run(before.world, 1.0);
	const std::vector<std::byte> save = before.world.Save();
	Hills hills;
	hills.world.Load(save);
	Hills loaded;
	loaded.world.Load(save);
	CHECK(loaded.world.Save() == save);
	for (int step = 0; step < 240; ++step)
	{
		CAPTURE(step);
		hills.world.Step();
		loaded.world.Step();
		REQUIRE(loaded.world.StateHash() == hills.world.StateHash());
	}

	// The same in every build of the engine: a change of it is a change of what a height field is, of
	// what a world saves, or of Jolt.
	CHECK(hills.world.StateHash() == 0xf0edaba14961a178ull);

	// What a ray meets is alike too, to the bit.
	std::uint64_t met = 0;
	for (int index = 0; index < 500; ++index)
		met = Core::HashCombine(
		    met, std::bit_cast<std::uint64_t>(hills.Down(0.1 + index * 0.1277, 0.1 + index * 0.0631)));
	CHECK(met == 0x167dba996ce9d48bull);
}


TEST_CASE("Height field: a collision file holds one, and reads back as written")
{
	ShapeDefinition file;
	file.kind = ShapeKind::Compound;
	file.parts.push_back(Ground(Field(0)));
	const std::vector<std::byte> bytes = Physics::WriteCollisionFile(file, "collision/hills.collision");
	const ShapeDefinition read = Physics::ReadCollisionFile(bytes, "collision/hills.collision");
	REQUIRE(read.parts.size() == 1);
	CHECK(read.parts[0].kind == ShapeKind::HeightField);
	REQUIRE(read.parts[0].heightField);
	CHECK(read.parts[0].heightField->heights == Field(0).heights);
	CHECK(read.parts[0].heightField->lowest == -kRange);
	CHECK(Physics::WriteCollisionFile(read, "collision/hills.collision") == bytes);

	// The compound of it alone is what it is.
	Hills hills;
	hills.physics->DefineShape("file", read);
	constexpr glm::dvec3 kOver{4.25, 20.0, 20.5};
	const auto hit = hills.physics->CastRayOnShape("file", kOver, {0.0, -1.0, 0.0}, 40.0);
	const auto alone = hills.physics->CastRayOnShape("left", kOver, {0.0, -1.0, 0.0}, 40.0);
	REQUIRE(hit);
	REQUIRE(alone);
	CHECK(hit->distance == alone->distance);
}


TEST_CASE("Height field: a cast names what the square it meets is of, by a world, a picker and a file")
{
	// Three of them in a pattern with no symmetry, so that no two ways round agree.
	HeightField field = Field(0);
	field.surfaces = {"grass", "gravel", "rock"};
	const auto surfaceAt = [](int x, int z) { return static_cast<std::uint8_t>((x * 2 + z * z) % 3); };
	for (int z = 0; z < kSquares; ++z)
		for (int x = 0; x < kSquares; ++x)
			field.squares.push_back(surfaceAt(x, z));
	ShapeDefinition ball;
	ball.kind = ShapeKind::Sphere;
	ball.offset = {4.5f, 10.0f, 4.5f};
	ShapeDefinition file;
	file.kind = ShapeKind::Compound;
	file.surface = "earth";
	file.parts = {ball, Ground(field)};
	ShapeDefinition painted = file;
	painted.parts.erase(painted.parts.begin());
	const ShapeDefinition read = Physics::ReadCollisionFile(
	    Physics::WriteCollisionFile(painted, "collision/painted.collision"),
	    "collision/painted.collision");
	CHECK(read.parts[0].heightField->squares == field.squares);

	Hills hills;
	hills.physics->DefineShape("painted", file);
	Physics::SnapshotPicker picker{*hills.physics};
	const entt::entity ground = hills.Add("painted", {100.0, 0.0, 0.0}, Physics::BodyKind::Static);
	hills.world.Step();
	const auto &body = hills.world.Registry().get<Physics::Body>(ground);
	std::size_t wrong = 0;
	for (int z = 0; z < kSquares; ++z)
		for (int x = 0; x < kSquares; ++x)
		{
			// Both of the square's triangles.
			for (const glm::dvec2 &in : {glm::dvec2{0.2, 0.7}, glm::dvec2{0.7, 0.2}})
			{
				const auto hit = hills.physics->CastRay(
				    kHills, {100.0 + x + in.x, 8.0, z + in.y}, {0.0, -1.0, 0.0}, 40.0);
				REQUIRE(hit);
				const std::string &expected = field.surfaces[surfaceAt(x, z)];
				if (hit->part != 1 || Physics::SurfaceOf(file, hit->part, hit->surface) != expected ||
				    picker.SurfaceOf(body, hit->part, hit->surface) != expected)
					++wrong;
			}
		}
	CHECK(wrong == 0);
	const auto above = hills.physics->CastRay(kHills, {104.5, 20.0, 4.5}, {0.0, -1.0, 0.0}, 40.0);
	REQUIRE(above);
	CHECK(picker.SurfaceOf(body, above->part, above->surface) == "earth");

	const auto refusal = [&](const HeightField &odd)
	{
		return Test::Refusal<std::invalid_argument>(
		    [&] { hills.physics->DefineShape("odd", Ground(odd)); });
	};
	HeightField odd = field;
	odd.squares.pop_back();
	CHECK(refusal(odd).find("do not each name one of its 3 surfaces") != std::string::npos);
	odd = field;
	odd.squares[5] = 3;
	CHECK(refusal(odd).find("do not each name one of its 3 surfaces") != std::string::npos);
}


TEST_CASE(
    "Height field: a hole is there for nothing, a world's cast, a picker's or a body, and all else is")
{
	// A block of samples with none, and one by itself against the field's edge.
	HeightField field = Field(0);
	std::vector<std::uint32_t> holes;
	const auto isHole = [](int x, int z)
	{ return (x >= 5 && x <= 8 && z >= 3 && z <= 6) || (x == 20 && z == 0); };
	for (int z = 0; z <= kSquares; ++z)
		for (int x = 0; x <= kSquares; ++x)
			if (isHole(x, z))
				holes.push_back(static_cast<std::uint32_t>((z * (kSquares + 1)) + x));
	const auto bytesOf = [](const HeightField &of)
	{
		ShapeDefinition file;
		file.kind = ShapeKind::Compound;
		file.parts = {Ground(of)};
		return Physics::WriteCollisionFile(file, "collision/holed.collision");
	};
	const std::vector<std::byte> whole = bytesOf(field);
	field.holes = holes;
	const ShapeDefinition read =
	    Physics::ReadCollisionFile(bytesOf(field), "collision/holed.collision");
	CHECK(read.parts[0].heightField->holes == field.holes);
	CHECK(bytesOf(field) != whole);

	Hills hills;
	hills.physics->DefineShape("holed", read);
	hills.Add("holed", {100.0, 0.0, 0.0}, Physics::BodyKind::Static);
	hills.world.Step();
	std::size_t wrong = 0;
	for (int z = 0; z < kSquares; ++z)
		for (int x = 0; x < kSquares; ++x)
			for (const bool east : {false, true})
			{
				const glm::dvec3 from{x + (east ? 0.7 : 0.2), 8.0, z + (east ? 0.2 : 0.7)};
				const bool open = isHole(x, z) || isHole(x + 1, z + 1) ||
				                  (east ? isHole(x + 1, z) : isHole(x, z + 1));
				const auto hit = hills.physics->CastRay(
				    kHills, from + glm::dvec3{100.0, 0.0, 0.0}, {0.0, -1.0, 0.0}, 40.0);
				const auto alone = hills.physics->CastRayOnShape("holed", from, {0.0, -1.0, 0.0}, 40.0);
				if (hit.has_value() == open || alone.has_value() == open)
					++wrong;
			}
	CHECK(wrong == 0);
	const entt::entity falls = hills.Add("ball", {107.0, 2.0, 5.0});
	const entt::entity rests = hills.Add("ball", {115.0, 2.0, 5.0});
	for (int step = 0; step < 120; ++step)
		hills.world.Step();
	CHECK(hills.world.Registry().get<Sim::Transform>(falls).position.y < -5.0);
	CHECK(
	    hills.world.Registry().get<Sim::Transform>(rests).position.y ==
	    doctest::Approx(0.5).epsilon(0.05));

	field.holes = {static_cast<std::uint32_t>(field.heights.size())};
	CHECK(
	    Test::Refusal<std::invalid_argument>([&] { hills.physics->DefineShape("odd", Ground(field)); })
	        .find("has a hole at sample 1089 of its 1089") != std::string::npos);
}


TEST_CASE("Height field: heights that are not a square, or of no range, are refused, and a moving one")
{
	Hills hills;
	const auto refusal = [&](const ShapeDefinition &shape)
	{ return Test::Refusal<std::invalid_argument>([&] { hills.physics->DefineShape("odd", shape); }); };
	ShapeDefinition none = Ground({});
	none.heightField.reset();
	CHECK(refusal(none).find("is a height field with no heights") != std::string::npos);
	HeightField field = Field(0);
	field.heights.pop_back();
	CHECK(refusal(Ground(field)).find("is not a square of 33 a side") != std::string::npos);
	field = Field(0);
	field.highest = field.lowest;
	CHECK(refusal(Ground(field)).find("range of heights") != std::string::npos);
	field = Field(0);
	field.lowest = std::numeric_limits<float>::quiet_NaN();
	CHECK_FALSE(refusal(Ground(field)).empty());
	field = Field(0);
	field.spacing = 0.0f;
	CHECK(refusal(Ground(field)).find("spacing") != std::string::npos);

	hills.Add("left", {0.0, 20.0, 0.0});
	CHECK_THROWS_AS(hills.world.Step(), std::invalid_argument);
}


TEST_CASE(
    "Height field: kept as Jolt built it, a world of it steps to the same bits as one built again")
{
	Hills built;
	Hills kept{true};
	Scatter(built);
	Scatter(kept);
	for (int step = 0; step < 300; ++step)
	{
		CAPTURE(step);
		built.world.Step();
		kept.world.Step();
		REQUIRE(kept.world.StateHash() == built.world.StateHash());
	}
	for (int index = 0; index < 500; ++index)
		CHECK(
		    kept.Down(0.1 + index * 0.1277, 0.1 + index * 0.0631) ==
		    built.Down(0.1 + index * 0.1277, 0.1 + index * 0.0631));
}


TEST_CASE("Height field: a file keeps it as Jolt built it, its heights, holes and surfaces with it")
{
	HeightField field = Field(0);
	field.surfaces = {"grass", "gravel", "rock"};
	for (int square = 0; square < kSquares * kSquares; ++square)
		field.squares.push_back(static_cast<std::uint8_t>((square * 7 / 5) % 3));
	field.holes = {40, 41, 500};
	ShapeDefinition file;
	file.kind = ShapeKind::Compound;
	file.parts = {Ground(field)};
	const ShapeDefinition built = Physics::BuiltParts("hills", file);
	CHECK(built.parts[0].heightField->heights.empty());
	CHECK(built.parts[0].heightField->squares.empty());
	CHECK_FALSE(built.parts[0].heightField->holes);
	const std::vector<std::byte> bytes =
	    Physics::WriteCollisionFile(built, "collision/hills.collision");
	CHECK(
	    Physics::WriteCollisionFile(Physics::BuiltParts("again", file), "collision/hills.collision") ==
	    bytes);
	const ShapeDefinition read = Physics::ReadCollisionFile(bytes, "collision/hills.collision");
	CHECK(Physics::WriteCollisionFile(read, "collision/hills.collision") == bytes);

	const std::vector<std::optional<float>> heights =
	    Physics::SampleHeights("hills", read.parts.front());
	CHECK(heights == Physics::SampleHeights("hills", file.parts.front()));
	REQUIRE(heights.size() == field.heights.size());
	for (std::uint32_t sample = 0; sample < heights.size(); ++sample)
	{
		CAPTURE(sample);
		REQUIRE(heights[sample].has_value() != (std::ranges::count(*field.holes, sample) != 0));
		if (heights[sample])
			CHECK(
			    std::abs(*heights[sample] - Physics::HeightOf(field, field.heights[sample])) <= 0.001f);
	}
	const std::vector<Physics::SurfaceTriangle> was = Physics::SurfaceTriangles("hills", file);
	const std::vector<Physics::SurfaceTriangle> now = Physics::SurfaceTriangles("hills", read);
	CHECK(
	    std::ranges::equal(
	        was, now, [](const auto &left, const auto &right)
	        { return left.corners == right.corners && left.surface == right.surface; }));

	// Ground that is all hole.
	field.holes.emplace();
	for (std::uint32_t sample = 0; sample < field.heights.size(); ++sample)
		field.holes->push_back(sample);
	const std::vector<std::optional<float>> none = Physics::SampleHeights("none", Kept(Ground(field)));
	CHECK(none == std::vector<std::optional<float>>(field.heights.size()));
}


TEST_CASE("Height field: another Jolt's is refused by name, and one damaged before Jolt reads it")
{
	HeightField field = Field(0);
	field.surfaces = {"grass", "gravel", "rock"};
	field.squares.assign(std::size_t{kSquares} * kSquares, 1);
	const ShapeDefinition kept = Kept(Ground(field));
	Hills hills;
	const auto refusal = [&](const auto &damage)
	{
		ShapeDefinition odd = kept;
		damage(odd);
		return Test::Refusal<std::invalid_argument>([&] { hills.physics->DefineShape("odd", odd); });
	};
	const auto says = [&](const auto &damage, std::string_view what)
	{
		const std::string said = refusal(damage);
		CAPTURE(said);
		CHECK(said.find("shape 'odd'") != std::string::npos);
		CHECK(said.find(what) != std::string::npos);
	};
	says(
	    [](ShapeDefinition &odd) { odd.built->jolt -= 0x100; },
	    "is of Jolt 5.5.0 (double precision, the same on every platform), and this is Jolt 5.6.0");
	says(
	    [](ShapeDefinition &odd) { odd.built->jolt &= 0xffffff; },
	    "is of Jolt 5.6.0 (single precision, each platform its own)");

	// Where each is in what Jolt keeps: its kind, user data, offset, scale, samples, block, bits,
	// least, greatest, and the bytes and the bits of its squares' surfaces.
	const auto put = [](std::size_t at, std::vector<std::uint8_t> bytes)
	{
		return [=](ShapeDefinition &odd)
		{ std::ranges::copy(bytes, odd.built->bytes.begin() + static_cast<std::ptrdiff_t>(at)); };
	};
	says(put(0, {255}), "is not of its kind");
	says(put(1, {1}), "is not of its kind");
	says(put(9, {0, 0, 0, 0}), "is not where a field");
	says(put(13, {0, 0, 0xc0, 0x7f}), "has heights from nan");
	says(put(21, {0, 0, 0xc0, 0x7f}), "is not where a field");
	says(put(25, {0, 0, 0x80, 0x7f}), "has heights from");
	says(put(33, {0xff, 0xff, 0xff, 0xff}), "samples a side");
	says(put(37, {0, 0, 0, 0}), "in blocks of 0");
	says(put(41, {0}), "has heights of 0 bits");
	says(put(41, {17}), "has heights of 17 bits");
	says(put(41, {3}), "bytes of heights");
	says(put(42, {0xfe, 0xff}), "has its lowest height");
	says(put(46, {0xff, 0xff, 0xff, 0xff}), "bytes of what its squares are of");
	const std::size_t bits = 50 + (35 * 35 * 2 + 7) / 8 + 1;
	says(put(bits, {9}), "bits to a square's surface");
	says(put(bits + 4, {0}), "has no heights");
	says([](ShapeDefinition &odd) { odd.built->bytes.pop_back(); }, "bytes of heights");
	says([](ShapeDefinition &odd) { odd.built->bytes.push_back(0); }, "bytes of heights");
	says([](ShapeDefinition &odd) { odd.heightField->samples = 40; }, "and not its 40");
	says([](ShapeDefinition &odd) { odd.heightField->surfaces.resize(9); }, "and 9 surfaces take");
	says([](ShapeDefinition &odd) { odd.heightField->surfaces.resize(257); }, "has 257 surfaces");
	says([](ShapeDefinition &odd) { odd.heightField->spacing = 0.0f; }, "spacing");
	says([](ShapeDefinition &odd) { odd.heightField.reset(); }, "is not of its kind");
	for (std::size_t length = 0; length < kept.built->bytes.size(); length += 3)
		CHECK_FALSE(refusal([&](ShapeDefinition &odd) { odd.built->bytes.resize(length); }).empty());
}


TEST_CASE(
    "Height field: with any byte of what is kept changed, it is refused or is ground of some height")
{
	HeightField field{5, 1.0f, -2.0f, 2.0f, {}};
	for (int sample = 0; sample < 25; ++sample)
		field.heights.push_back(static_cast<std::uint16_t>(20000 + (sample * 7919) % 20000));
	field.surfaces = {"grass", "gravel", "rock"};
	field.squares.assign(16, 2);
	const ShapeDefinition kept = Kept(Ground(field));
	std::size_t taken = 0;
	for (std::size_t at = 0; at < kept.built->bytes.size(); ++at)
		for (const std::uint8_t change : {std::uint8_t{1}, std::uint8_t{128}, std::uint8_t{255}})
		{
			CAPTURE(at);
			CAPTURE(change);
			Hills hills;
			ShapeDefinition odd = kept;
			odd.built->bytes[at] ^= change;
			try
			{
				hills.physics->DefineShape("odd", odd);
			}
			catch (const std::invalid_argument &)
			{
				continue;
			}
			++taken;
			hills.Add("odd", {100.0, 0.0, 0.0}, Physics::BodyKind::Static);
			hills.Add("ball", {102.3, 1.5, 2.1});
			hills.Add("crate", {101.2, 2.5, 1.4});
			Run(hills.world, 0.5);
			for (double x = 100.1; x < 104.0; x += 0.7)
				(void)hills.Down(x, 104.0 - x + 0.03);
			CHECK(Physics::SampleHeights("odd", odd).size() == 25);
		}
	CHECK(taken > 100);
}
