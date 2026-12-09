#include <jettison/physics/Character.h>

#include <jettison/physics/PhysicsWorld.h>
#include <jettison/serialise/Archive.h>
#include <jettison/sim/Controller.h>
#include <jettison/sim/SimWorld.h>
#include <jettison/sim/Snapshot.h>

#include <doctest/doctest.h>

#include <glm/geometric.hpp>
#include <glm/gtc/quaternion.hpp>

#include <cmath>
#include <cstdint>
#include <limits>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

// The character controller (docs/physics.md, "Characters"): a capsule walked up steps, stopped by a
// steep slope, carried on a turning deck, and saved and loaded mid-walk.
using namespace Jettison;
using Physics::Body;
using Physics::BodyKind;
using Physics::Character;
using Physics::CharacterControls;
using Physics::CharacterState;
using Physics::GroundState;

namespace
{
constexpr double kStep = 1.0 / 60.0;
const std::uint64_t kRoom = Sim::FrameId("Room");
const std::uint64_t kDeckFrame = Sim::FrameId("Deck");
const std::uint64_t kSledFrame = Sim::FrameId("Sled");
const glm::dvec3 kGravity{0.0, -9.81, 0.0};

// The deck's body crosses its frame along x as it turns about its up.
constexpr double kDeckSpeed = 3.0;
constexpr double kDeckTurn = 0.5;

// A capsule standing on a floor whose top is at y = 0 has its centre this high: its half height and
// radius, and the gap Jolt's character keeps.
constexpr double kStanding = 0.92;

class Room final : public Physics::FrameModel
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

class Deck final : public Physics::FrameModel
{
  public:
	bool HasBody(std::string_view body) const override
	{
		return body == "deck";
	}


	Sim::Transform BodyAt(std::string_view /*body*/, double simSeconds) const override
	{
		return {
		    {kDeckSpeed * simSeconds, 0.0, 0.0},
		    glm::angleAxis(kDeckTurn * simSeconds, glm::dvec3{0.0, 1.0, 0.0})};
	}


	std::function<glm::dvec3(const glm::dvec3 &)> GravityAt(double /*simSeconds*/) const override
	{
		return [](const glm::dvec3 &) { return kGravity; };
	}
};


// A sled that gains speed along x as fast as its frame's gravity pulls along it, and drops as it goes,
// slower than it would fall: on it, only what is left of gravity is felt.
const glm::dvec3 kSledAcceleration{3.0, -7.0, 0.0};
const glm::dvec3 kSledGravity{3.0, -9.81, 0.0};

class Sled final : public Physics::FrameModel
{
  public:
	bool HasBody(std::string_view body) const override
	{
		return body == "sled";
	}


	Sim::Transform BodyAt(std::string_view /*body*/, double simSeconds) const override
	{
		return Sim::Transform{kSledAcceleration * (0.5 * simSeconds * simSeconds)};
	}


	std::function<glm::dvec3(const glm::dvec3 &)> GravityAt(double /*simSeconds*/) const override
	{
		return [](const glm::dvec3 &) { return kSledGravity; };
	}
};


Physics::ShapeDefinition Box(glm::vec3 halfExtents)
{
	Physics::ShapeDefinition shape;
	shape.kind = Physics::ShapeKind::Box;
	shape.halfExtents = halfExtents;
	return shape;
}


struct Fixture
{
	explicit Fixture(bool characters = true) : physics{Setup(world, characters)}
	{
	}


	static Physics::PhysicsWorld &Setup(Sim::SimWorld &world, bool characters)
	{
		Sim::RegisterTypes();
		world.RegisterComponent<Sim::Transform>();
		world.RegisterComponent<Sim::InFrame>();
		Physics::PhysicsWorld &physics = Physics::PhysicsWorld::Attach(world);
		if (characters)
			physics.AttachCharacters(world);
		Physics::ShapeDefinition capsule;
		capsule.kind = Physics::ShapeKind::Capsule;
		capsule.radius = 0.3f;
		capsule.halfHeight = 0.6f;
		physics.DefineShape("walker", capsule);
		physics.DefineShape("floor", Box({20.0f, 0.5f, 20.0f}));
		physics.DefineShape("deck", Box({6.0f, 0.25f, 6.0f}));
		for (int step = 0; step < 4; ++step)
			physics.DefineShape(
			    "step" + std::to_string(step),
			    Box({1.0f, 0.125f * static_cast<float>(step + 1), 0.25f}));
		physics.DefineShape("landing", Box({1.0f, 0.5f, 2.0f}));
		physics.DefineShape("ramp", Box({1.0f, 0.1f, 3.0f}));
		Physics::ShapeDefinition mesh;
		mesh.kind = Physics::ShapeKind::Mesh;
		mesh.vertices = {{0.0f, 0.0f, 0.0f}, {1.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f}};
		mesh.indices = {0, 1, 2};
		physics.DefineShape("sheet", mesh);
		physics.DefineFrame(kRoom, std::make_unique<Room>());
		physics.DefineFrame(kDeckFrame, std::make_unique<Deck>());
		physics.DefineFrame(kSledFrame, std::make_unique<Sled>());
		return physics;
	}


	entt::entity Add(
	    BodyKind kind, std::string shape, std::uint64_t frame, const glm::dvec3 &position,
	    const glm::dquat &orientation = glm::dquat{1.0, 0.0, 0.0, 0.0})
	{
		entt::registry &registry = world.Registry();
		const entt::entity entity = registry.create();
		registry.emplace<Sim::Transform>(entity, Sim::Transform{position, orientation});
		registry.emplace<Sim::InFrame>(entity, frame);
		Body body;
		body.kind = kind;
		body.shape = std::move(shape);
		body.mass = kind == BodyKind::Static || kind == BodyKind::Kinematic ? 0.0f : 70.0f;
		registry.emplace<Body>(entity, body);
		return entity;
	}


	// A floor whose top is at y = 0, then three lanes along -z from z = -2: four steps of 25 cm up to
	// a landing 1 m up at x = -5; a ramp of 25 degrees at x = 0, and one of 60 at x = 5.
	void BuildRoom()
	{
		Add(BodyKind::Static, "floor", kRoom, {0.0, -0.5, 0.0});
		for (int step = 0; step < 4; ++step)
		{
			const double rise = 0.125 * (step + 1);
			Add(BodyKind::Static, "step" + std::to_string(step), kRoom,
			    {-5.0, rise, -2.25 - 0.5 * step});
		}
		landing = Add(BodyKind::Static, "landing", kRoom, {-5.0, 0.5, -6.0});
		for (const auto &[x, degrees] : {std::pair{0.0, 25.0}, std::pair{5.0, 60.0}})
		{
			// The ramp's lower end on the floor at z = -2, its top 0.1 m above its middle.
			const double angle = glm::radians(degrees);
			Add(BodyKind::Static, "ramp", kRoom,
			    {x, 3.0 * std::sin(angle) - 0.1 * std::cos(angle),
			     -2.0 - 3.0 * std::cos(angle) - 0.1 * std::sin(angle)},
			    glm::angleAxis(angle, glm::dvec3{1.0, 0.0, 0.0}));
		}
	}


	// The deck on its body's rails, its top at the body, in the body's local frame.
	void BuildDeck()
	{
		deck = Add(BodyKind::Kinematic, "deck", kDeckFrame, {0.0, -0.25, 0.0});
		world.Registry().emplace<Physics::OnRails>(deck, "deck", glm::dvec3{0.0, -0.25, 0.0});
		world.Registry().emplace<Physics::LocalFrame>(deck, "deck");
	}


	entt::entity Walker(std::uint64_t frame, const glm::dvec3 &position, std::string_view local = {})
	{
		const entt::entity walker = Add(BodyKind::Character, "walker", frame, position);
		if (!local.empty())
			world.Registry().emplace<Physics::LocalFrame>(walker, std::string{local});
		return walker;
	}


	void Walk(entt::entity walker, const glm::vec3 &velocity)
	{
		world.Commands().Push(Physics::SetCharacterControls{{}, walker, {velocity}});
	}


	void Run(double seconds)
	{
		for (long step = 0; step < std::lround(seconds / kStep); ++step)
			world.Step();
	}


	const Sim::Transform &Place(entt::entity entity) const
	{
		return world.Registry().get<Sim::Transform>(entity);
	}


	const CharacterState &State(entt::entity entity) const
	{
		return world.Registry().get<CharacterState>(entity);
	}


	// Where the entity is on the deck, in the deck body's axes, and how it is turned against it.
	Sim::Transform OnDeck(entt::entity entity) const
	{
		const Sim::Transform body =
		    physics.RailsPlace(kDeckFrame, Physics::OnRails{"deck"}, *physics.PlacedAt());
		const glm::dquat back = glm::conjugate(body.orientation);
		return {back * (Place(entity).position - body.position), back * Place(entity).orientation};
	}

	Sim::SimWorld world{kStep, 1};
	Physics::PhysicsWorld &physics;
	entt::entity landing{entt::null};
	entt::entity deck{entt::null};
};
} // namespace


TEST_CASE("Physics: a character walks up steps and a slope it can, and stops at one too steep")
{
	Fixture fixture;
	fixture.BuildRoom();
	const entt::entity stairs = fixture.Walker(kRoom, {-5.0, 1.0, 0.0});
	const entt::entity gentle = fixture.Walker(kRoom, {0.0, 1.0, 0.0});
	const entt::entity steep = fixture.Walker(kRoom, {5.0, 1.0, 0.0});
	fixture.Run(0.5);
	for (const entt::entity walker : {stairs, gentle, steep})
	{
		CHECK(fixture.State(walker).ground == GroundState::OnGround);
		CHECK(fixture.Place(walker).position.y == doctest::Approx(kStanding).epsilon(0.01));
		fixture.Walk(walker, {0.0f, 0.0f, -1.5f});
	}

	double gentleHighest = 0.0;
	double steepHighest = 0.0;
	for (int step = 0; step < 300; ++step)
	{
		fixture.world.Step();
		gentleHighest = std::max(gentleHighest, fixture.Place(gentle).position.y);
		steepHighest = std::max(steepHighest, fixture.Place(steep).position.y);
	}

	// Up the four steps and along the landing, standing on it.
	CHECK(fixture.Place(stairs).position.z < -5.0);
	CHECK(fixture.Place(stairs).position.y == doctest::Approx(1.0 + kStanding).epsilon(0.01));
	CHECK(fixture.State(stairs).ground == GroundState::OnGround);
	CHECK(fixture.State(stairs).groundEntity == fixture.landing);
	CHECK(fixture.State(stairs).locomotion.z == doctest::Approx(-1.5f));

	// Up the gentle ramp, whose top is 2.5 m up; held at the steep one's foot.
	CHECK(gentleHighest > 2.0);
	CHECK(steepHighest < kStanding + 0.3);
	CHECK(fixture.Place(steep).position.z > -2.5);
	CHECK(fixture.State(steep).locomotion == glm::vec3{0.0f});
}


TEST_CASE("Physics: a turning deck carries a character, the same to the bit every run")
{
	const auto run = []
	{
		auto fixture = std::make_unique<Fixture>();
		fixture->BuildDeck();
		const entt::entity still = fixture->Walker(kDeckFrame, {3.0, 0.95, 0.0}, "deck");
		const entt::entity walking = fixture->Walker(kDeckFrame, {-3.0, 0.95, 0.0}, "deck");
		fixture->Run(0.5);
		fixture->Walk(walking, {0.0f, 0.0f, -1.0f});

		// Standing still, it is carried round with the deck and turned with it, and walks nowhere.
		const Sim::Transform settled = fixture->OnDeck(still);
		for (int step = 0; step < 210; ++step)
		{
			fixture->world.Step();
			const CharacterState &state = fixture->State(still);
			REQUIRE(state.ground == GroundState::OnGround);
			REQUIRE(state.groundEntity == fixture->deck);
			REQUIRE(state.locomotion == glm::vec3{0.0f});
		}

		// 17 µm and 4.4 µrad from where it settled after 3.5 s, a turn and three quarters (measured).
		const Sim::Transform onDeck = fixture->OnDeck(still);
		CHECK(glm::distance(onDeck.position, settled.position) < 1.0e-4);
		CHECK(onDeck.position.y == doctest::Approx(kStanding).epsilon(0.01));
		CHECK(glm::angle(glm::conjugate(settled.orientation) * onDeck.orientation) < 1.0e-4);

		// The deck's surface under it moves at the turn's speed there, 1.5 m/s, and its frame's.
		CHECK(glm::length(fixture->State(still).groundVelocity) == doctest::Approx(1.5).epsilon(0.02));

		// Walking, it walks at what it asked for, relative to the deck.
		const glm::vec3 &walked = fixture->State(walking).locomotion;
		CHECK(walked.x == doctest::Approx(0.0f).epsilon(0.01));
		CHECK(walked.z == doctest::Approx(-1.0f).epsilon(0.01));
		return std::pair{std::move(fixture), std::pair{still, walking}};
	};

	const auto [first, firstWalkers] = run();
	const auto [second, secondWalkers] = run();
	CHECK(first->world.StateHash() == second->world.StateHash());
	for (const auto &[one, other] :
	     {std::pair{firstWalkers.first, secondWalkers.first},
	      std::pair{firstWalkers.second, secondWalkers.second}})
	{
		CHECK(first->Place(one).position == second->Place(other).position);
		CHECK(first->Place(one).orientation == second->Place(other).orientation);
	}
}


TEST_CASE("Physics: on a deck gaining speed a character stands, walks and jumps by what it feels")
{
	const auto build = [](Fixture &fixture)
	{
		const glm::dvec3 under{0.0, -0.25, 0.0};
		fixture.deck = fixture.Add(BodyKind::Kinematic, "deck", kSledFrame, under);
		fixture.world.Registry().emplace<Physics::OnRails>(fixture.deck, "sled", under);
		fixture.world.Registry().emplace<Physics::LocalFrame>(fixture.deck, "sled");
		return std::pair{
		    fixture.Walker(kSledFrame, {0.0, kStanding, 2.0}, "sled"),
		    fixture.Walker(kSledFrame, {0.0, kStanding, -2.0}, "sled")};
	};
	Fixture fixture;
	const auto [still, jumper] = build(fixture);
	const auto onSled = [&fixture](entt::entity entity)
	{ return fixture.Place(entity).position - fixture.Place(fixture.deck).position; };
	fixture.Run(0.5);

	// Pulled along the deck as fast as the deck gains speed, it stays where it stands.
	const glm::dvec3 settled = onSled(still);
	for (int step = 0; step < 300; ++step)
	{
		fixture.world.Step();
		REQUIRE(fixture.State(still).ground == GroundState::OnGround);
		REQUIRE(fixture.State(still).locomotion == glm::vec3{0.0f});
	}
	CHECK(glm::distance(onSled(still), settled) < 1.0e-3);

	// It walks as asked, though the deck drops away under it faster than a jump is told from a step.
	fixture.Walk(still, {0.0f, 0.0f, 1.0f});
	fixture.Run(0.5);
	CHECK(fixture.State(still).locomotion.z == doctest::Approx(1.0f).epsilon(0.01));
	fixture.Walk(still, {0.0f, 0.0f, 0.0f});

	// Jumping at 2 m/s against the 2.81 m/s² it feels, it rises 0.71 m, and comes down where it was.
	const glm::dvec3 from = onSled(jumper);
	fixture.Walk(jumper, {0.0f, 2.0f, 0.0f});
	fixture.world.Step();
	fixture.Walk(jumper, {0.0f, 0.0f, 0.0f});
	double highest = 0.0;
	for (int step = 0; step < 30; ++step)
	{
		fixture.world.Step();
		highest = std::max(highest, onSled(jumper).y - from.y);
	}
	CHECK(fixture.State(jumper).ground == GroundState::InAir);

	// Saved in the air and loaded, both go on to the same bits.
	Fixture loaded;
	loaded.world.Load(fixture.world.Save());
	for (int step = 0; step < 90; ++step)
	{
		fixture.world.Step();
		loaded.world.Step();
		highest = std::max(highest, onSled(jumper).y - from.y);
	}
	CHECK(loaded.world.StateHash() == fixture.world.StateHash());
	CHECK(highest == doctest::Approx(0.71).epsilon(0.05));
	CHECK(fixture.State(jumper).ground == GroundState::OnGround);
	CHECK(glm::distance(onSled(jumper), from) < 1.0e-2);
}


TEST_CASE("Physics: characters saved mid-walk and loaded walk on as the ones saved did")
{
	const auto populate = [](Fixture &fixture)
	{
		fixture.BuildRoom();
		fixture.BuildDeck();
		const entt::entity stairs = fixture.Walker(kRoom, {-5.0, 1.0, 0.0});
		const entt::entity aboard = fixture.Walker(kDeckFrame, {-3.0, 0.95, 0.0}, "deck");
		fixture.Run(0.5);
		fixture.Walk(stairs, {0.0f, 0.0f, -1.5f});
		fixture.Walk(aboard, {0.5f, 0.0f, -1.0f});
		return std::pair{stairs, aboard};
	};
	Fixture original;
	const auto [stairs, aboard] = populate(original);

	// Part-way up the steps, and walking across the deck.
	original.Run(1.5);
	const std::vector<std::byte> save = original.world.Save();
	original.Run(2.0);

	Fixture loaded;
	loaded.world.Load(save);
	CHECK(loaded.world.Save() == save);
	loaded.Run(2.0);
	CHECK(loaded.world.StateHash() == original.world.StateHash());
	for (const entt::entity walker : {stairs, aboard})
	{
		CHECK(loaded.Place(walker).position == original.Place(walker).position);
		CHECK(loaded.Place(walker).orientation == original.Place(walker).orientation);
		CHECK(loaded.State(walker) == original.State(walker));
	}
	CHECK(original.Place(stairs).position.y == doctest::Approx(1.0 + kStanding).epsilon(0.01));
}


TEST_CASE(
    "Physics: characters, their controls and their saved state are refused where they cannot walk")
{
	SUBCASE("a world that saves no characters makes none")
	{
		Fixture fixture{false};
		fixture.Walker(kRoom, {0.0, 1.0, 0.0});
		CHECK_THROWS_WITH_AS(
		    fixture.world.Step(), doctest::Contains("PhysicsWorld::AttachCharacters"),
		    std::invalid_argument);
	}
	SUBCASE("a character's shape has an inside")
	{
		Fixture fixture;
		fixture.Add(BodyKind::Character, "sheet", kRoom, {0.0, 1.0, 0.0});
		CHECK_THROWS_WITH_AS(
		    fixture.world.Step(), doctest::Contains("which has no inside"), std::invalid_argument);
	}
	SUBCASE("what the game wrote is checked before the step walks it")
	{
		Fixture fixture;
		fixture.BuildRoom();
		const entt::entity walker = fixture.Walker(kRoom, {0.0, 1.0, 0.0});
		fixture.world.Step();
		entt::registry &registry = fixture.world.Registry();
		registry.emplace<Character>(walker, Character{.maxSlope = 2.0f});
		CHECK_THROWS_WITH_AS(
		    fixture.world.Step(), doctest::Contains("not from level to a right angle"),
		    std::invalid_argument);
		registry.replace<Character>(walker, Character{.stepHeight = -1.0f});
		CHECK_THROWS_AS(fixture.world.Step(), std::invalid_argument);
		registry.replace<Character>(walker);
		registry.emplace<CharacterControls>(
		    walker, CharacterControls{{std::numeric_limits<float>::infinity(), 0.0f, 0.0f}});
		CHECK_THROWS_WITH_AS(
		    fixture.world.Step(), doctest::Contains("not finite"), std::invalid_argument);
		registry.replace<CharacterControls>(walker);
		fixture.world.Step();
	}
	SUBCASE("controls from one who does not command it, or of no velocity, are refused")
	{
		Fixture fixture;
		fixture.BuildRoom();
		const entt::entity walker = fixture.Walker(kRoom, {0.0, 1.0, 0.0});
		const Sim::Controller owner{Sim::ControllerKind::Player, 1};
		const Sim::Controller other{Sim::ControllerKind::Player, 2};
		fixture.world.Registry().emplace<Sim::ControlledBy>(walker, owner);
		Sim::CommandQueue &commands = fixture.world.Commands();
		commands.Push(Physics::SetCharacterControls{other, walker, {{1.0f, 0.0f, 0.0f}}});
		commands.Push(
		    Physics::SetCharacterControls{
		        owner, walker, {{std::numeric_limits<float>::quiet_NaN(), 0.0f, 0.0f}}});
		commands.Push(Physics::SetCharacterControls{owner, walker, {{0.0f, 0.0f, -1.0f}}});
		fixture.world.Step();
		std::vector<std::string> refused;
		for (const Sim::SimEvent &event : fixture.world.Events().Take())
			if (const auto *refusal = event.event.try_cast<Physics::CharacterControlsRefused>())
				refused.push_back(refusal->reason.key);
		CHECK(
		    refused ==
		    std::vector<std::string>{"reason.physics.not_controller", "reason.physics.not_a_velocity"});
		CHECK(
		    fixture.world.Registry().get<CharacterControls>(walker).velocity ==
		    glm::vec3{0.0f, 0.0f, -1.0f});
	}
	SUBCASE("a save holding what a character cannot walk by")
	{
		Fixture original;
		original.BuildRoom();
		const entt::entity walker = original.Walker(kRoom, {0.0, 1.0, 0.0});
		original.Run(0.25);
		entt::registry &registry = original.world.Registry();
		Fixture loaded;
		const auto refused = [&](const char *problem)
		{
			CHECK_THROWS_WITH_AS(
			    loaded.world.Load(original.world.Save()), doctest::Contains(problem),
			    Serialise::FormatError);
		};
		registry.emplace<Character>(walker, Character{.maxSlope = -1.0f});
		refused("a slope of -1");
		registry.replace<Character>(walker);
		registry.emplace_or_replace<CharacterControls>(
		    walker, CharacterControls{{0.0f, std::numeric_limits<float>::max(), 0.0f}});
		refused("not finite");
		registry.replace<CharacterControls>(walker);
		registry.get<CharacterState>(walker).locomotion.x = std::numeric_limits<float>::infinity();
		refused("not finite");
		registry.get<CharacterState>(walker).locomotion.x = 0.0f;
		loaded.world.Load(original.world.Save());
	}
	SUBCASE("a save holding a character heavier than any, refused as its body is made")
	{
		Fixture original;
		original.Add(BodyKind::Dynamic, "floor", kRoom, {0.0, -0.5, 0.0});
		const entt::entity walker = original.Walker(kRoom, {0.0, 0.92, 0.0});
		original.world.Registry().get<Body>(walker).mass = std::numeric_limits<float>::max();
		Fixture loaded;
		loaded.world.Load(original.world.Save());
		CHECK_THROWS_WITH(loaded.world.Step(), doctest::Contains("not of none to 100000 kg"));
	}
}


TEST_CASE("Physics: a character made far off pushes nothing at its world's origin")
{
	// Jolt makes its character at the origin; the crate there overlaps one made there.
	Fixture fixture;
	const std::uint64_t empty = Sim::FrameId("Empty");
	const entt::entity crate = fixture.Add(BodyKind::Dynamic, "walker", empty, {0.45, 0.0, 0.0});
	fixture.Walker(empty, {10.0, 0.0, 0.0});
	fixture.world.Step();
	CHECK(fixture.world.Registry().get<Physics::Velocity>(crate).linear == glm::vec3{0.0f});
}


TEST_CASE("Physics: a character's ground gone after the step still saves and loads")
{
	Fixture original;
	original.BuildDeck();
	const entt::entity walker = original.Walker(kDeckFrame, {0.0, 0.95, 0.0}, "deck");
	original.Run(0.5);
	REQUIRE(original.State(walker).groundEntity == original.deck);
	original.world.Registry().destroy(original.deck);
	const std::vector<std::byte> save = original.world.Save();

	Fixture loaded;
	loaded.world.Load(save);
	CHECK(loaded.world.Save() == save);
	loaded.world.Step();
	original.world.Step();
	CHECK(loaded.State(walker).groundEntity == entt::null);
	CHECK(loaded.world.StateHash() == original.world.StateHash());
}


TEST_CASE("Physics: a character walking into a body begins the contact at the speed it walked")
{
	Fixture fixture;
	fixture.BuildRoom();
	const entt::entity walker = fixture.Walker(kRoom, {0.0, 1.0, 0.0});
	const entt::entity crate = fixture.Add(BodyKind::Dynamic, "walker", kRoom, {0.0, 1.0, -2.0});
	fixture.Run(0.5);
	fixture.Walk(walker, {0.0f, 0.0f, -2.0f});
	std::optional<Physics::ContactEvent> met;
	for (int step = 0; step < 90 && !met; ++step)
	{
		fixture.world.Step();
		for (const Physics::ContactEvent &contact : fixture.physics.Contacts())
			if (contact.phase == Physics::ContactPhase::Began && contact.first == walker &&
			    contact.second == crate)
				met = contact;
	}
	REQUIRE(met);

	// Its 2 m/s, the crate still before it: the crate is judged as it was before the character pushed
	// it.
	CHECK(met->speed == doctest::Approx(2.0f).epsilon(0.02));
}


TEST_CASE("Physics: a character's impact is judged before its push, however hard it pushes")
{
	for (const float strength : {100.0f, 500.0f, 1000.0f})
	{
		CAPTURE(strength);
		Fixture fixture;
		fixture.BuildRoom();
		const entt::entity walker = fixture.Walker(kRoom, {0.0, 1.0, 0.0});
		fixture.world.Registry().emplace<Character>(walker, Character{.maxStrength = strength});
		const entt::entity crate = fixture.Add(BodyKind::Dynamic, "walker", kRoom, {0.0, 1.0, -2.0});
		fixture.Run(0.5);
		fixture.Walk(walker, {0.0f, 0.0f, -2.0f});
		bool met = false;
		for (int step = 0; step < 90 && !met; ++step)
		{
			// The crate as the step begins, before the walker pushes it.
			const entt::registry &registry = fixture.world.Registry();
			const glm::vec3 walking = registry.get<Physics::Velocity>(walker).linear;
			const Physics::Velocity pushed = registry.get<Physics::Velocity>(crate);
			const glm::dvec3 centre = fixture.Place(crate).position;
			fixture.world.Step();
			for (const Physics::ContactEvent &contact : fixture.physics.Contacts())
			{
				if (contact.phase != Physics::ContactPhase::Began || contact.first != walker ||
				    contact.second != crate)
					continue;
				// Pushed above its centre in the steps before, the crate tips, so its spin counts.
				const glm::vec3 at =
				    pushed.linear + glm::cross(pushed.angular, glm::vec3{contact.point - centre});
				CHECK(
				    contact.speed ==
				    doctest::Approx(glm::dot(walking - at, contact.normal)).epsilon(0.01));
				met = true;
			}
		}
		CHECK(met);
	}
}


TEST_CASE("Physics: a world characters walk in refuses a dynamic body under a gram")
{
	Fixture fixture;
	const entt::entity mote = fixture.Add(BodyKind::Dynamic, "walker", kRoom, {0.0, 5.0, 0.0});
	fixture.world.Registry().get<Body>(mote).mass = 1.0e-4f;
	CHECK_THROWS_WITH_AS(
	    fixture.world.Step(), doctest::Contains("in a world characters walk in, which needs 0.001 kg"),
	    std::invalid_argument);
}


TEST_CASE("Physics: a sensor sees a character walk through it, and neither stops nor holds it")
{
	Fixture fixture;
	fixture.Add(BodyKind::Static, "floor", kRoom, {0.0, -0.5, 0.0});
	const entt::entity zone = fixture.Add(BodyKind::Static, "walker", kRoom, {0.0, 1.0, -2.0});
	fixture.world.Registry().get<Body>(zone).sensor = true;
	const entt::entity walker = fixture.Walker(kRoom, {0.0, 1.0, 0.0});
	fixture.Run(0.25);
	fixture.Walk(walker, {0.0f, 0.0f, -2.0f});
	std::optional<Physics::ContactEvent> began;
	bool ended = false;
	for (int step = 0; step < 120; ++step)
	{
		fixture.world.Step();
		for (const Physics::ContactEvent &contact : fixture.physics.Contacts())
		{
			if (contact.first != std::min(walker, zone) || contact.second != std::max(walker, zone))
				continue;
			if (contact.phase == Physics::ContactPhase::Began)
				began = contact;
			else
				ended = true;
		}
	}
	REQUIRE(began);
	CHECK(began->sensor);
	CHECK(began->speed == doctest::Approx(2.0f).epsilon(0.01));
	CHECK(ended);
	CHECK(fixture.Place(walker).position.z < -3.5);
	CHECK(fixture.State(walker).groundEntity != zone);
}


TEST_CASE("Physics: a character among more bodies than it keeps contacts for walks the same each run")
{
	// 300 static pellets in a grid around its capsule, past the 256 it keeps.
	const auto run = []
	{
		Fixture fixture;
		Physics::ShapeDefinition pellet;
		pellet.kind = Physics::ShapeKind::Box;
		pellet.halfExtents = {0.02f, 0.02f, 0.02f};
		fixture.physics.DefineShape("pellet", pellet);
		fixture.Add(BodyKind::Static, "floor", kRoom, {0.0, -0.5, 0.0});
		for (int x = 0; x < 10; ++x)
			for (int y = 0; y < 10; ++y)
				for (int z = 0; z < 3; ++z)
					fixture.Add(
					    BodyKind::Static, "pellet", kRoom,
					    {-0.3 + 0.06 * x, 0.2 + 0.15 * y, -0.06 + 0.06 * z});
		const entt::entity walker = fixture.Walker(kRoom, {0.0, 0.92, 0.0});
		fixture.Walk(walker, {0.0f, 0.0f, -1.0f});
		fixture.Run(0.5);
		return fixture.world.StateHash();
	};
	CHECK(run() == run());
}


TEST_CASE("Physics: the heaviest character stands on the lightest body")
{
	Fixture fixture;
	const entt::entity floor = fixture.Add(BodyKind::Dynamic, "floor", kRoom, {0.0, -0.5, 0.0});
	fixture.world.Registry().get<Body>(floor).mass = 1.0e-3f;
	const entt::entity walker = fixture.Walker(kRoom, {0.0, 0.92, 0.0});
	fixture.world.Registry().get<Body>(walker).mass = 1.0e5f;
	fixture.Run(0.25);
	CHECK(glm::length(fixture.world.Registry().get<Physics::Velocity>(floor).linear) <= 1.0e5f);
}


TEST_CASE("Physics: a character is held to the world's speed limit")
{
	SUBCASE("its saved velocity")
	{
		Fixture original;
		const entt::entity walker = original.Walker(77, {0.0, 0.0, 0.0});
		original.world.Registry().emplace<Physics::Velocity>(
		    walker, Physics::Velocity{{1.0e18f, 0.0f, 0.0f}});
		Fixture loaded;
		loaded.world.Load(original.world.Save());
		loaded.world.Step();
		CHECK(glm::length(loaded.world.Registry().get<Physics::Velocity>(walker).linear) <= 1.0e5f);
	}
	SUBCASE("its controls")
	{
		Fixture fixture;
		fixture.BuildRoom();
		const entt::entity walker = fixture.Walker(kRoom, {0.0, 1.0, 0.0});
		fixture.Run(0.5);
		fixture.Walk(walker, {1.0e18f, 0.0f, 0.0f});
		fixture.world.Step();
		CHECK(glm::length(fixture.world.Registry().get<Physics::Velocity>(walker).linear) <= 1.0e5f);
	}
	SUBCASE("a velocity past the limit, though one Jolt could take")
	{
		Fixture fixture;
		const entt::entity walker = fixture.Walker(77, {0.0, 0.0, 0.0});
		fixture.world.Registry().emplace<Physics::Velocity>(
		    walker, Physics::Velocity{{2.0e5f, 0.0f, 0.0f}});
		fixture.world.Step();
		CHECK(glm::length(fixture.world.Registry().get<Physics::Velocity>(walker).linear) <= 1.0e5f);
	}
}
