#include "Fixture.h"

#include <doctest/doctest.h>

#include <jettison/physics/Components.h>
#include <jettison/physics/PhysicsWorld.h>
#include <jettison/physics/Shape.h>
#include <jettison/physics/SnapshotPicker.h>
#include <jettison/sim/SimWorld.h>
#include <jettison/sim/Snapshot.h>
#include <jettison/test/Checks.h>

#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <limits>
#include <map>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

using namespace Jettison;
using namespace Jettison::PhysicsTests;

namespace
{
const std::uint64_t kField = Sim::FrameId("field");

// Pieces side by side along X, a side each, of ground a metre under their boxes' tops.
constexpr int kPieces = 4;
constexpr float kSide = 16.0f;


class FieldModel final : public Physics::FrameModel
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


std::string PieceName(int piece)
{
	return "piece-" + std::to_string(piece);
}


// Level ground of two surfaces, and a slab beside it of one, as a cluster and its bridge are.
Physics::ShapeDefinition PieceShape(int piece)
{
	Physics::ShapeDefinition ground;
	ground.kind = Physics::ShapeKind::HeightField;
	Physics::HeightField field{17, kSide / 16.0f, -8.0f, 8.0f, {}};
	field.heights.assign(17 * 17, std::numeric_limits<std::uint16_t>::max() / 2);
	field.surfaces = {"grass", "stone"};
	field.squares.assign(16 * 16, static_cast<std::uint8_t>(piece % 2));
	ground.heightField = std::move(field);
	Physics::ShapeDefinition slab;
	slab.kind = Physics::ShapeKind::Box;
	slab.halfExtents = {1.0f, 0.25f, 1.0f};
	slab.offset = {2.0f, 0.75f, 2.0f};
	slab.surface = "concrete";
	Physics::ShapeDefinition shape;
	shape.kind = Physics::ShapeKind::Compound;
	shape.parts = {ground, slab};
	return shape;
}


struct Field
{
	explicit Field(bool pieces = true)
	{
		Prepare(world);
		physics = &Physics::PhysicsWorld::Attach(world);
		physics->DefineFrame(kField, std::make_unique<FieldModel>());
		physics->DefineShape("crate", Box(glm::vec3{0.5f}));
		physics->AttachPieces(
		    world,
		    [this](const std::string &name)
		    {
			    ++reads[name];
			    if (name == missing)
				    throw std::runtime_error{"there is no such file"};
			    return PieceShape(name.back() - '0');
		    });
		for (int piece = 0; piece < kPieces; ++piece)
		{
			if (pieces)
				physics->DefinePiece(PieceName(piece), {0.0f, -1.0f, 0.0f}, {kSide, 1.0f, kSide});
			else
				physics->DefineShape(PieceName(piece), PieceShape(piece));
		}
	}


	entt::entity Add(
	    const std::string &shape, const glm::dvec3 &at,
	    Physics::BodyKind kind = Physics::BodyKind::Dynamic)
	{
		entt::registry &registry = world.Registry();
		const entt::entity entity = registry.create();
		registry.emplace<Sim::Transform>(entity, Sim::Transform{at});
		registry.emplace<Sim::InFrame>(entity, kField);
		registry.emplace<Physics::Body>(entity, Physics::Body{kind, shape, 20.0f});
		return entity;
	}


	std::vector<entt::entity> AddPieces()
	{
		std::vector<entt::entity> made;
		for (int piece = 0; piece < kPieces; ++piece)
		{
			made.push_back(
			    Add(PieceName(piece), {piece * double{kSide}, 0.0, 0.0}, Physics::BodyKind::Static));
			world.Registry().emplace<Physics::Piece>(made.back(), true);
		}
		return made;
	}


	void Hold(entt::entity piece, bool held)
	{
		world.Registry().get<Physics::Piece>(piece).held = held;
	}


	bool Solid(int piece) const
	{
		return physics->CastRay(kField, {piece * double{kSide} + 8.0, 5.0, 8.0}, {0.0, -1.0, 0.0}, 10.0)
		    .has_value();
	}


	std::string missing;
	std::map<std::string, int> reads;
	Sim::SimWorld world{kStep, 1};
	Physics::PhysicsWorld *physics{nullptr};
};
} // namespace


TEST_CASE("Physics: a piece is read as its body is made, let go with it, and steps as a shape does")
{
	Field field;
	Field shapes{false};
	const std::vector<entt::entity> pieces = field.AddPieces();
	const std::vector<entt::entity> same = shapes.AddPieces();
	for (Field *each : {&field, &shapes})
	{
		each->Hold((each == &field ? pieces : same)[2], false);
		each->Add("crate", {8.0, 3.0, 8.0});
		each->Add("crate", {2.0, 4.0, 2.0});
	}
	CHECK(field.reads.empty());

	// Its box answers for it, with nothing read.
	CHECK(field.physics->HasShape("piece-2"));
	CHECK(
	    field.physics->ShapeBounds("piece-2") ==
	    std::pair{glm::vec3{0.0f, -1.0f, 0.0f}, glm::vec3{kSide, 1.0f, kSide}});
	CHECK(field.physics->ShapeRadius("piece-2") == doctest::Approx(std::sqrt(2.0 * 256.0 + 1.0)));
	CHECK(field.physics->LargestShapeRadius() == field.physics->ShapeRadius("piece-2"));
	CHECK(field.reads.empty());

	for (int step = 0; step < 240; ++step)
	{
		field.world.Step();
		shapes.world.Step();
		REQUIRE(field.world.StateHash() == shapes.world.StateHash());
	}
	CHECK(field.reads == std::map<std::string, int>{{"piece-0", 1}, {"piece-1", 1}, {"piece-3", 1}});
	CHECK(field.Solid(0));
	CHECK_FALSE(field.Solid(2));

	// Let go and held again, and with a world at rest, which has to wake for it.
	field.Hold(pieces[1], false);
	field.Hold(pieces[2], true);
	field.world.Step();
	CHECK_FALSE(field.Solid(1));
	CHECK(field.Solid(2));
	CHECK(field.reads.at("piece-2") == 1);
	field.Hold(pieces[1], true);
	field.world.Step();
	CHECK(field.Solid(1));
	CHECK(field.reads.at("piece-1") == 2);

	// What its squares are of is kept, and its heights are not.
	const Physics::ShapeDefinition *definition = field.physics->FindShapeDefinition("piece-1");
	REQUIRE(definition != nullptr);
	CHECK(Physics::SurfaceOf(*definition, 0, 1) == "stone");
	CHECK(Physics::SurfaceOf(*definition, 1, 0) == "concrete");
	CHECK(definition->parts[0].heightField->heights.empty());
}


TEST_CASE("Physics: a piece that cannot be read stops the step before it changes anything, and a load")
{
	Field field;
	const std::vector<entt::entity> pieces = field.AddPieces();
	field.Hold(pieces[1], false);
	field.world.Step();
	const std::vector<std::byte> save = field.world.Save();
	const std::uint64_t saved = field.world.StateHash();

	field.Hold(pieces[1], true);
	field.missing = "piece-1";
	CHECK_THROWS_WITH_AS(
	    field.world.Step(), "Physics: piece 'piece-1' cannot be read: there is no such file",
	    std::runtime_error);
	CHECK(field.Solid(0));
	CHECK_FALSE(field.Solid(1));

	// A load needs those its bodies name, and only those.
	Field other;
	other.missing = "piece-1";
	other.world.Load(save);
	CHECK(other.world.StateHash() == saved);
	CHECK(other.Solid(0));
	CHECK(other.reads.size() == 3);
	Field bad;
	bad.missing = "piece-0";
	CHECK_THROWS_AS(bad.world.Load(save), std::runtime_error);

	CHECK_THROWS_AS(field.physics->DefinePiece("piece-0", {}, {}), std::invalid_argument);
	CHECK_THROWS_AS(field.physics->DefinePiece("crate", {}, {}), std::invalid_argument);
	CHECK_THROWS_AS(
	    field.physics->DefinePiece("back", {1.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 0.0f}),
	    std::invalid_argument);
	CHECK_THROWS_AS(field.physics->AttachPieces(field.world, nullptr), std::invalid_argument);
	CHECK_THROWS_AS(
	    field.physics->AttachPieces(field.world, [](const std::string &) { return PieceShape(0); }),
	    std::logic_error);
}


TEST_CASE("Physics: a picker beside the step picks the pieces that are here, and none let go")
{
	Field field;
	field.world.ShowInSnapshots<Physics::Body>();
	const std::vector<entt::entity> pieces = field.AddPieces();
	entt::registry &registry = field.world.Registry();
	field.world.Step();
	const Physics::SnapshotPicker picker{*field.physics};
	const auto down = [&](const Sim::Snapshot &shown, int piece)
	{
		return picker.CastRay(
		    shown, shown, 0.0, kField, {piece * double{kSide} + 8.0, 5.0, 8.0}, {0.0, -1.0, 0.0}, 10.0);
	};
	const Sim::Snapshot shown = Sim::Capture(field.world);
	const std::optional<Physics::CastHit> hit = down(shown, 1);
	REQUIRE(hit);
	CHECK(hit->entity == pieces[1]);
	CHECK(picker.SurfaceOf(registry.get<Physics::Body>(pieces[1]), hit->part, hit->surface) == "stone");

	// Presentation holds a picture of a step while the world lets go of what is in it.
	std::atomic<bool> done{false};
	std::thread stepping{[&]
	                     {
		                     for (int step = 0; step < 200; ++step)
		                     {
			                     const entt::entity piece =
			                         pieces[static_cast<std::size_t>(step / 2 % 4)];
			                     field.Hold(piece, step % 2 != 0);
			                     field.world.Step();
		                     }
		                     done = true;
	                     }};
	std::size_t picked = 0;
	while (!done)
		for (int piece = 0; piece < kPieces; ++piece)
			picked += down(shown, piece) ? 1 : 0;
	stepping.join();
	CHECK(picked > 0);

	field.Hold(pieces[1], false);
	field.world.Step();
	CHECK_FALSE(down(shown, 1));
	CHECK(down(shown, 0));
}
