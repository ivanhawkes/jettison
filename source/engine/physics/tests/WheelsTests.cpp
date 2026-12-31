#include <jettison/physics/Wheels.h>

#include "Fixture.h"

#include <doctest/doctest.h>
#include <glm/geometric.hpp>
#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <limits>
#include <memory>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <jettison/physics/Components.h>
#include <jettison/physics/Flight.h>
#include <jettison/physics/PhysicsWorld.h>
#include <jettison/physics/Shape.h>
#include <jettison/sim/DefinitionRegistry.h>
#include <jettison/sim/SimWorld.h>
#include <jettison/sim/Snapshot.h>
#include <jettison/test/Scratch.h>
#include <jettison/vfs/FileSystem.h>

using namespace Jettison;
using Physics::Body;
using Physics::BodyKind;
using Physics::WheelContact;
using Physics::WheelDefinition;
using Physics::WheelsDefinition;
using PhysicsTests::Box;
using PhysicsTests::kGravity;
using PhysicsTests::kStep;

namespace
{
const std::uint64_t kRoom = Sim::FrameId("room");
constexpr glm::dvec3 kAhead{0.0, 0.0, -1.0};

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


WheelDefinition Wheel(double x, double z)
{
	WheelDefinition wheel;
	wheel.mount = {x, 0.0, z};
	wheel.radius = 0.4;
	wheel.width = 0.2;
	wheel.stands = 0.7;
	wheel.frequency = 2.0;
	wheel.damping = 0.5;
	wheel.tyre = "rubber";
	wheel.drive = 1.0;
	return wheel;
}


// A cart of 1000 kg by its body, on four wheels, the front pair steering.
WheelsDefinition Cart()
{
	WheelsDefinition cart;
	cart.chassis = {0.8f, 0.3f, 1.5f};
	cart.topSpeed = 10.0;
	cart.drive = {{0.0, 4000.0}, {8.0, 1000.0}};
	cart.reverse = 2000.0;
	cart.brake = 5000.0;
	cart.handbrake = 9000.0;
	cart.steering = {0.6, 5.0, 0.4f, 0.2f};
	cart.wheels = {Wheel(-1.0, -1.2), Wheel(1.0, -1.2), Wheel(-1.0, 1.2), Wheel(1.0, 1.2)};
	cart.wheels[0].steer = cart.wheels[1].steer = 1.0;
	cart.wheels[2].handbrake = cart.wheels[3].handbrake = 1.0;
	return cart;
}


// A floor of tar to z -20 and of ice past it, and a cart on it.
struct Yard
{
	explicit Yard(const WheelsDefinition &kind = Cart())
	    : physics{Setup(world)}, wheels{Physics::WheeledVehicles::Attach(world, physics)}
	{
		wheels.Define("rubber", Physics::TyreDefinition{0.9, 0.8, {{"ice", 0.1}}});
		wheels.Define("cart", kind);
		for (const auto &[shape, z] : {std::pair{"tar", 80.0}, std::pair{"ice", -120.0}})
			Put(shape, {0.0, -0.5, z}, BodyKind::Static);
		cart = Put("hull", {0.0, 0.7, 0.0}, BodyKind::Dynamic);
		world.Registry().emplace<Physics::FlightControls>(cart);
		world.Registry().emplace<Physics::Wheels>(cart, "cart");
	}


	static Physics::PhysicsWorld &Setup(Sim::SimWorld &world)
	{
		PhysicsTests::Prepare(world);
		Physics::PhysicsWorld &physics = Physics::PhysicsWorld::Attach(world);
		physics.DefineShape("hull", Box({0.8f, 0.3f, 1.5f}));
		for (const char *surface : {"tar", "ice"})
		{
			Physics::ShapeDefinition floor = Box({100.0f, 0.5f, 100.0f});
			floor.surface = surface;
			physics.DefineShape(surface, floor);
		}
		physics.DefineFrame(kRoom, std::make_unique<Room>());
		return physics;
	}


	entt::entity Put(const std::string &shape, const glm::dvec3 &at, BodyKind kind)
	{
		entt::registry &registry = world.Registry();
		const entt::entity entity = registry.create();
		registry.emplace<Sim::Transform>(entity, Sim::Transform{at});
		registry.emplace<Sim::InFrame>(entity, kRoom);
		registry.emplace<Body>(entity, Body{kind, shape, kind == BodyKind::Dynamic ? 1000.0f : 0.0f});
		if (kind == BodyKind::Dynamic)
			registry.emplace<Physics::Velocity>(entity);
		return entity;
	}


	void Drive(float ahead, float left, float handbrake, double seconds)
	{
		Physics::FlightControls controls;
		controls.linear = {0.0f, -handbrake, -ahead};
		controls.angular.y = left;
		world.Commands().Push(Physics::SetFlightControls{{}, cart, controls});
		PhysicsTests::Run(world, seconds);
	}


	const Sim::Transform &At() const
	{
		return world.Registry().get<Sim::Transform>(cart);
	}


	glm::dvec3 Moving() const
	{
		return glm::dvec3{world.Registry().get<Physics::Velocity>(cart).linear};
	}


	const Physics::WheelsShown &Shown() const
	{
		return world.Registry().get<Physics::WheelsShown>(cart);
	}


	// One wheel at the chassis's middle, on its own, as a game that steps its own vehicle casts it.
	std::optional<WheelContact> Meet(const glm::dvec3 &at, const glm::dvec3 &falling = {})
	{
		world.Registry().get<Sim::Transform>(cart).position = at;
		return Physics::MeetGround(
		    world.Registry(), physics, cart, {1.0, 0.0, 0.0, 0.0}, Wheel(0.0, 0.0),
		    {0.9, 0.8, {{"ice", 0.1}}}, 250.0, kAhead,
		    {1000.0, glm::dvec3{1.0}, {1.0, 0.0, 0.0, 0.0}, falling, {}}, kStep);
	}

	Sim::SimWorld world{kStep, 1};
	Physics::PhysicsWorld &physics;
	Physics::WheeledVehicles &wheels;
	entt::entity cart{entt::null};
};
} // namespace


TEST_CASE(
    "Wheels: one wheel's ray and spring bear its share of the chassis where it stands, and "
    "nothing over none")
{
	Yard yard;
	yard.world.Step();
	const double standing = 250.0 * 9.81 * kStep;
	const auto contact = yard.Meet({0.0, 0.7, 0.0});
	REQUIRE(contact);
	CHECK(contact->load == doctest::Approx(standing));
	CHECK(contact->arm.y == doctest::Approx(-0.7));
	CHECK(glm::distance(contact->normal, {0.0, 1.0, 0.0}) < 1e-6);
	CHECK(glm::distance(contact->ahead, kAhead) < 1e-6);
	CHECK(contact->side.x == doctest::Approx(1.0));

	// Pressed down it pushes more, its damper too as it comes down, and going up it never pulls.
	CHECK(yard.Meet({0.0, 0.65, 0.0})->load > 1.3 * standing);
	CHECK(yard.Meet({0.0, 0.7, 0.0}, {0.0, -1.0, 0.0})->load > 1.3 * standing);
	CHECK(yard.Meet({0.0, 0.7, 0.0}, {0.0, 9.0, 0.0})->load == 0.0);

	// At its reach, past it, and beside what leans too far to stand on.
	const double reach = Physics::ReachOf(Wheel(0.0, 0.0));
	CHECK(reach == doctest::Approx(0.7 + 9.81 / std::pow(4.0 * std::acos(-1.0), 2.0)));
	CHECK(yard.Meet({0.0, reach - 0.001, 0.0}));
	CHECK_FALSE(yard.Meet({0.0, reach + 0.001, 0.0}));
	yard.world.Registry().get<Sim::Transform>(yard.Put("tar", {}, BodyKind::Static)) = {
	    {0.0, 0.0, 60.0}, glm::angleAxis(glm::radians(65.0), glm::dvec3{1.0, 0.0, 0.0})};
	yard.world.Step();
	CHECK_FALSE(yard.Meet({0.0, 60.0, 90.0}));
}


TEST_CASE("Wheels: a tyre grips what the last step left under it, whatever has become of that since")
{
	Yard yard;
	entt::registry &registry = yard.world.Registry();
	const entt::entity ground = yard.Put("tar", {300.0, -0.5, 0.0}, BodyKind::Static);
	yard.world.Step();
	const glm::dvec3 over{300.0, 0.7, 0.0};
	REQUIRE(yard.Meet(over));
	CHECK(yard.Meet(over)->along == doctest::Approx(0.9));
	registry.get<Body>(ground).shape = "ice";
	CHECK(yard.Meet(over)->along == doctest::Approx(0.9));
	yard.world.Step();
	REQUIRE(yard.Meet(over));
	CHECK(yard.Meet(over)->along == doctest::Approx(0.09));

	registry.destroy(ground);
	REQUIRE(yard.Meet(over));
	CHECK(yard.Meet(over)->along == doctest::Approx(0.09));
	yard.world.Step();
	CHECK_FALSE(yard.Meet(over));
}


TEST_CASE("Wheels: a tyre's grip is its surface's share, and its best on one it does not name")
{
	Yard yard;
	yard.world.Step();
	const auto tar = yard.Meet({0.0, 0.7, 0.0});
	const auto ice = yard.Meet({0.0, 0.7, -40.0});
	REQUIRE(tar);
	REQUIRE(ice);
	CHECK(tar->along == 0.9);
	CHECK(tar->across == 0.8);
	CHECK(ice->along == doctest::Approx(0.09));
	CHECK(ice->across == doctest::Approx(0.08));
}


TEST_CASE(
    "Wheels: the power is shared out by load and by share, and leaves a wheel with none as it was")
{
	std::vector<WheelDefinition> wheels(3);
	wheels[0].drive = 1.0;
	wheels[1].drive = 0.5;
	std::vector<WheelContact> contacts(3);
	for (std::size_t index = 0; index < 3; ++index)
	{
		contacts[index].wheel = index;
		contacts[index].load = index == 1 ? 40.0 : 20.0;
		contacts[index].asked = 7.0;
	}
	Physics::ShareOut(contacts, wheels, &WheelDefinition::drive, 60.0);
	CHECK(contacts[0].asked == doctest::Approx(30.0));
	CHECK(contacts[1].asked == doctest::Approx(30.0));
	CHECK(contacts[2].asked == 7.0);

	// Nothing on the ground bears anything: nothing is given.
	for (WheelContact &contact : contacts)
		contact.load = 0.0;
	Physics::ShareOut(contacts, wheels, &WheelDefinition::drive, 60.0);
	CHECK(contacts[0].asked == 0.0);
}


TEST_CASE("Wheels: a wheel pulls no more than its grip, and holds sideways with what is left of it")
{
	WheelContact contact;
	contact.arm = {0.0, 0.0, 0.0};
	contact.normal = {0.0, 1.0, 0.0};
	contact.ahead = kAhead;
	contact.side = {1.0, 0.0, 0.0};
	contact.load = 100.0;
	contact.along = 0.5;
	contact.across = 0.25;
	const auto after = [&](double asked, double sliding)
	{
		contact.asked = asked;
		Physics::ChassisMotion motion{
		    10.0, glm::dvec3{1.0}, {1.0, 0.0, 0.0, 0.0}, {sliding, 0.0, 0.0}, {}};
		Physics::Grip(motion, std::span{&contact, 1});
		return motion.Linear();
	};
	// 50 N s along at most, on 10 kg, and 25 across, or all of a slide less than that.
	CHECK(after(30.0, 0.0).z == doctest::Approx(-3.0));
	CHECK(after(-90.0, 0.0).z == doctest::Approx(5.0));
	CHECK(after(0.0, 1.0).x == doctest::Approx(0.0));
	CHECK(after(0.0, 9.0).x == doctest::Approx(6.5));
	CHECK(after(30.0, 9.0).x == doctest::Approx(9.0 - 2.5 * 0.8));
	CHECK(after(50.0, 9.0).x == doctest::Approx(9.0));
}


TEST_CASE("Wheels: the drive's force is by speed, the steer less as it goes faster, and eased")
{
	const WheelsDefinition cart = Cart();
	CHECK(Physics::ForceAt(cart.drive, 0.0) == 4000.0);
	CHECK(Physics::ForceAt(cart.drive, 4.0) == doctest::Approx(2500.0));
	CHECK(Physics::ForceAt(cart.drive, 20.0) == 1000.0);
	CHECK(Physics::ForceAt({}, 1.0) == 0.0);

	// Full lock to where it would pull more than the cornering: v² 0.6 / 2.4 m = 5 m/s².
	CHECK(Physics::SteerOf(cart, 1.0, 4.4) == 0.6);
	CHECK(Physics::SteerOf(cart, -0.5, 10.0) == doctest::Approx(-0.5 * 5.0 * 2.4 / 100.0));
	WheelsDefinition crab = cart;
	for (WheelDefinition &wheel : crab.wheels)
		wheel.steer = 1.0;
	CHECK(Physics::SteerOf(crab, 1.0, 10.0) == 0.6);

	// Its rear pair turned the other way, half as far, it turns as one two thirds as long.
	WheelsDefinition both = cart;
	both.wheels[2].steer = both.wheels[3].steer = -0.5;
	CHECK(Physics::SteerOf(both, 1.0, 10.0) == doctest::Approx(5.0 * 1.6 / 100.0));

	CHECK(Physics::EaseSteer(cart.steering, 0.0f, 1.0f, 0.1f) == doctest::Approx(0.25f));
	CHECK(Physics::EaseSteer(cart.steering, 1.0f, 0.0f, 0.1f) == doctest::Approx(0.5f));
	CHECK(Physics::EaseSteer(cart.steering, 0.3f, -1.0f, 0.1f) == 0.0f);
	CHECK(Physics::EaseSteer(cart.steering, 0.9f, 1.0f, 0.1f) == 1.0f);
}


TEST_CASE("Wheels: a cart stands, drives, reverses, brakes, and shows its wheels and its engine")
{
	Yard yard;
	yard.Drive(0.0f, 0.0f, 0.0f, 2.0);
	const glm::dvec3 stood = yard.At().position;
	CHECK(stood.y == doctest::Approx(0.7).epsilon(0.001));
	CHECK(yard.Moving() == glm::dvec3{0.0});
	REQUIRE(yard.Shown().wheels.size() == 4);
	CHECK(yard.Shown().wheels[0].drop == doctest::Approx(0.3f).epsilon(0.01));
	CHECK(yard.Shown().effort == 0.0f);

	yard.Drive(1.0f, 0.0f, 0.0f, 1.0);
	CHECK(yard.Shown().effort == 1.0f);
	CHECK(yard.Shown().speed == doctest::Approx(-yard.Moving().z).epsilon(0.001));
	CHECK(yard.Shown().wheels[3].turning == doctest::Approx(yard.Shown().speed / 0.4f).epsilon(0.01));
	yard.Drive(1.0f, 0.0f, 0.0f, 8.0);
	CHECK(yard.Shown().speed == doctest::Approx(10.0f).epsilon(0.01));
	CHECK(yard.Shown().effort < 0.1f);

	Yard back;
	back.Drive(-1.0f, 0.0f, 0.0f, 1.0);
	CHECK(back.Shown().speed == doctest::Approx(-2.0f).epsilon(0.05));
	CHECK(back.Shown().effort == 1.0f);

	// Asked ahead as it goes back, it brakes first.
	back.Drive(1.0f, 0.0f, 0.0f, kStep);
	CHECK(back.Shown().effort == 0.0f);

	// Its front pair turned left, as its steer has them, and the rear not.
	Yard turning;
	turning.Drive(0.2f, 1.0f, 0.0f, 2.0);
	CHECK(turning.Shown().wheels[1].steer == doctest::Approx(std::atan(0.6)));
	CHECK(turning.Shown().wheels[2].steer == 0.0f);
	CHECK(turning.At().position.x < -0.5);
}


TEST_CASE(
    "Wheels: the handbrake holds its own wheels, stops the cart, and slides its tail out of a turn")
{
	const auto slid = [](float handbrake)
	{
		Yard yard;
		yard.Drive(1.0f, 0.0f, 0.0f, 3.0);
		yard.Drive(1.0f, 1.0f, handbrake, 0.7);
		const glm::dvec3 axle = yard.At().orientation * glm::dvec3{0.0, 0.0, 1.2};
		const glm::dvec3 turning{yard.world.Registry().get<Physics::Velocity>(yard.cart).angular};
		return std::abs(
		    glm::dot(
		        yard.Moving() + glm::cross(turning, axle),
		        yard.At().orientation * glm::dvec3{1.0, 0.0, 0.0}));
	};
	CHECK(slid(0.0f) < 0.2);
	CHECK(slid(1.0f) > 1.0);

	Yard yard;
	yard.Drive(1.0f, 0.0f, 0.0f, 2.0);
	yard.Drive(0.0f, 0.0f, 1.0f, 3.0);
	CHECK(yard.Moving() == glm::dvec3{0.0});
}


TEST_CASE("Wheels: a cart on ice gathers speed, turns and stops by what the ice allows")
{
	Yard yard;
	yard.world.Registry().get<Sim::Transform>(yard.cart).position.z = -40.0;
	yard.Drive(1.0f, 0.0f, 0.0f, 1.0);

	// A tenth of 0.9 g, where its drive would have it at 4 m/s.
	CHECK(yard.Shown().speed == doctest::Approx(0.88f).epsilon(0.05));
	yard.Drive(0.0f, 0.0f, 0.0f, 0.5);
	CHECK(yard.Shown().speed == doctest::Approx(0.44f).epsilon(0.1));
}


TEST_CASE("Wheels: a kind of vehicle is refused for each thing wrong with it, and the reason names it")
{
	Yard yard;
	const auto refused = [&](const std::function<void(WheelsDefinition &)> &change)
	{
		WheelsDefinition kind = Cart();
		change(kind);
		CHECK_THROWS_WITH_AS(
		    yard.wheels.Define("other", kind), doctest::Contains("wheels 'other'"),
		    std::invalid_argument);
	};
	constexpr double kNan = std::numeric_limits<double>::quiet_NaN();
	refused([](WheelsDefinition &kind) { kind.chassis.y = 0.0f; });
	refused([](WheelsDefinition &kind) { kind.carries = 0.0; });
	refused([](WheelsDefinition &kind) { kind.carries = 1.1; });
	refused([](WheelsDefinition &kind) { kind.topSpeed = kNan; });
	refused([](WheelsDefinition &kind) { kind.drive = {{2.0, 1.0}, {2.0, 1.0}}; });
	refused([](WheelsDefinition &kind) { kind.drive = {{-1.0, 1.0}}; });
	refused([](WheelsDefinition &kind) { kind.drive = {{0.0, -1.0}}; });
	refused([](WheelsDefinition &kind) { kind.reverse = -1.0; });
	refused([](WheelsDefinition &kind) { kind.brake = -1.0; });
	refused([](WheelsDefinition &kind) { kind.handbrake = kNan; });
	refused([](WheelsDefinition &kind) { kind.steering.lock = -0.1; });
	refused([](WheelsDefinition &kind) { kind.steering.cornering = 0.0; });
	refused([](WheelsDefinition &kind) { kind.steering.lockSeconds = 0.0f; });
	refused([](WheelsDefinition &kind) { kind.steering.centreSeconds = -1.0f; });
	refused([](WheelsDefinition &kind) { kind.wheels.clear(); });

	const auto wheel = [&](const std::function<void(WheelDefinition &)> &change)
	{ refused([&](WheelsDefinition &kind) { change(kind.wheels[2]); }); };
	wheel([](WheelDefinition &on) { on.mount.x = kNan; });
	wheel([](WheelDefinition &on) { on.radius = 0.0; });
	wheel([](WheelDefinition &on) { on.width = -1.0; });
	wheel([](WheelDefinition &on) { on.stands = 0.3; });
	wheel([](WheelDefinition &on) { on.frequency = 0.0; });
	wheel([](WheelDefinition &on) { on.frequency = 6.1; });
	wheel([](WheelDefinition &on) { on.damping = 1.1; });
	wheel([](WheelDefinition &on) { on.steer = -1.1; });
	wheel([](WheelDefinition &on) { on.drive = -1.0; });
	wheel([](WheelDefinition &on) { on.brake = -1.0; });
	wheel([](WheelDefinition &on) { on.handbrake = -1.0; });
	wheel([](WheelDefinition &on) { on.tyre = "wood"; });
	WheelsDefinition third = Cart();
	third.wheels[2].tyre = "wood";
	CHECK_THROWS_WITH(
	    yard.wheels.Define("other", third),
	    "Physics: wheels 'other': wheel 2: tyre 'wood' is not defined");
	CHECK_THROWS_AS(yard.wheels.Define("cart", Cart()), std::invalid_argument);

	const auto tyre = [&](const Physics::TyreDefinition &definition)
	{
		CHECK_THROWS_WITH_AS(
		    yard.wheels.Define("other", definition), doctest::Contains("tyre 'other'"),
		    std::invalid_argument);
	};
	tyre({0.0, 0.9, {}});
	tyre({0.9, kNan, {}});
	tyre({0.9, 0.9, {{"", 1.0}}});
	tyre({0.9, 0.9, {{"ice", 0.0}}});
	tyre({0.9, 0.9, {{"ice", 0.5}, {"ice", 0.4}}});
	CHECK_THROWS_AS(yard.wheels.Define("rubber", Physics::TyreDefinition{}), std::invalid_argument);

	// The stiffest there may be stands, and does not throw its vehicle.
	WheelsDefinition stiff = Cart();
	for (WheelDefinition &on : stiff.wheels)
	{
		on.frequency = Physics::kMostFrequency;
		on.damping = Physics::kMostDamping;
	}
	Yard still{stiff};
	still.world.Registry().get<Sim::Transform>(still.cart).position.y = 1.2;
	still.Drive(0.0f, 0.0f, 0.0f, 3.0);
	CHECK(still.At().position.y == doctest::Approx(0.7).epsilon(0.01));
	CHECK(still.Moving() == glm::dvec3{0.0});
}


TEST_CASE("Wheels: a kind and its tyre are read from files, a mod's patch of one over it")
{
	const Test::Scratch content{"wheels"};
	content.Put(
	    "defs/tyres/rubber.yaml", "version: 1\nalong: 0.8\nsurfaces: [{surface: mud, grip: 0.5}]\n");
	content.Put("defs/wheels/barrow.yaml", R"(version: 1
chassis: [0.3, 0.2, 0.5]
topSpeed: 2
drive: [{speed: 0, force: 50}]
steering: {lock: 0.5}
wheels:
  - {mount: [0, 0, -0.4], radius: 0.2, width: 0.05, stands: 0.3, frequency: 3, damping: 0.4, tyre: rubber, drive: 1}
)");
	const Test::Scratch mod{"wheels-mod"};
	mod.Put("defs/wheels/barrow.patch.yaml", "version: 1\nsteering: {lock: 0.9}\n");
	Vfs::FileSystem files;
	files.AddMount({"base", content.Directory(), false});
	files.AddMount({"mod", mod.Directory(), false});
	Yard yard;
	Sim::DefinitionRegistry definitions{files};
	definitions.Load<Physics::TyreDefinition>(
	    Physics::kTyresDirectory, Serialise::FormatVersion{Physics::kTyresVersion});
	definitions.Load<WheelsDefinition>(
	    Physics::kWheelsDirectory, Serialise::FormatVersion{Physics::kWheelsVersion});
	CHECK_THROWS_WITH_AS(
	    yard.wheels.Define(definitions), doctest::Contains("tyre 'rubber'"), std::invalid_argument);
	Sim::SimWorld fresh{kStep, 1};
	Physics::WheeledVehicles &wheels = Physics::WheeledVehicles::Attach(fresh, Yard::Setup(fresh));
	wheels.Define(definitions);
	const WheelsDefinition *barrow = wheels.Find("barrow");
	REQUIRE(barrow != nullptr);
	CHECK(barrow->steering.lock == 0.9);
	CHECK(barrow->topSpeed == 2.0);
	CHECK(barrow->wheels.at(0).stands == 0.3);
	CHECK(wheels.Find("cart") == nullptr);
}


TEST_CASE(
    "Wheels: a world saved as it drives goes on to the same bits, and one of a kind unknown is refused")
{
	Yard yard;
	yard.Drive(1.0f, 0.4f, 0.0f, 2.0);
	const std::vector<std::byte> saved = yard.world.Save();
	Yard loaded;
	loaded.world.Load(saved);
	for (int step = 0; step < 240; ++step)
	{
		yard.Drive(step < 120 ? 0.7f : 0.0f, -1.0f, step > 200 ? 1.0f : 0.0f, kStep);
		loaded.Drive(step < 120 ? 0.7f : 0.0f, -1.0f, step > 200 ? 1.0f : 0.0f, kStep);
		REQUIRE(loaded.At().position == yard.At().position);
		REQUIRE(loaded.At().orientation == yard.At().orientation);
	}

	// The same in every build.
	CHECK(yard.world.StateHash() == 0xb6406472ee45d7b5ull);

	yard.world.Registry().get<Physics::Wheels>(yard.cart).definition = "sledge";
	CHECK_THROWS_WITH_AS(yard.world.Step(), doctest::Contains("'sledge'"), std::invalid_argument);
	CHECK_THROWS_WITH(loaded.world.Load(yard.world.Save()), doctest::Contains("'sledge'"));
}


TEST_CASE("Wheels: a vehicle held still by what it is docked to is left alone")
{
	Yard yard;
	yard.world.Registry().get<Body>(yard.cart).kind = BodyKind::Kinematic;
	yard.Drive(1.0f, 0.0f, 0.0f, 1.0);
	CHECK(yard.At().position == glm::dvec3{0.0, 0.7, 0.0});
}
