#include "Fixture.h"

#include <doctest/doctest.h>
#include <glm/geometric.hpp>

#include <jettison/physics/Character.h>
#include <jettison/physics/Components.h>
#include <jettison/physics/Flight.h>
#include <jettison/physics/Joint.h>
#include <jettison/physics/Keepers.h>
#include <jettison/physics/PhysicsWorld.h>
#include <jettison/physics/Shape.h>
#include <jettison/physics/Wheels.h>
#include <jettison/sim/SaveGame.h>
#include <jettison/sim/SimWorld.h>
#include <jettison/sim/Snapshot.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

using namespace Jettison;
using namespace Jettison::PhysicsTests;
using Physics::BodyKind;
using Physics::Keeper;
using Physics::Stopped;
using Physics::Velocity;

namespace
{
const std::uint64_t kLand = Sim::FrameId("land");
const std::uint64_t kOther = Sim::FrameId("other");

// Pieces in a row along X in each frame, level with their tops at 0.
constexpr int kPieces = 6;
constexpr double kSide = 16.0;
constexpr Keeper kReach{4.0, 12.0};


class LandModel final : public Physics::FrameModel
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


struct Land
{
	// Runs before a piece is given, on whichever thread asks for it.
	using Delay = std::function<void(const std::string &piece)>;

	// Changes a piece as it is given.
	using Edit = std::function<void(Physics::ShapeDefinition &ground)>;

	explicit Land(
	    bool keepers = true, double readAhead = Physics::kReadAheadSeconds, Delay delay = nullptr,
	    Edit edit = nullptr)
	{
		Prepare(world);
		physics = &Physics::PhysicsWorld::Attach(world);
		physics->AttachCharacters(world);
		physics->AttachJoints(world);
		physics->AttachPieces(
		    world,
		    [this, delay = std::move(delay), edit = std::move(edit)](const std::string &name)
		    {
			    if (delay)
				    delay(name);
			    {
				    const std::scoped_lock lock{mutex};
				    ++reads[name];
			    }
			    Physics::ShapeDefinition ground = Box({kSide / 2.0, 0.5f, kSide / 2.0});
			    ground.offset = {kSide / 2.0, -0.5f, kSide / 2.0};
			    ground.surface = "tar";
			    if (edit)
				    edit(ground);
			    return ground;
		    });
		if (keepers)
			physics->AttachKeepers(world, readAhead);
		physics->DefineShape("crate", Box(glm::vec3{0.5f}));
		physics->DefineShape("hull", Box({0.8f, 0.3f, 1.5f}));
		Physics::ShapeDefinition walker;
		walker.kind = Physics::ShapeKind::Capsule;
		walker.radius = 0.3f;
		walker.halfHeight = 0.6f;
		physics->DefineShape("walker", walker);
		wheels = &Physics::WheeledVehicles::Attach(world, *physics);
		wheels->Define("rubber", Physics::TyreDefinition{0.9, 0.8, {}});
		Physics::WheelsDefinition cart;
		cart.chassis = {0.8f, 0.3f, 1.5f};
		cart.topSpeed = 10.0;
		cart.drive = {{0.0, 4000.0}, {8.0, 1000.0}};
		cart.reverse = 2000.0;
		cart.brake = 5000.0;
		cart.handbrake = 9000.0;
		cart.steering = {0.6, 5.0, 0.4f, 0.2f};
		for (const double z : {-1.2, 1.2})
			for (const double x : {-1.0, 1.0})
			{
				Physics::WheelDefinition wheel;
				wheel.mount = {x, 0.0, z};
				wheel.radius = 0.4;
				wheel.width = 0.2;
				wheel.stands = 0.7;
				wheel.frequency = 2.0;
				wheel.damping = 0.5;
				wheel.tyre = "rubber";
				wheel.drive = 1.0;
				wheel.steer = z < 0.0 ? 1.0 : 0.0;
				cart.wheels.push_back(wheel);
			}
		wheels->Define("cart", cart);
		for (const std::uint64_t frame : {kLand, kOther})
		{
			physics->DefineFrame(frame, std::make_unique<LandModel>());
			for (int piece = 0; piece < kPieces; ++piece)
			{
				const std::string name = (frame == kLand ? "land-" : "other-") + std::to_string(piece);
				physics->DefinePiece(name, {0.0f, -1.0f, 0.0f}, {kSide, 0.0f, kSide});
				const entt::entity made = Add(name, {piece * kSide, 0.0, 0.0}, BodyKind::Static, frame);
				world.Registry().emplace<Physics::Piece>(made);
				pieces[frame].push_back(made);
			}
		}
	}


	entt::entity Add(
	    const std::string &shape, const glm::dvec3 &at, BodyKind kind = BodyKind::Dynamic,
	    std::uint64_t frame = kLand, float mass = 20.0f)
	{
		entt::registry &registry = world.Registry();
		const entt::entity entity = registry.create();
		registry.emplace<Sim::Transform>(entity, Sim::Transform{at});
		registry.emplace<Sim::InFrame>(entity, frame);
		registry.emplace<Physics::Body>(entity, Physics::Body{kind, shape, mass});
		return entity;
	}


	// A keeper of no body, over the middle of the row.
	entt::entity AddKeeper(double x, std::uint64_t frame = kLand)
	{
		entt::registry &registry = world.Registry();
		const entt::entity entity = registry.create();
		registry.emplace<Sim::Transform>(entity, Sim::Transform{{x, 0.0, kSide / 2.0}});
		registry.emplace<Sim::InFrame>(entity, frame);
		registry.emplace<Keeper>(entity, kReach);
		return entity;
	}


	void Move(entt::entity keeper, double x)
	{
		Place(keeper).position.x = x;
	}


	Sim::Transform &Place(entt::entity entity)
	{
		return world.Registry().get<Sim::Transform>(entity);
	}


	Velocity &Speed(entt::entity entity)
	{
		return world.Registry().get_or_emplace<Velocity>(entity);
	}


	bool Put(entt::entity entity) const
	{
		return world.Registry().all_of<Stopped>(entity);
	}


	// The pieces held, a digit each.
	std::string Held(std::uint64_t frame = kLand) const
	{
		std::string held;
		for (const entt::entity piece : pieces.at(frame))
			held += world.Registry().get<Physics::Piece>(piece).held ? '1' : '0';
		return held;
	}


	void Steps(int count)
	{
		for (int step = 0; step < count; ++step)
			world.Step();
	}


	std::mutex mutex;
	std::map<std::string, int> reads;
	std::map<std::uint64_t, std::vector<entt::entity>> pieces;
	Sim::SimWorld world{kStep, 1};
	Physics::PhysicsWorld *physics{nullptr};
	Physics::WheeledVehicles *wheels{nullptr};
};
} // namespace


TEST_CASE("Keepers: a piece is held once one is near it, until none is far or less from it")
{
	Land land{true, 0.0};
	const entt::entity keeper = land.AddKeeper(8.0);
	land.Steps(1);
	CHECK(land.Held() == "100000");
	CHECK(land.Held(kOther) == "000000");
	CHECK(land.reads == std::map<std::string, int>{{"land-0", 1}});
	land.Move(keeper, 13.0);
	land.Steps(1);
	CHECK(land.Held() == "110000");

	// To and fro over what would hold it and what would not, it stays.
	for (int step = 0; step < 50; ++step)
	{
		land.Move(keeper, step % 2 == 0 ? 11.0 : 13.0);
		land.Steps(1);
		REQUIRE(land.Held() == "110000");
	}
	CHECK(land.reads.at("land-1") == 1);
	land.Move(keeper, 3.0);
	land.Steps(1);
	CHECK(land.Held() == "100000");

	// Put elsewhere at once, and then in the other frame, and then gone.
	land.Move(keeper, 72.0);
	land.Steps(1);
	CHECK(land.Held() == "000010");
	land.world.Registry().get<Sim::InFrame>(keeper).frame = kOther;
	land.Steps(1);
	CHECK(land.Held() == "000000");
	CHECK(land.Held(kOther) == "000010");
	land.world.Registry().destroy(keeper);
	land.Steps(1);
	CHECK(land.Held(kOther) == "000000");

	const entt::entity bad = land.AddKeeper(0.0);
	land.world.Registry().get<Keeper>(bad) = {5.0, 4.0};
	CHECK_THROWS_AS(land.world.Step(), std::invalid_argument);
}


TEST_CASE("Keepers: one that comes as another goes in the same step leaves what is there as it is")
{
	enum class Goes
	{
		Away,
		Destroyed,
		ToAnotherFrame
	};
	for (const Goes goes : {Goes::Away, Goes::Destroyed, Goes::ToAnotherFrame})
		for (const bool first : {true, false})
		{
			// Either may have the lower entity, and neither order may show.
			Land land{true, 0.0};
			const entt::entity one = land.AddKeeper(first ? 24.0 : 72.0);
			const entt::entity two = land.AddKeeper(first ? 72.0 : 24.0);
			const entt::entity there = first ? one : two;
			const entt::entity comes = first ? two : one;
			const entt::entity crate = land.Add("crate", {24.0, 0.5, 8.0});
			land.Steps(120);
			CHECK(land.Held() == "010010");
			const Sim::Transform lay = land.Place(crate);
			land.Move(comes, 24.0);
			if (goes == Goes::Away)
				land.Move(there, 88.0);
			else if (goes == Goes::Destroyed)
				land.world.Registry().destroy(there);
			else
				land.world.Registry().get<Sim::InFrame>(there).frame = kOther;
			land.Steps(1);
			CHECK(land.Held() == (goes == Goes::Away ? "010011" : "010000"));
			CHECK_FALSE(land.Put(crate));
			land.Steps(10);
			CHECK(land.Place(crate).position == lay.position);
			CHECK(land.reads.at("land-1") == 1);
		}
}


TEST_CASE("Keepers: what would go where no piece is held stops there, and goes on as it was going")
{
	Land land;
	const entt::entity keeper = land.AddKeeper(4.0);
	const entt::entity crate = land.Add("crate", {8.0, 0.5, 8.0});
	land.world.Registry().get<Physics::Body>(crate).friction = 0.0f;
	land.Speed(crate) = {{6.0f, 0.0f, 0.0f}, {0.0f, 2.0f, 0.0f}};
	int steps = 0;
	while (!land.Put(crate) && steps++ < 600)
		land.Steps(1);
	REQUIRE(land.Put(crate));
	const Sim::Transform at = land.Place(crate);
	CHECK(at.position.x < kSide - 0.5);
	const Velocity had = land.world.Registry().get<Stopped>(crate).velocity;
	CHECK(had.linear.x == doctest::Approx(6.0f).epsilon(0.01));
	CHECK(had.angular.y == doctest::Approx(2.0f).epsilon(0.01));
	land.Steps(60);
	CHECK(land.Place(crate).position == at.position);
	CHECK(land.Speed(crate) == Velocity{});

	// A step after its ground is held, by what gravity adds.
	land.Move(keeper, 13.0);
	land.Steps(1);
	CHECK(land.Put(crate));
	CHECK(land.Place(crate).position == at.position);
	land.Steps(1);
	CHECK_FALSE(land.Put(crate));
	CHECK(land.Speed(crate).linear.x == doctest::Approx(had.linear.x));
	CHECK(land.Speed(crate).angular.y == doctest::Approx(had.angular.y));
	land.Steps(300);
	CHECK(land.Place(crate).position.x > kSide);
	CHECK(land.Place(crate).position.y == doctest::Approx(0.5).epsilon(0.05));

	// One the game has written a velocity meanwhile has that.
	land.Move(keeper, 80.0);
	land.Steps(1);
	REQUIRE(land.Put(crate));
	land.Speed(crate).linear = {0.0f, 0.0f, 1.0f};
	land.Move(keeper, 29.0);
	land.Steps(2);
	CHECK(land.Speed(crate).linear.x == doctest::Approx(0.0).epsilon(0.01));
	CHECK(land.Speed(crate).linear.z > 0.5f);
}


TEST_CASE("Keepers: a stack asleep on ground let go is there asleep, to the bit, when it is held again")
{
	Land land;
	const entt::entity keeper = land.AddKeeper(24.0);
	std::vector<entt::entity> stack;
	for (const double y : {0.5, 1.5, 2.5})
		stack.push_back(land.Add("crate", {24.0, y, 8.0}));
	land.Steps(180);
	std::vector<Sim::Transform> lay;
	for (const entt::entity crate : stack)
	{
		REQUIRE(land.physics->Asleep(crate));
		lay.push_back(land.Place(crate));
	}
	land.Move(keeper, 80.0);
	land.Steps(30);
	CHECK(land.Held() == "000011");
	for (const entt::entity crate : stack)
		CHECK(land.Put(crate));
	land.Move(keeper, 24.0);
	land.Steps(2);
	for (int step = 0; step < 60; ++step)
	{
		for (std::size_t crate = 0; crate < stack.size(); ++crate)
		{
			REQUIRE_FALSE(land.Put(stack[crate]));
			REQUIRE(land.physics->Asleep(stack[crate]));
			REQUIRE(land.Place(stack[crate]).position == lay[crate].position);
			REQUIRE(land.Place(stack[crate]).orientation == lay[crate].orientation);
		}
		land.Steps(1);
	}
	CHECK(land.physics->Touching(stack[1]) == std::vector<entt::entity>{stack[0], stack[2]});
}


TEST_CASE(
    "Keepers: what is towed and what lies on it stop with it, and none is thrown as they go again")
{
	Land land;
	const entt::entity keeper = land.AddKeeper(4.0);
	const entt::entity truck = land.Add("hull", {8.0, 0.31, 8.0}, BodyKind::Dynamic, kLand, 1000.0f);
	const entt::entity trailer = land.Add("hull", {5.0, 0.31, 8.0}, BodyKind::Dynamic, kLand, 500.0f);
	const entt::entity load = land.Add("crate", {8.0, 1.12, 8.0});
	entt::registry &registry = land.world.Registry();
	const entt::entity tow = registry.create();
	Physics::Joint joint;
	joint.kind = Physics::JointKind::Hinge;
	joint.first = {trailer, {1.5f, 0.0f, 0.0f}};
	joint.second = {truck, {-1.5f, 0.0f, 0.0f}};
	registry.emplace<Physics::Joint>(tow, joint);
	for (const entt::entity body : {truck, trailer, load})
	{
		// The truck draws the trailer, which drags.
		registry.get<Physics::Body>(body).friction = body == load      ? 50.0f
		                                             : body == trailer ? 0.2f
		                                                               : 0.02f;
		land.Speed(body).linear = {4.0f, 0.0f, 0.0f};
	}
	int steps = 0;
	while (!land.Put(truck) && steps++ < 300)
		land.Steps(1);
	REQUIRE(land.Put(truck));
	CHECK(land.Put(trailer));
	CHECK(land.Put(load));
	const double apart = land.Place(truck).position.x - land.Place(trailer).position.x;
	const double rides = land.Place(load).position.x - land.Place(truck).position.x;
	land.Steps(30);
	land.Move(keeper, 20.0);
	land.Steps(2);
	for (int step = 0; step < 90; ++step)
	{
		for (const entt::entity body : {truck, trailer, load})
		{
			REQUIRE_FALSE(land.Put(body));
			REQUIRE(glm::length(land.Speed(body).linear) < 4.3f);
		}
		land.Steps(1);
	}
	CHECK(
	    land.Place(truck).position.x - land.Place(trailer).position.x ==
	    doctest::Approx(apart).epsilon(0.02));
	CHECK(
	    land.Place(load).position.x - land.Place(truck).position.x ==
	    doctest::Approx(rides).epsilon(0.05));
}


TEST_CASE("Keepers: what came to stand against a stopped body, or lie on it, is not struck by it")
{
	Land land;
	const entt::entity keeper = land.AddKeeper(4.0);
	const entt::entity crate = land.Add("crate", {10.0, 0.5, 8.0}, BodyKind::Dynamic, kLand, 200.0f);
	land.world.Registry().get<Physics::Body>(crate).friction = 0.0f;
	land.Speed(crate).linear = {8.0f, 0.0f, 0.0f};
	land.Steps(60);
	REQUIRE(land.Put(crate));
	const double x = land.Place(crate).position.x;
	const entt::entity beside = land.Add("crate", {x - 1.001, 0.5, 8.0});
	const entt::entity upon = land.Add("crate", {x - 0.3, 1.501, 8.0});
	land.Steps(120);
	const glm::dvec3 stood = land.Place(beside).position;
	const glm::dvec3 lay = land.Place(upon).position;
	land.Move(keeper, 13.0);
	for (int step = 0; step < 120; ++step)
	{
		land.Steps(1);
		for (const entt::entity body : {crate, beside, upon})
			REQUIRE(glm::length(land.Speed(body).linear) < 0.3f);
	}
	CHECK_FALSE(land.Put(crate));
	CHECK(glm::distance(land.Place(beside).position, stood) < 0.05);
	CHECK(glm::distance(land.Place(upon).position, lay) < 0.05);
}


TEST_CASE(
    "Keepers: a walker and a vehicle stop at the edge, and a save there steps on to the same bits")
{
	Land land;
	const entt::entity keeper = land.AddKeeper(4.0);
	entt::registry &registry = land.world.Registry();
	const entt::entity walker = land.Add("walker", {10.0, 0.9, 4.0}, BodyKind::Character, kLand, 70.0f);
	registry.emplace<Physics::CharacterControls>(walker, glm::vec3{2.0f, 0.0f, 0.0f});
	const entt::entity cart = land.Add("hull", {8.0, 0.7, 11.0}, BodyKind::Dynamic, kLand, 1000.0f);

	// Forward along +X.
	land.Place(cart).orientation = glm::angleAxis(glm::radians(-90.0), glm::dvec3{0.0, 1.0, 0.0});
	Physics::FlightControls ahead;
	ahead.linear.z = -1.0f;
	registry.emplace<Physics::FlightControls>(cart, ahead);
	registry.emplace<Physics::Wheels>(cart, "cart");
	land.Steps(20);
	CHECK(registry.get<Physics::CharacterState>(walker).locomotion.x > 1.5f);

	// Loaded before the edge, at it, and as they go on, each steps on beside the one saved.
	std::vector<std::unique_ptr<Land>> loaded;
	for (int step = 0; step < 420; ++step)
	{
		if (step % 60 == 0)
		{
			const std::vector<std::byte> save = land.world.Save();
			loaded.push_back(std::make_unique<Land>());
			loaded.back()->world.Load(save);
			REQUIRE(loaded.back()->world.StateHash() == land.world.StateHash());
		}
		if (step == 240)
		{
			CHECK(land.Put(walker));
			CHECK(land.Put(cart));
			CHECK(registry.get<Physics::CharacterState>(walker).locomotion == glm::vec3{0.0f});
			CHECK(land.Place(walker).position.x < kSide);
			CHECK(land.Place(cart).position.x < kSide);
			CHECK(land.Place(cart).position.y > 0.5);
			land.Move(keeper, 24.0);
			for (const auto &each : loaded)
				each->Move(keeper, 24.0);
		}
		land.Steps(1);
		for (const auto &each : loaded)
		{
			each->Steps(1);
			REQUIRE(each->world.StateHash() == land.world.StateHash());
		}
	}
	CHECK_FALSE(land.Put(walker));
	CHECK(land.Place(walker).position.x > kSide + 2.0);
	CHECK(land.Place(cart).position.x > kSide + 2.0);
	CHECK(land.Place(cart).position.y > 0.5);
}


TEST_CASE("Keepers: a character whose ground a game lets go falls, holding nothing of it")
{
	Land land{false};
	entt::registry &registry = land.world.Registry();
	auto &held = registry.get<Physics::Piece>(land.pieces.at(kLand)[0]).held;
	held = true;
	const entt::entity walker = land.Add("walker", {8.0, 0.9, 8.0}, BodyKind::Character, kLand, 70.0f);
	land.Steps(30);
	CHECK(registry.get<Physics::CharacterState>(walker).ground == Physics::GroundState::OnGround);
	held = false;
	land.Steps(30);
	CHECK(registry.get<Physics::CharacterState>(walker).ground == Physics::GroundState::InAir);
	CHECK(land.Place(walker).position.y < 0.0);
	Land other{false};
	other.world.Load(land.world.Save());
	CHECK(other.world.StateHash() == land.world.StateHash());
}


TEST_CASE("Keepers: a character that stands on ground a sleeping keeper lets go is put by there")
{
	Land land;
	entt::registry &registry = land.world.Registry();
	const entt::entity keeper = land.Add("crate", {13.0, 0.5, 8.0});
	registry.emplace<Keeper>(keeper, kReach);
	const entt::entity walker = land.Add("walker", {20.0, 0.9, 8.0}, BodyKind::Character, kLand, 70.0f);
	land.Steps(120);
	REQUIRE(land.physics->Asleep(keeper));
	REQUIRE(land.Held() == "110000");
	REQUIRE(registry.get<Physics::CharacterState>(walker).ground == Physics::GroundState::OnGround);
	const glm::dvec3 stood = land.Place(walker).position;

	// Its reach drawn in, asleep as it is.
	registry.get<Keeper>(keeper) = {0.5, 1.0};
	land.Steps(60);
	CHECK(land.physics->Asleep(keeper));
	CHECK(land.Held() == "100000");
	CHECK(land.Put(walker));
	CHECK(land.Place(walker).position == stood);
	registry.get<Keeper>(keeper) = kReach;
	land.Steps(60);
	CHECK_FALSE(land.Put(walker));
	CHECK(registry.get<Physics::CharacterState>(walker).ground == Physics::GroundState::OnGround);
	CHECK(land.Place(walker).position.y == doctest::Approx(stood.y).epsilon(0.001));
}


TEST_CASE("Keepers: with slow files, fast ones and none read ahead, every step leaves the same world")
{
	const auto slowly = [](const std::string &name)
	{ std::this_thread::sleep_for(std::chrono::milliseconds{name.back() % 3 * 7}); };
	std::vector<std::unique_ptr<Land>> lands;
	lands.push_back(std::make_unique<Land>());
	lands.push_back(std::make_unique<Land>(true, 0.0));
	lands.push_back(std::make_unique<Land>(true, 0.0, slowly));
	lands.push_back(std::make_unique<Land>(true, Physics::kReadAheadSeconds, slowly));

	// A keeper that flies to and fro, now slowly and now at 300 m/s, over crates that slide about.
	std::vector<entt::entity> flier;
	for (const auto &land : lands)
	{
		flier.push_back(land->AddKeeper(0.0));
		for (int crate = 0; crate < 12; ++crate)
		{
			const entt::entity made = land->Add("crate", {4.0 + crate * 7.0, 0.5, 8.0});
			land->Speed(made).linear = {crate % 2 == 0 ? 5.0f : -5.0f, 0.0f, 0.0f};
		}
	}
	double x = 0.0;
	double speed = 20.0;
	for (int step = 0; step < 400; ++step)
	{
		if ((x < 0.0 && speed < 0.0) || (x > kPieces * kSide && speed > 0.0))
			speed = -speed;
		if (step % 100 == 50)
			speed *= step % 200 == 50 ? 15.0 : 1.0 / 15.0;
		x += speed * kStep;
		for (std::size_t land = 0; land < lands.size(); ++land)
		{
			lands[land]->Move(flier[land], x);
			lands[land]->Speed(flier[land]).linear.x = static_cast<float>(speed);
			lands[land]->Steps(1);
			REQUIRE(lands[land]->world.StateHash() == lands[0]->world.StateHash());
		}
	}

	// Each piece a step waited for is counted, but for those held as the world was entered.
	CHECK(lands[1]->physics->Reads().late > 4);
	CHECK(lands[2]->physics->Reads().late == lands[1]->physics->Reads().late);
	CHECK(lands[0]->physics->Reads().late <= lands[1]->physics->Reads().late);
}


TEST_CASE(
    "Keepers: what is kept as a world begins is read before its first step, which it leaves the same")
{
	bool stepping = false;
	std::atomic<int> late{0};
	Land land{true, 0.0, [&](const std::string & /*piece*/) { late += stepping ? 1 : 0; }};

	// With no keeper it reads nothing.
	land.physics->ReadKept(land.world);
	CHECK(land.physics->Reads().loaded == 0);

	Land other{true, 0.0};
	for (Land *each : {&land, &other})
	{
		each->AddKeeper(8.0);
		each->Add("crate", {8.0, 0.5, 8.0});
	}
	const std::uint64_t before = land.world.StateHash();
	land.physics->ReadKept(land.world);
	CHECK(land.world.StateHash() == before);
	CHECK(land.physics->Reads().loaded > 0);
	stepping = true;
	land.Steps(1);
	other.Steps(1);
	CHECK(late == 0);
	CHECK(land.world.StateHash() == other.world.StateHash());

	// A world loaded has read what it holds as it loads.
	bool loaded = false;
	std::atomic<int> after{0};
	Land from{true, 0.0, [&](const std::string & /*piece*/) { after += loaded ? 1 : 0; }};
	from.world.Load(land.world.Save());
	loaded = true;
	from.Steps(1);
	CHECK(after == 0);

	Land broken{
	    true, 0.0, [](const std::string &piece) { throw std::runtime_error{"no disk for " + piece}; }};
	broken.AddKeeper(8.0);
	CHECK_THROWS_WITH_AS(
	    broken.physics->ReadKept(broken.world), doctest::Contains("'land-0'"), std::runtime_error);
}


TEST_CASE("Keepers: where one is expected is read beside the steps, and it comes there with no wait")
{
	const auto slowly = [](const std::string & /*piece*/)
	{ std::this_thread::sleep_for(std::chrono::milliseconds{20}); };
	Land land{true, 0.0, slowly};
	Land other{true, 0.0};
	const entt::entity keeper = land.AddKeeper(8.0);
	const entt::entity unasked = other.AddKeeper(8.0);
	const glm::dvec3 there{(kPieces - 0.5) * kSide, 0.0, kSide / 2.0};
	const auto step = [&]
	{
		land.Steps(1);
		other.Steps(1);
		REQUIRE(land.world.StateHash() == other.world.StateHash());
	};
	const auto until = [&](const glm::dvec3 &place)
	{
		const auto end = std::chrono::steady_clock::now() + std::chrono::seconds{30};
		while (!land.physics->ExpectKeeper(land.world, kLand, place, kReach.near) &&
		       std::chrono::steady_clock::now() < end)
			step();
		REQUIRE(land.physics->ExpectKeeper(land.world, kLand, place, kReach.near));
	};
	step();
	CHECK_FALSE(land.physics->ExpectKeeper(land.world, kLand, there, kReach.near));
	until(there);

	// Another place in its stead lets go of the first, which is then asked for again.
	const std::size_t two = land.physics->Reads().loaded;
	until({8.0, 0.0, kSide / 2.0});
	step();
	CHECK(land.physics->Reads().loaded < two);
	until(there);

	land.Move(keeper, there.x);
	other.Move(unasked, there.x);
	step();
	CHECK(land.physics->Reads().late == 0);
	CHECK(other.physics->Reads().late > 0);

	// Come, it is expected no more: what was read for it goes as it does.
	land.Move(keeper, 8.0);
	other.Move(unasked, 8.0);
	step();
	step();
	CHECK(land.physics->Reads().loaded == other.physics->Reads().loaded);
	CHECK_THROWS_AS(land.physics->ExpectKeeper(land.world, kLand, there, -1.0), std::invalid_argument);
}


TEST_CASE("Keepers: a piece is read before a keeper is near it, and no step waits")
{
	Land land;
	const entt::entity keeper = land.AddKeeper(0.0);
	for (int step = 0; step < 600; ++step)
	{
		const double x = step * 0.1;
		land.Move(keeper, x);
		land.Speed(keeper).linear.x = 6.0f;
		land.Steps(1);

		// The disk has had time for all that is within 50 m, the least that is read ahead. These steps
		// go by far quicker than a game's.
		const auto within =
		    std::min(static_cast<std::size_t>((x + 50.0) / kSide) + 1, std::size_t{kPieces});
		const auto until = std::chrono::steady_clock::now() + std::chrono::seconds{30};
		while (land.physics->Reads().loaded < within && std::chrono::steady_clock::now() < until)
			std::this_thread::yield();
		REQUIRE(land.physics->Reads().loaded >= within);
	}
	CHECK(land.physics->Reads().late == 0);
	const std::scoped_lock lock{land.mutex};
	CHECK(std::ranges::none_of(land.reads, [](const auto &read) { return read.first[0] == 'o'; }));
}


TEST_CASE(
    "Keepers: a file that cannot be read stops the step that needs it, and leaves nothing to save")
{
	std::atomic<bool> broken{true};
	Land land{
	    true, Physics::kReadAheadSeconds, [&](const std::string &name)
	    {
		    if (broken && name == "land-3")
			    throw std::runtime_error{"the disk is gone"};
	    }};
	const entt::entity keeper = land.AddKeeper(24.0);

	// Read ahead, it stops nothing.
	land.Steps(30);
	const std::vector<std::byte> save = land.world.Save();
	land.Move(keeper, 50.0);
	CHECK_THROWS_WITH_AS(
	    land.world.Step(), "Physics: piece 'land-3' cannot be read: the disk is gone",
	    std::runtime_error);
	CHECK(land.Held() == "010000");
	CHECK_THROWS_AS(Sim::SaveGame::Of(land.world, "bad"), std::logic_error);

	// The save from before it goes on once the file is back, though reading it had failed.
	land.world.Load(save);
	CHECK(land.world.Save() == save);
	broken = false;
	land.Move(keeper, 50.0);
	land.Steps(1);
	CHECK(land.Held() == "001100");
}


TEST_CASE("Keepers: ground raised far over its box is held for one near where it is now")
{
	std::atomic<bool> raised{false};
	Land land{
	    true, 0.0, nullptr, [&](Physics::ShapeDefinition &ground)
	    {
		    if (raised)
			    ground.offset.y += 60.0f;
	    }};
	const entt::entity keeper = land.AddKeeper(8.0);
	land.Steps(1);
	CHECK(land.Held() == "100000");
	raised = true;
	CHECK(land.physics->RereadPiece(land.world, "land-0"));

	// 2 m over its top, and 62 over that of the one beside it.
	land.Place(keeper).position.y = 62.0;
	land.Steps(2);
	CHECK(land.Held() == "100000");
	land.Move(keeper, 200.0);
	land.Steps(1);
	CHECK(land.Held() == "000000");
	land.Move(keeper, 8.0);
	land.Steps(1);
	CHECK(land.Held() == "100000");
}


TEST_CASE("Keepers: of 16 km square, those together hold four pieces at most, wherever they go")
{
	// Clusters as a terrain's are, and the distances the ground sample has (docs/sample-game.md).
	constexpr int kAcross = 16;
	constexpr double kCluster = 1024.0;
	constexpr Keeper kPlayers{256.0, 320.0};
	Sim::SimWorld world{kStep, 1};
	Prepare(world);
	Physics::PhysicsWorld &physics = Physics::PhysicsWorld::Attach(world);
	const auto half = static_cast<float>(kCluster / 2.0);
	physics.AttachPieces(
	    world,
	    [half](const std::string & /*piece*/)
	    {
		    Physics::ShapeDefinition ground = Box({half, 0.5f, half});
		    ground.offset = {half, -0.5f, half};
		    return ground;
	    });
	physics.AttachKeepers(world);
	physics.DefineFrame(kLand, std::make_unique<LandModel>());
	entt::registry &registry = world.Registry();
	const auto add = [&](const glm::dvec3 &at)
	{
		const entt::entity entity = registry.create();
		registry.emplace<Sim::Transform>(entity, Sim::Transform{at});
		registry.emplace<Sim::InFrame>(entity, kLand);
		return entity;
	};
	for (int piece = 0; piece < kAcross * kAcross; ++piece)
	{
		const std::string name = "cluster-" + std::to_string(piece);
		physics.DefinePiece(name, {0.0f, -1.0f, 0.0f}, {2.0f * half, 0.0f, 2.0f * half});
		const entt::entity ground =
		    add({(piece % kAcross) * kCluster, 0.0, (piece / kAcross) * kCluster});
		registry.emplace<Physics::Body>(ground, Physics::Body{BodyKind::Static, name});
		registry.emplace<Physics::Piece>(ground);
	}

	// Four within 60 m of each other, from corner to corner on a line that meets the clusters every way
	// there is, at 90 m/s.
	std::vector<entt::entity> players;
	for (int player = 0; player < 4; ++player)
	{
		players.push_back(add({}));
		registry.emplace<Keeper>(players.back(), kPlayers);
	}
	std::size_t most = 0;
	std::size_t inMemory = 0;
	constexpr int kSteps = 1500;
	for (int step = 0; step < kSteps; ++step)
	{
		const double along = static_cast<double>(step) / kSteps * kAcross * kCluster;
		for (std::size_t player = 0; player < players.size(); ++player)
		{
			registry.get<Sim::Transform>(players[player]).position = {
			    along + (player % 2 == 0 ? 0.0 : 60.0), 0.0,
			    (along * 0.93) + (player < 2 ? 0.0 : 60.0)};
			registry.get_or_emplace<Velocity>(players[player]).linear = {65.0f, 0.0f, 60.0f};
		}
		world.Step();
		std::size_t held = 0;
		for (const auto [entity, piece] : registry.view<const Physics::Piece>().each())
			held += piece.held ? 1 : 0;
		REQUIRE(held > 0);
		most = std::max(most, held);
		inMemory = std::max(inMemory, physics.Reads().loaded);
	}
	CHECK(most == 4);
	CHECK(inMemory <= 4);
}
