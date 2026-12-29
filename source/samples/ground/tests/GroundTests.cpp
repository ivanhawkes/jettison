#include "Ground.h"
#include "Jointed.h"
#include "Rover.h"
#include "Vehicles.h"

#include <doctest/doctest.h>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <functional>
#include <iterator>
#include <map>
#include <memory>
#include <numbers>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <jettison/animation/BlendSpace.h>
#include <jettison/animation/Components.h>
#include <jettison/animation/ControlFile.h>
#include <jettison/animation/Playback.h>
#include <jettison/animation/RigLoader.h>
#include <jettison/app/Footing.h>
#include <jettison/app/Game.h>
#include <jettison/app/Obstruction.h>
#include <jettison/app/PoseParts.h>
#include <jettison/app/Rumble.h>
#include <jettison/audio/AudioSystem.h>
#include <jettison/audio/DrivenSounds.h>
#include <jettison/audio/EventSounds.h>
#include <jettison/audio/Rooms.h>
#include <jettison/audio/SurfaceSounds.h>
#include <jettison/console/Console.h>
#include <jettison/core/Bytes.h>
#include <jettison/core/File.h>
#include <jettison/cues/CueQueue.h>
#include <jettison/cues/Tags.h>
#include <jettison/host/Session.h>
#include <jettison/input/Actions.h>
#include <jettison/jobs/IoWorker.h>
#include <jettison/jobs/WorkerPool.h>
#include <jettison/math/Random.h>
#include <jettison/net/DelayLine.h>
#include <jettison/physics/Flight.h>
#include <jettison/physics/Parts.h>
#include <jettison/physics/PhysicsWorld.h>
#include <jettison/physics/Shape.h>
#include <jettison/physics/SnapshotPicker.h>
#include <jettison/physics/Wheels.h>
#include <jettison/render/Overlay.h>
#include <jettison/resource/ResourceManager.h>
#include <jettison/sample/GroundGame.h>
#include <jettison/sample/RoverInput.h>
#include <jettison/scene/Components.h>
#include <jettison/scene/Scene.h>
#include <jettison/scene/SceneSystems.h>
#include <jettison/scene/SimProxies.h>
#include <jettison/sim/DefinitionRegistry.h>
#include <jettison/sim/Events.h>
#include <jettison/sim/Predictor.h>
#include <jettison/sim/SaveGame.h>
#include <jettison/sim/SimWorld.h>
#include <jettison/sim/Snapshot.h>
#include <jettison/test/LogCapture.h>
#include <jettison/test/Scratch.h>
#include <jettison/ui/UiSystem.h>
#include <jettison/vfs/FileSystem.h>

using namespace Jettison;

namespace
{
constexpr double kStep = 1.0 / 60.0;
constexpr Sim::Controller kPlayer{Sim::ControllerKind::Player, 0};


// The ground sample's world, started through a session over its content as the shell starts it.
std::unique_ptr<Host::Session> StartGround()
{
	return std::make_unique<Host::Session>(
	    Host::Options{{{"base", JETTISON_GROUND_COOKED}}, kStep, 1},
	    std::make_unique<Sample::GroundWorld>());
}


struct Fixture
{
	std::unique_ptr<Host::Session> session{StartGround()};
	Sim::SimWorld &world{session->World()};
	entt::entity rover{Sample::FindRover(world.Registry())};


	void Drive(const Physics::FlightControls &controls, int steps)
	{
		world.Commands().Push(Physics::SetFlightControls{kPlayer, rover, controls});
		for (int step = 0; step < steps; ++step)
			world.Step();
	}


	const Sim::Transform &Rover() const
	{
		return world.Registry().get<Sim::Transform>(rover);
	}
};
} // namespace


TEST_CASE("Ground: the rover drives ahead and turns on the ground, under gravity, at its helm")
{
	Fixture fixture;
	CHECK(Sample::FindRover(fixture.world.Registry()) == fixture.rover);

	// Let go, it stays where it stands.
	fixture.Drive({}, 60);
	CHECK(fixture.Rover().position.y == doctest::Approx(Sample::kRoverStands).epsilon(0.02));
	CHECK(std::abs(fixture.Rover().position.z) < 0.01);

	// Five seconds ahead, along its -Z, held on the ground: 6 m/s² towards 12 m/s.
	Physics::FlightControls ahead;
	ahead.linear.z = -1.0f;
	fixture.Drive(ahead, 300);
	CHECK(fixture.Rover().position.z < -30.0);
	CHECK(fixture.Rover().position.y == doctest::Approx(Sample::kRoverStands).epsilon(0.02));

	// Turning left as it drives swings its nose towards -X, and keeps it upright.
	Physics::FlightControls turning = ahead;
	turning.angular.y = 1.0f;
	const double x = fixture.Rover().position.x;
	fixture.Drive(turning, 120);
	CHECK(fixture.Rover().position.x < x - 1.0);
	const glm::dvec3 up = fixture.Rover().orientation * glm::dvec3{0.0, 1.0, 0.0};
	CHECK(up.y > 0.99);
}


namespace
{
Physics::FlightControls Controls(float ahead, float left = 0.0f)
{
	Physics::FlightControls controls;
	controls.linear.z = -ahead;
	controls.angular.y = left;
	return controls;
}


Physics::PhysicsWorld &PhysicsOf(Sim::SimWorld &world)
{
	return dynamic_cast<Physics::PhysicsWorld &>(
	    *world.FindService(Physics::PhysicsWorld::kServiceName));
}


// A static body clear of the sample's ground, whose shape is the ground's or one the test defines.
void AddStatic(Sim::SimWorld &world, const std::string &shape, const Sim::Transform &transform)
{
	entt::registry &registry = world.Registry();
	const entt::entity body = registry.create();
	registry.emplace<Sim::Transform>(body, transform);
	registry.emplace<Sim::InFrame>(body, Sample::GroundFrame());
	registry.emplace<Physics::Body>(body, Physics::Body{Physics::BodyKind::Static, shape});
}

constexpr glm::dvec3 kElsewhere{1000.0, 0.0, 0.0};


// How the rover moves at the middle of its rear axle, in its own axes: where wheels that grip roll and
// do not slide, so any speed along X there is slip.
glm::dvec3 AtRearAxle(const Fixture &fixture)
{
	const Sim::Transform &at = fixture.Rover();
	const auto &velocity = fixture.world.Registry().get<Physics::Velocity>(fixture.rover);
	const glm::dvec3 axle = at.orientation * glm::dvec3{0.0, 0.0, Sample::kHalfWheelbase};
	return glm::conjugate(at.orientation) *
	       (glm::dvec3{velocity.linear} + glm::cross(glm::dvec3{velocity.angular}, axle));
}


double SlipDegrees(const Fixture &fixture)
{
	const glm::dvec3 moving = AtRearAxle(fixture);
	return std::abs(glm::degrees(std::atan2(moving.x, std::abs(moving.z))));
}


double LeanDegrees(const Fixture &fixture, const glm::dvec3 &up = {0.0, 1.0, 0.0})
{
	return glm::degrees(
	    std::acos(
	        std::min(glm::dot(fixture.Rover().orientation * glm::dvec3{0.0, 1.0, 0.0}, up), 1.0)));
}


// How many of the rover's wheels have nothing within a metre under them.
std::ptrdiff_t WheelsOverNothing(Fixture &fixture)
{
	const Sim::Transform &at = fixture.Rover();
	return std::ranges::count_if(
	    Sample::kWheelMounts,
	    [&](const glm::dvec3 &mount)
	    {
		    return !PhysicsOf(fixture.world)
		                .CastRay(
		                    Sample::GroundFrame(), at.position + at.orientation * mount,
		                    at.orientation * glm::dvec3{0.0, -1.0, 0.0}, 1.0,
		                    {.ignore = fixture.rover});
	    });
}


// Level ground elsewhere with a hole a metre long in its left half, 20 m ahead of the rover, stood on
// it.
void MakeHoledGround(Fixture &fixture)
{
	Physics::ShapeDefinition half;
	half.halfExtents = {5.0f, 0.5f, 50.0f};
	PhysicsOf(fixture.world).DefineShape("half", half);
	AddStatic(fixture.world, "half", {kElsewhere + glm::dvec3{5.0, -0.5, -20.0}});
	AddStatic(fixture.world, "half", {kElsewhere + glm::dvec3{-5.0, -0.5, 30.0}});
	AddStatic(fixture.world, "half", {kElsewhere + glm::dvec3{-5.0, -0.5, -71.0}});
	fixture.world.Registry().get<Sim::Transform>(fixture.rover) = {
	    kElsewhere + glm::dvec3{0.0, Sample::kRoverStands, 0.0}};
}
} // namespace


// As a box sliding on its friction the rover went round this turn sideways and then backwards, 130
// degrees from the way it faced (2026-12-26).
TEST_CASE("Ground: the rover grips in a turn at full speed, and as it brakes out of one")
{
	Fixture fixture;
	fixture.Drive(Controls(1.0f), 300);
	double slip = 0.0;
	double lean = 0.0;
	for (int step = 0; step < 240; ++step)
	{
		fixture.Drive(Controls(1.0f, 1.0f), 1);
		slip = std::max(slip, SlipDegrees(fixture));
		lean = std::max(lean, LeanDegrees(fixture));
	}
	const auto &velocity = fixture.world.Registry().get<Physics::Velocity>(fixture.rover);
	MESSAGE("slip ", slip, " degrees, lean ", lean, ", turning at ", velocity.angular.y);
	CHECK(slip < 1.5);
	CHECK(lean < 5.0);
	CHECK(velocity.angular.y > 0.35f);
	CHECK(glm::length(velocity.linear) > 11.5f);

	// Braked with the wheels still over, then straight: it slows along its way and does not come round.
	for (const float steer : {1.0f, 0.0f})
	{
		fixture.Drive(Controls(1.0f, 1.0f), 180);
		double sideways = 0.0;
		for (int step = 0; step < 100; ++step)
		{
			fixture.Drive(Controls(0.0f, steer), 1);
			sideways = std::max(sideways, std::abs(AtRearAxle(fixture).x));
		}
		MESSAGE("braking with steer ", steer, ", sideways ", sideways, " m/s");
		CHECK(sideways < 0.3);
	}
}


// The box slid 45 m in the ten seconds across a slope of 15 degrees, and 106 m across 20.
TEST_CASE("Ground: the rover holds on a slope, parked and driven across it")
{
	for (const double degrees : {15.0, 20.0, 30.0})
		for (const bool across : {true, false})
		{
			CAPTURE(degrees);
			CAPTURE(across);
			const glm::dvec3 axis = across ? glm::dvec3{0.0, 0.0, 1.0} : glm::dvec3{1.0, 0.0, 0.0};
			const glm::dquat tilt = glm::angleAxis(glm::radians(degrees), axis);
			Fixture fixture;
			Physics::ShapeDefinition slope;
			slope.halfExtents = {200.0f, 0.5f, 200.0f};
			PhysicsOf(fixture.world).DefineShape("slope", slope);
			AddStatic(fixture.world, "slope", {kElsewhere + tilt * glm::dvec3{0.0, -0.5, 0.0}, tilt});
			fixture.world.Registry().get<Sim::Transform>(fixture.rover) = {
			    kElsewhere + tilt * glm::dvec3{0.0, Sample::kRoverStands, 0.0}, tilt};
			fixture.Drive({}, 120);
			const glm::dvec3 parked = fixture.Rover().position;
			fixture.Drive({}, 600);
			CHECK(glm::distance(fixture.Rover().position, parked) < 1e-6);

			double sideways = 0.0;
			for (int step = 0; step < 300; ++step)
			{
				fixture.Drive(Controls(0.5f), 1);
				sideways = std::max(sideways, std::abs(AtRearAxle(fixture).x));
			}
			MESSAGE(degrees, " degrees: driven, sideways ", sideways, " m/s");
			CHECK(sideways < 0.15);
			CHECK(glm::distance(fixture.Rover().position, parked) > 10.0);
		}
}


TEST_CASE("Ground: a wheel off the ground does nothing, and the others hold the rover level")
{
	Fixture fixture;
	MakeHoledGround(fixture);
	double lean = 0.0;
	std::ptrdiff_t most = 0;
	for (int step = 0; step < 300; ++step)
	{
		fixture.Drive(Controls(1.0f), 1);
		lean = std::max(lean, LeanDegrees(fixture));
		most = std::max(most, WheelsOverNothing(fixture));
	}
	const glm::dvec3 went = fixture.Rover().position - kElsewhere;
	MESSAGE("over the hole: lean ", lean, " degrees, ", went.x, " m aside");
	CHECK(most == 1);
	CHECK(lean < 5.0);
	CHECK(went.z < -40.0);
	CHECK(std::abs(went.x) < 0.5);

	// In the air the keys change nothing: it falls, and that alone.
	auto &transform = fixture.world.Registry().get<Sim::Transform>(fixture.rover);
	auto &velocity = fixture.world.Registry().get<Physics::Velocity>(fixture.rover);
	transform = {kElsewhere + glm::dvec3{0.0, 20.0, 0.0}};
	velocity = {};
	fixture.Drive(Controls(1.0f, 1.0f), 30);
	CHECK(velocity.linear.x == 0.0f);
	CHECK(velocity.linear.z == 0.0f);
	CHECK(velocity.linear.y == doctest::Approx(-9.81 / 2.0).epsilon(0.001));
	CHECK(velocity.angular == glm::vec3{0.0f});

	// On its roof likewise.
	transform = {
	    kElsewhere + glm::dvec3{5.0, Sample::kRoverHalfExtents.y, 0.0},
	    glm::angleAxis(std::numbers::pi, glm::dvec3{0.0, 0.0, 1.0})};
	velocity = {};
	fixture.Drive({}, 60);
	const glm::dvec3 lay = transform.position;
	fixture.Drive(Controls(1.0f, 1.0f), 120);
	CHECK(glm::distance(transform.position, lay) < 1e-3);
}


TEST_CASE("Ground: the rover drives round a small planet, upright to the ground under it")
{
	constexpr double kRadius = 200.0;
	const std::uint64_t planet = Sim::FrameId("planet");
	class Planet final : public Physics::FrameModel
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
			return [](const glm::dvec3 &position) { return glm::normalize(position) * -9.81; };
		}
	};
	Fixture fixture;
	Physics::PhysicsWorld &physics = PhysicsOf(fixture.world);
	Physics::ShapeDefinition ball;
	ball.kind = Physics::ShapeKind::Sphere;
	ball.radius = static_cast<float>(kRadius);
	physics.DefineShape("planet", ball);
	physics.DefineFrame(planet, std::make_unique<Planet>());
	entt::registry &registry = fixture.world.Registry();
	const entt::entity body = registry.create();
	registry.emplace<Sim::Transform>(body);
	registry.emplace<Sim::InFrame>(body, planet);
	registry.emplace<Physics::Body>(body, Physics::Body{Physics::BodyKind::Static, "planet"});
	registry.get<Sim::Transform>(fixture.rover) = {{0.0, kRadius + Sample::kRoverStands, 0.0}};
	registry.get<Sim::InFrame>(fixture.rover).frame = planet;

	// Half way round and more, past where the world's up is the planet's down.
	fixture.Drive(Controls(1.0f), 60 * 60);
	const glm::dvec3 &position = fixture.Rover().position;
	CHECK(position.y < -0.9 * kRadius);
	CHECK(glm::length(position) - kRadius == doctest::Approx(Sample::kRoverStands).epsilon(0.05));
	CHECK(LeanDegrees(fixture, glm::normalize(position)) < 1.0);
}


// Its wheels keep nothing from step to step and it touches nothing in Jolt, so a load carries on to the
// same bits from anywhere: driven, turning, with a wheel over a hole, braked and at rest.
TEST_CASE("Ground: a save taken anywhere in a drive carries the rover on to the same bits")
{
	constexpr int kEvery = 7;
	constexpr int kCarried = 90;
	for (const bool holed : {false, true})
	{
		CAPTURE(holed);
		const auto controlsAt = [holed](int step)
		{
			if (holed)
				return Controls(step < 260 ? 1.0f : 0.0f, step >= 200 && step < 260 ? -1.0f : 0.0f);
			return step < 100   ? Controls(1.0f)
			       : step < 220 ? Controls(1.0f, 1.0f)
			       : step < 340 ? Controls(0.0f, 1.0f)
			       : step < 440 ? Controls(-1.0f, -1.0f)
			                    : Controls(0.0f);
		};
		const int steps = holed ? 480 : 700;
		Fixture unbroken;
		Fixture loaded;
		if (holed)
		{
			MakeHoledGround(unbroken);
			MakeHoledGround(loaded);
		}
		std::vector<std::pair<Sim::Transform, Physics::Velocity>> went;
		std::map<int, std::vector<std::byte>> saves;
		int overHole = 0;
		for (int step = 0; step < steps; ++step)
		{
			const bool hanging = WheelsOverNothing(unbroken) == 1;
			if (step % kEvery == 0 || hanging)
				saves.emplace(step, unbroken.world.Save());
			overHole += hanging ? 1 : 0;
			unbroken.Drive(controlsAt(step), 1);
			went.emplace_back(
			    unbroken.Rover(), unbroken.world.Registry().get<Physics::Velocity>(unbroken.rover));
		}
		CHECK((overHole > 0) == holed);
		int differ = 0;
		for (const auto &[from, save] : saves)
		{
			loaded.world.Load(save);
			REQUIRE(Sample::FindRover(loaded.world.Registry()) == loaded.rover);
			for (int step = from; step < std::min(from + kCarried, steps); ++step)
			{
				loaded.Drive(controlsAt(step), 1);
				const auto &[transform, velocity] = went[static_cast<std::size_t>(step)];
				if (loaded.Rover().position != transform.position ||
				    loaded.Rover().orientation != transform.orientation ||
				    loaded.world.Registry().get<Physics::Velocity>(loaded.rover) != velocity)
				{
					++differ;
					MESSAGE("saved at ", from, ", differs at ", step);
					break;
				}
			}
		}
		MESSAGE(saves.size(), " saves, ", overHole, " over the hole, ", differ, " differ");
		CHECK(differ == 0);
	}
}


TEST_CASE("Ground: the same drive gives the same world, and a save taken part-way carries on to it")
{
	Physics::FlightControls ahead;
	ahead.linear.z = -1.0f;
	Physics::FlightControls turning = ahead;
	turning.angular.y = 1.0f;

	Fixture first;
	first.Drive(ahead, 120);
	const std::vector<std::byte> saved = first.world.Save();
	first.Drive(turning, 120);

	Fixture second;
	second.Drive(ahead, 120);
	CHECK(second.world.Save() == saved);
	second.Drive(turning, 120);
	CHECK(second.world.StateHash() == first.world.StateHash());

	Fixture loaded;
	loaded.world.Load(saved);
	loaded.rover = Sample::FindRover(loaded.world.Registry());
	REQUIRE(loaded.rover == first.rover);
	loaded.Drive(turning, 120);

	// But for the lander, asleep on its pad as the save was taken: a load wakes a sleeper, which
	// settles again within a hair of where it was (docs/physics.md, "Sleep").
	CHECK(loaded.Rover().position == first.Rover().position);
	CHECK(loaded.Rover().orientation == first.Rover().orientation);
	const entt::entity lander = Sample::FindLander(first.world.Registry());
	CHECK(
	    glm::distance(
	        loaded.world.Registry().get<Sim::Transform>(lander).position,
	        first.world.Registry().get<Sim::Transform>(lander).position) < 1.0e-4);
}


TEST_CASE("Ground: W and S drive the rover, and A and D turn it, in the game's context")
{
	using Input::Keys::Character;
	Input::InputSystem input;
	const Sample::RoverInput keys{input};
	input.PushContext(Sample::RoverInput::kContext);

	input.SetButton(Character('w'), true);
	input.SetButton(Character('a'), true);
	input.Poll();
	Physics::FlightControls controls = keys.Read(input);
	CHECK(controls.linear.z == -1.0f);
	CHECK(controls.angular.y == 1.0f);

	input.SetButton(Character('w'), false);
	input.SetButton(Character('a'), false);
	input.SetButton(Character('s'), true);
	input.SetButton(Character('d'), true);
	input.Poll();
	controls = keys.Read(input);
	CHECK(controls.linear.z == 1.0f);
	CHECK(controls.angular.y == -1.0f);
}


TEST_CASE("Ground: a gamepad drives the rover by how far its triggers and its stick are moved")
{
	Input::InputSystem input;
	const Sample::RoverInput rover{input};
	input.PushContext(Sample::RoverInput::kContext);
	const auto read = [&](float stick, float left, float right)
	{
		input.SetAxis(Input::Gamepad::LeftX, stick);
		input.SetAxis(Input::Gamepad::LeftTrigger, left);
		input.SetAxis(Input::Gamepad::RightTrigger, right);
		input.Poll();
		return rover.Read(input);
	};

	// At rest, its stick a little off centre as a worn one is, it asks for nothing.
	CHECK(read(0.0f, 0.0f, 0.0f) == Physics::FlightControls{});
	CHECK(read(-0.08f, 0.05f, 0.05f) == Physics::FlightControls{});

	// A trigger alone drives: the right ahead, the left astern.
	CHECK(read(0.0f, 0.0f, 1.0f).linear.z == -1.0f);
	CHECK(read(0.0f, 1.0f, 0.0f).linear.z == 1.0f);
	CHECK(read(0.0f, 0.0f, 0.55f).linear.z == doctest::Approx(-0.5));

	// Half of the stick's way past its dead zone is half the lock.
	CHECK(read(-0.55f, 0.0f, 0.0f).angular.y == doctest::Approx(0.5));
	CHECK(read(0.55f, 0.0f, 0.0f).angular.y == doctest::Approx(-0.5));
	CHECK(read(-1.0f, 0.0f, 0.0f).angular.y == 1.0f);
}

namespace
{
// The shell as the ground game reads it, without a window: the sample's world started through a
// session, its scene, with its cooked content's resources, the input with the game's context pushed,
// and the snapshots taken again on a resync. What the game does not read throws.
class TestShell final : public App::Shell
{
  public:
	TestShell()
	{
		assets.AddMount({"base", JETTISON_GROUND_COOKED});
		Animation::RegisterRigLoader(resources);
		Animation::RegisterControlFileLoader(resources);
		Animation::RegisterBlendSpaceLoader(resources);
		scene.Load(JETTISON_GROUND_SCENE);
	}


	Sim::SimWorld &World() override
	{
		return world;
	}


	void Show(Sim::SimWorld * /*world*/, App::ShownSteps /*steps*/) override
	{
		throw std::logic_error{"not read"};
	}


	void Resync() override
	{
		snapshot = Sim::Capture(world);
	}


	Scene::Scene &Scene() override
	{
		return scene;
	}


	const Sim::Snapshot &Snapshot() const override
	{
		return snapshot;
	}


	const Sim::Snapshot &Previous() const override
	{
		return snapshot;
	}


	double Alpha() const override
	{
		return 1.0;
	}


	entt::entity ActiveCamera() const override
	{
		return entt::null;
	}


	void SetFade(const glm::vec3 & /*colour*/, float /*amount*/) override
	{
	}


	bool SceneReady() const override
	{
		return true;
	}


	Vfs::FileSystem &Assets() override
	{
		return assets;
	}


	Resource::ResourceManager &Resources() override
	{
		return resources;
	}


	Input::InputSystem &Input() override
	{
		return input;
	}


	Cues::CueQueue &Cues() override
	{
		return cues;
	}


	void SetGameContext(std::string_view context) override
	{
		input.PushContext(context);
	}


	Sim::Controller Player() const override
	{
		return kPlayer;
	}


	void PlaySequence(std::string_view /*name*/, double /*from*/) override
	{
	}


	void SetPalette(std::string_view name) override
	{
		palette = name;
	}


	std::string_view Palette() const override
	{
		return palette;
	}


	Core::Config &UserSettings() override
	{
		throw std::logic_error{"not read"};
	}


	void SaveSettings() override
	{
		throw std::logic_error{"not read"};
	}


	std::vector<App::DisplaySetting> DisplaySettings() const override
	{
		return display;
	}


	void SetDisplaySetting(std::string_view key, std::string_view value) override
	{
		const auto setting = std::ranges::find(display, key, &App::DisplaySetting::key);
		if (std::ranges::find(setting->choices, value, &App::DisplayChoice::value)->why.empty())
			setting->value = value;
		else
			throw std::invalid_argument{"this run cannot have it"};
		if (!setting->restart)
			setting->current = value;
		else if (setting->value != setting->current)
			setting->why = App::kWhyRestart;
	}

	std::unique_ptr<Host::Session> session{StartGround()};
	Sim::SimWorld &world{session->World()};
	Vfs::FileSystem assets;
	Jobs::IoWorker worker;
	Resource::ResourceManager resources{assets, worker, {.hotReload = false, .pollInterval = {}}};
	Scene::Scene scene{&resources};
	Input::InputSystem input;
	Cues::CueQueue cues;
	Sim::Snapshot snapshot;
	std::string palette{"mocha"};

	// One changed at once, one at the next start, and one the device does not have.
	std::vector<App::DisplaySetting> display{
	    {.key = "render.frameLimit",
	     .name = "display.setting.frame_limit",
	     .value = "0",
	     .current = "0",
	     .why = {},
	     .choices = {{"0", "display.value.no_limit", {}, {}}, {"60", "display.value.frames", {}, {}}}},
	    {.key = "render.meshlets",
	     .name = "display.setting.meshlets",
	     .value = "true",
	     .current = "true",
	     .why = {},
	     .restart = true,
	     .choices = {{"true", "display.value.on", {}, {}}, {"false", "display.value.off", {}, {}}}},
	    {.key = "render.rayTracing",
	     .name = "display.setting.ray_tracing",
	     .value = "false",
	     .current = "false",
	     .why = {},
	     .restart = true,
	     .choices = {
	         {"true", "display.value.on", std::string{App::kWhyDevice}, {}},
	         {"false", "display.value.off", {}, {}}}}};
};


// A frame of the shell's: the keys polled, read by the game, a step, and the proxies placed from the
// snapshots, as the shell's sync does.
void Frame(Sample::GroundGame &game, TestShell &shell)
{
	shell.input.Poll();
	game.PollInput(shell.input, shell);
	shell.world.Step();
	const Sim::Snapshot previous = shell.snapshot;
	shell.Resync();
	Scene::SyncSimProxies(shell.scene.Registry(), previous, shell.snapshot, 1.0, kStep);
}
} // namespace


TEST_CASE("Ground: the game drives its rover from the keys, through a save held at full ahead")
{
	using Input::Keys::Character;
	TestShell shell;
	Sample::GroundGame game;
	game.Register(shell);
	game.SceneLoaded(shell);
	const entt::entity rover = Sample::FindRover(shell.world.Registry());
	REQUIRE(rover != entt::null);
	CHECK(game.Describe(rover) == "the rover");
	const std::vector<entt::entity> ground = Sample::FindGround(shell.world.Registry());
	CHECK(ground.size() == 4);
	for (const entt::entity cluster : ground)
		CHECK(game.Describe(cluster) == "the ground");
	const auto controls = [&] { return shell.world.Registry().get<Physics::FlightControls>(rover); };

	// The rover's proxy and the walker's are the game's, built rather than authored, so the scene
	// written while the rover drives is the scene loaded.
	entt::registry &scene = shell.scene.Registry();
	const auto proxies = scene.view<const Scene::SimProxyComponent>();
	const std::size_t placed = proxies.size();
	REQUIRE(placed > 3);
	const auto proxyOf = [&](entt::entity simEntity)
	{
		for (const auto [proxy, component] : proxies.each())
			if (component.simEntity == simEntity)
				return proxy;
		return entt::entity{entt::null};
	};
	const entt::entity proxy = proxyOf(rover);
	REQUIRE(proxy != entt::null);
	CHECK(proxyOf(Sample::FindWalker(shell.world.Registry())) != entt::null);
	CHECK(scene.all_of<Scene::BuiltComponent>(proxy));
	const std::string authored = shell.scene.SaveText();

	shell.input.SetButton(Character('w'), true);
	for (int frame = 0; frame < 60; ++frame)
		Frame(game, shell);
	CHECK(controls().linear.z == -1.0f);
	CHECK(scene.get<Scene::SimProxyComponent>(proxy).position.z < -1.0);
	CHECK(shell.scene.SaveText() == authored);

	// Its hull and four wheels are the proxy's children, and A held turns the front pair left, to the
	// angle its wheels steer it by.
	shell.input.SetButton(Character('a'), true);
	for (int frame = 0; frame < 30; ++frame)
		Frame(game, shell);
	CHECK(controls().angular.y == 1.0f);
	game.TurnWheels(scene, shell);
	shell.input.SetButton(Character('a'), false);
	const double steer = std::atan(
	    Physics::SteerOf(
	        *shell.session->Definitions().Find<Physics::WheelsDefinition>("rover"), 1.0,
	        glm::length(*scene.get<Scene::SimProxyComponent>(proxy).velocity)));
	int turned = 0;
	int wheels = 0;
	for (const auto [part, mesh, parent, transform] :
	     scene.view<Scene::MeshComponent, Scene::ParentComponent, Scene::TransformComponent>().each())
		if (parent.entity == proxy && mesh.shape == Scene::Shape::Cylinder)
		{
			++wheels;
			const bool front = transform.translation.z < 0.0;
			CHECK(double{transform.rotation.y} == doctest::Approx(front ? steer : 0.0).epsilon(0.02));
			turned += transform.rotation.y > 0.0f ? 1 : 0;
		}
	CHECK(wheels == 4);
	CHECK(turned == 2);

	// Saved with W held, then let go, then loaded: the keys, still let go, stop the rover again. The
	// ground under it had a step elsewhere, as a level since changed would have.
	const auto step = [&world = shell.world]() -> glm::dvec3 &
	{
		const auto &things =
		    dynamic_cast<Sim::AuthoredThings &>(*world.FindService(Sim::AuthoredThings::kServiceName));
		return world.Registry().get<Sim::Transform>(things.Find(Sample::kLevel, "step-1")).position;
	};
	const glm::dvec3 stepAt = step();
	step().x += 1.0;
	const std::vector<std::byte> saved = shell.world.Save();
	shell.input.SetButton(Character('w'), false);
	Frame(game, shell);
	CHECK(controls().linear.z == 0.0f);
	shell.world.Load(saved);
	game.Loaded(shell);
	CHECK(step() == stepAt);
	REQUIRE(controls().linear.z == -1.0f);
	Frame(game, shell);
	CHECK(controls().linear.z == 0.0f);
	CHECK(proxies.size() == placed);
	CHECK(proxyOf(rover) == proxy);
	CHECK(proxyOf(Sample::FindLander(shell.world.Registry())) != entt::null);

	// The rover's events are the player's to hear, and another's are not.
	const entt::entity other = shell.world.Registry().create();
	CHECK(game.Hears({0, entt::meta_any{Physics::FlightControlsRefused{kPlayer, rover, {}}}}));
	CHECK_FALSE(game.Hears({0, entt::meta_any{Physics::FlightControlsRefused{kPlayer, other, {}}}}));
}


TEST_CASE("Ground: the rover's wheels are drawn rolling over the ground they cover, on their springs")
{
	TestShell shell;
	Sample::GroundGame game;
	game.Register(shell);
	game.SceneLoaded(shell);
	entt::registry &scene = shell.scene.Registry();
	const entt::entity rover = Sample::FindRover(shell.world.Registry());
	const auto at = [&] { return shell.world.Registry().get<Sim::Transform>(rover); };
	std::vector<entt::entity> wheels;
	for (const auto [part, rotation, parent] :
	     scene.view<Animation::RotationAnimationComponent, Scene::ParentComponent>().each())
		if (scene.get<Scene::SimProxyComponent>(parent.entity).simEntity == rover)
			wheels.push_back(part);
	REQUIRE(wheels.size() == 4);
	const auto angle = [&](entt::entity wheel)
	{ return double{scene.get<Animation::RotationAnimationComponent>(wheel).angle}; };

	Frame(game, shell);
	game.TurnWheels(scene, shell);
	const double from = at().position.z;
	std::array<double, 4> before{};
	std::ranges::transform(wheels, before.begin(), angle);
	shell.input.SetButton(Input::Keys::Character('w'), true);
	for (int frame = 0; frame < 90; ++frame)
	{
		Frame(game, shell);
		game.TurnWheels(scene, shell);
	}
	const double rolled = (from - at().position.z) / Sample::kWheelRadius;
	REQUIRE(rolled > 2.0 * std::numbers::pi);
	for (std::size_t wheel = 0; wheel < wheels.size(); ++wheel)
	{
		CHECK(
		    std::abs(
		        std::remainder(angle(wheels[wheel]) - before[wheel] - rolled, 2.0 * std::numbers::pi)) <
		    0.05);
		const auto &placed = scene.get<Scene::TransformComponent>(wheels[wheel]);
		const double low = at().position.y + placed.translation.y;
		CHECK(low == doctest::Approx(Sample::kWheelRadius).epsilon(0.1));
	}

	// Going sideways, as in a slide, they do not turn.
	std::ranges::transform(wheels, before.begin(), angle);
	entt::registry &world = shell.world.Registry();
	world.get<Sim::Transform>(rover).position.y += 20.0;
	world.get<Physics::Velocity>(rover) = {
	    glm::vec3{at().orientation * glm::dvec3{30.0, 0.0, 0.0}}, glm::vec3{0.0f}};
	Frame(game, shell);
	game.TurnWheels(scene, shell);
	for (std::size_t wheel = 0; wheel < wheels.size(); ++wheel)
		CHECK(angle(wheels[wheel]) == doctest::Approx(before[wheel]).epsilon(0.01));
}


TEST_CASE("Ground: the truck is got into by a key, a pad and the console, and the engine heard is its")
{
	TestShell shell;
	Sample::GroundGame game;
	game.Register(shell);
	game.SceneLoaded(shell);
	Console::Console console;
	game.AddCommands(console, shell);
	entt::registry &scene = shell.scene.Registry();
	const entt::registry &world = shell.world.Registry();
	const std::vector<entt::entity> vehicles = Sample::FindVehicles(world);
	REQUIRE(vehicles.size() == 2);
	const entt::entity rover = vehicles[0];
	const entt::entity truck = vehicles[1];
	const auto heard = [&]
	{
		const auto engines = scene.view<const Audio::DrivenSoundComponent>();
		REQUIRE(engines.size() == 1);
		return scene.get<Scene::SimProxyComponent>(engines.front()).simEntity;
	};
	const auto press = [&](Input::InputCode code)
	{
		shell.input.SetButton(code, true);
		Frame(game, shell);
		shell.input.SetButton(code, false);
		Frame(game, shell);
	};
	const std::string authored = shell.scene.SaveText();
	CHECK(heard() == rover);
	CHECK(game.Describe(truck) == "the truck");
	CHECK(Scene::FindById(scene, "truck/cab") != entt::null);

	// With the key ahead held: the rover is let go of, and the truck goes on it at once.
	shell.input.SetButton(Input::Keys::Character('w'), true);
	Frame(game, shell);
	press(Input::Keys::Character('f'));
	CHECK(Sample::FindDriven(world) == truck);
	CHECK(heard() == truck);
	CHECK(world.get<Physics::FlightControls>(rover).linear.z == 0.0f);
	CHECK(world.get<Physics::FlightControls>(truck).linear.z == -1.0f);
	CHECK(game.Hears({0, entt::meta_any{Physics::FlightControlsRefused{kPlayer, truck, {}}}}));
	shell.input.SetButton(Input::Keys::Character('w'), false);
	shell.input.SetButton(Input::Keys::Space, true);
	Frame(game, shell);
	CHECK(world.get<Physics::FlightControls>(truck).linear.y == -1.0f);
	shell.input.SetButton(Input::Keys::Space, false);

	// Saved in it, and loaded once back in the rover: in the truck again.
	const std::vector<std::byte> saved = shell.world.Save();
	press(Input::Gamepad::Y);
	CHECK(Sample::FindDriven(world) == rover);
	shell.world.Load(saved);
	game.Loaded(shell);
	CHECK(heard() == truck);
	console.Execute("board rover");
	Frame(game, shell);
	CHECK(Sample::FindDriven(world) == rover);
	CHECK(heard() == rover);
	CHECK(console.ErrorsPrinted() == 0);
	console.Execute("board bus");
	CHECK(console.ErrorsPrinted() == 1);
	CHECK(shell.scene.SaveText() == authored);
}


TEST_CASE("Ground: the trailer and the gate are worked by the console, and drawn while they are there")
{
	TestShell shell;
	Sample::GroundGame game;
	game.Register(shell);
	game.SceneLoaded(shell);
	Console::Console console;
	game.AddCommands(console, shell);
	entt::registry &scene = shell.scene.Registry();
	const auto count = [&]
	{
		return std::pair{
		    scene.storage<entt::entity>().free_list(), scene.view<Scene::SimProxyComponent>().size()};
	};
	const auto before = count();
	const std::string authored = shell.scene.SaveText();
	console.Execute("trailer on");
	console.Execute("gate open");
	for (int frame = 0; frame < 60; ++frame)
	{
		Frame(game, shell);
		game.TurnWheels(scene, shell);
	}
	CHECK(count().second == before.second + 2);
	CHECK(shell.scene.SaveText() == authored);
	const entt::entity gate = Sample::FindGate(shell.world.Registry());
	CHECK(shell.world.Registry().get<Sim::Transform>(gate).orientation.w < 0.99);

	// Kept through a load, and gone with the trailer.
	const std::vector<std::byte> saved = shell.world.Save();
	console.Execute("trailer off");
	Frame(game, shell);
	Frame(game, shell);
	CHECK(count() == before);
	shell.world.Load(saved);
	game.Loaded(shell);
	CHECK(count().second == before.second + 2);
	CHECK(console.ErrorsPrinted() == 0);
	console.Execute("trailer sideways");
	console.Execute("gate ajar");
	CHECK(console.ErrorsPrinted() == 2);
}


TEST_CASE("Ground: two players drive a vehicle each, a gamepad each or one the keyboard")
{
	TestShell shell;
	Sample::GroundGame game;
	game.Register(shell);
	game.SceneLoaded(shell);
	Console::Console console;
	game.AddCommands(console, shell);
	const entt::registry &world = shell.world.Registry();
	const std::vector<entt::entity> vehicles = Sample::FindVehicles(world);
	const auto ahead = [&](std::size_t vehicle)
	{ return -world.get<Physics::FlightControls>(vehicles[vehicle]).linear.z; };
	constexpr std::size_t kRover = 0;
	constexpr std::size_t kTruck = 1;
	Input::PadState one;
	Input::PadState two;
	const auto frame = [&]
	{
		shell.input.SetPad(0, one);
		shell.input.SetPad(1, two);
		Frame(game, shell);
	};
	bool &firstA = one.buttons[Input::Gamepad::A.code];
	bool &secondA = two.buttons[Input::Gamepad::A.code];
	float &firstTrigger = one.axes[Input::Gamepad::RightTrigger.code];
	float &secondTrigger = two.axes[Input::Gamepad::RightTrigger.code];

	// No one drives until they join, the second gamepad here before the first; and the window is in
	// halves.
	entt::registry &scene = shell.scene.Registry();
	CHECK(Scene::HalfCamera(scene) == entt::null);
	console.Execute("players 2");
	firstTrigger = 1.0f;
	frame();
	CHECK(ahead(kRover) == 0.0f);
	secondA = true;
	frame();
	secondA = false;
	firstA = true;
	frame();
	firstA = false;
	secondTrigger = 0.55f;
	frame();
	CHECK(ahead(kRover) == doctest::Approx(0.5));
	CHECK(ahead(kTruck) == 1.0f);
	CHECK(scene.view<const Audio::DrivenSoundComponent>().size() == 2);
	const entt::entity half = Scene::HalfCamera(scene);
	REQUIRE(half != entt::null);
	CHECK(Scene::ActiveCamera(scene) != half);

	// Its camera is behind the second's vehicle.
	Ecs::Scheduler frames;
	for (const char *name : {"camera.rig", "camera.sequence", "scene.update", "audio.update"})
		frames.Register({name, Ecs::TickPhase::Presentation, {}, {}, [](entt::registry &, double) {}});
	game.RegisterFrame(frames, shell);
	frames.Run(Ecs::TickPhase::Presentation, scene, kStep);
	const glm::dvec3 behind = scene.get<const Scene::CameraPoseComponent>(half).position -
	                          world.get<const Sim::Transform>(vehicles[kTruck]).position;
	CHECK(glm::length(behind) == doctest::Approx(std::hypot(3.0, 9.0)).epsilon(0.05));

	// One pulled out: its vehicle is let go of, and the other's goes on.
	shell.input.SetPad(1, std::nullopt);
	Frame(game, shell);
	CHECK(ahead(kRover) == 0.0f);
	CHECK(ahead(kTruck) == 1.0f);

	// The seats changed: each drives the other's, the truck now the one at the helm.
	console.Execute("board truck");
	frame();
	CHECK(ahead(kRover) == 1.0f);
	CHECK(ahead(kTruck) == doctest::Approx(0.5));

	// One player again: the second's vehicle stops. Then two, the keyboard first.
	console.Execute("players 1");
	frame();
	CHECK(ahead(kRover) == 0.0f);
	CHECK(Scene::HalfCamera(scene) == entt::null);
	CHECK(scene.view<const Audio::DrivenSoundComponent>().size() == 1);
	console.Execute("players 2");
	shell.input.SetButton(Input::Keys::Space, true);
	shell.input.SetButton(Input::Keys::Character('w'), true);
	frame();
	CHECK(ahead(kTruck) == 1.0f);
	CHECK(ahead(kRover) == 0.0f);
	CHECK(console.ErrorsPrinted() == 0);
}


TEST_CASE("Ground: a blow, a drop and rough ground are felt by whoever drives, and level ground is not")
{
	TestShell shell;
	Sample::GroundGame game;
	game.Register(shell);
	game.SceneLoaded(shell);
	Console::Console console;
	game.AddCommands(console, shell);
	Ecs::Scheduler frame;
	for (const char *name : {"camera.rig", "camera.sequence", "scene.update", "audio.update"})
		frame.Register({name, Ecs::TickPhase::Presentation, {}, {}, [](entt::registry &, double) {}});
	game.RegisterFrame(frame, shell);
	App::RegisterShakeTypes();
	Sim::DefinitionRegistry definitions{shell.assets};
	definitions.Load<App::Shake>(App::kShakeDirectory, {App::kShakeVersion});
	App::Rumble rumble{definitions};
	for (const std::string &name : rumble.CueNames())
		shell.cues.Listen(
		    name,
		    [&, name](const Cues::Cue &cue)
		    {
			    if (const auto pad = App::PadOf(game.Feels(cue), shell.input))
				    rumble.Answer(name, cue, *pad);
		    });
	std::array<Input::PadState, 2> pads;

	// The hardest each gamepad shakes in so many seconds.
	const auto run = [&](double seconds)
	{
		std::array<float, 2> most{};
		for (int step = 0; step < static_cast<int>(seconds / kStep); ++step)
		{
			shell.input.SetPad(0, pads[0]);
			shell.input.SetPad(1, pads[1]);
			Frame(game, shell);
			frame.Run(Ecs::TickPhase::Presentation, shell.scene.Registry(), kStep);
			shell.cues.Deliver();
			const App::PadLevels levels = rumble.Update(kStep, 1.0f);
			for (std::size_t pad = 0; pad < most.size(); ++pad)
				most[pad] = std::max(most[pad], levels[pad].low);
		}
		return most;
	};
	const auto put = [&](entt::entity vehicle, const glm::dvec3 &at)
	{
		entt::registry &world = shell.world.Registry();
		world.get<Sim::Transform>(vehicle).position = at;
		world.get<Physics::Velocity>(vehicle) = {};
	};
	const entt::entity rover = Sample::FindRover(shell.world.Registry());
	const double stands = shell.world.Registry().get<Sim::Transform>(rover).position.y;

	// The second player's rover: along the level, to a stop, and then into a post.
	console.Execute("board truck");
	console.Execute("players 2");
	run(1.0);
	bool &joins = pads[0].buttons[Input::Gamepad::A.code];
	joins = true;
	run(kStep * 1.5);
	joins = false;
	pads[1].buttons[Input::Gamepad::A.code] = true;
	run(kStep * 1.5);
	pads[1].buttons[Input::Gamepad::A.code] = false;
	run(1.0);
	float &drives = pads[1].axes[Input::Gamepad::RightTrigger.code];
	drives = 1.0f;
	CHECK(run(2.0) == std::array{0.0f, 0.0f});
	drives = 0.0f;
	CHECK(run(3.0) == std::array{0.0f, 0.0f});
	put(rover, {5.0, stands, -5.0});
	run(1.0);
	drives = 1.0f;
	const std::array<float, 2> blow = run(4.0);
	CHECK(blow[0] == 0.0f);
	CHECK(blow[1] > 0.9f);

	// Over the humps, and dropped from a metre: each less than a blow, and felt.
	put(rover, {26.0, stands, -42.0});
	run(0.5);
	const float humps = run(3.0)[1];
	CHECK(humps > 0.1f);
	CHECK(humps < 0.7f);
	drives = 0.0f;
	put(rover, {0.0, stands + 1.0, -5.0});
	const float drop = run(2.0)[1];
	CHECK(drop > humps);

	// The lander's landing is the first player's; and a player on the keyboard feels nothing.
	console.Execute("lander up");
	run(4.0);
	console.Execute("lander down");
	const std::array<float, 2> landing = run(8.0);
	CHECK(landing[0] == 1.0f);
	CHECK(landing[1] == 0.0f);
	console.Execute("players 2");
	shell.input.SetButton(Input::Keys::Space, true);
	run(kStep * 1.5);
	shell.input.SetButton(Input::Keys::Space, false);
	put(Sample::FindVehicles(shell.world.Registry())[1], {0.0, 4.0, -5.0});
	CHECK(run(2.0) == std::array{0.0f, 0.0f});
	CHECK(console.ErrorsPrinted() == 0);
}


TEST_CASE("Ground: the steer eases to what the keys or the stick ask, and on from a save's")
{
	using Input::Keys::Character;
	TestShell shell;
	Sample::GroundGame game;
	game.Register(shell);
	game.SceneLoaded(shell);
	const entt::entity rover = Sample::FindRover(shell.world.Registry());
	const auto steer = [&]
	{ return shell.world.Registry().get<Physics::FlightControls>(rover).angular.y; };

	// The frames until the steer is what is asked, each moving it by no more than a frame at the faster
	// rate does.
	const auto framesTo = [&](float asked)
	{
		int frames = 0;
		for (; steer() != asked && frames < 120; ++frames)
		{
			const float was = steer();
			Frame(game, shell);
			CHECK(std::abs(steer() - was) <= kStep / Sample::kCentringSeconds + 1e-6);
		}
		return frames;
	};
	Frame(game, shell);
	shell.input.SetButton(Character('a'), true);
	CHECK(framesTo(1.0f) * kStep == doctest::Approx(Sample::kFullLockSeconds).epsilon(0.1));

	// Mid-turn, loaded with the key let go of: on from the save's, not from nothing.
	shell.input.SetButton(Character('a'), false);
	for (int frame = 0; frame < 5; ++frame)
		Frame(game, shell);
	const float turning = steer();
	CHECK(turning > 0.5f);
	CHECK(turning < 1.0f);
	const std::vector<std::byte> saved = shell.world.Save();
	CHECK(framesTo(0.0f) > 5);
	shell.world.Load(saved);
	game.Loaded(shell);
	Frame(game, shell);
	CHECK(steer() == turning);
	CHECK(framesTo(0.0f) * kStep == doctest::Approx(turning * Sample::kCentringSeconds).epsilon(0.2));

	// There, nothing more is sent: a value written into the world stands.
	shell.world.Registry().get<Physics::FlightControls>(rover).angular.y = 0.25f;
	Frame(game, shell);
	CHECK(steer() == 0.25f);
	shell.world.Registry().get<Physics::FlightControls>(rover).angular.y = 0.0f;

	// From one side to the other through centre, and a stick held half over to half.
	shell.input.SetButton(Character('d'), true);
	framesTo(-1.0f);
	shell.input.SetButton(Character('d'), false);
	shell.input.SetButton(Character('a'), true);
	CHECK(
	    framesTo(1.0f) * kStep ==
	    doctest::Approx(Sample::kCentringSeconds + Sample::kFullLockSeconds).epsilon(0.1));
	shell.input.SetButton(Character('a'), false);
	shell.input.SetAxis(Input::Gamepad::LeftX, 0.55f);
	for (int frame = 0; frame < 60; ++frame)
		Frame(game, shell);
	CHECK(steer() == doctest::Approx(-0.5));
}


TEST_CASE("Ground: the game loads its own saves, and refuses another game's")
{
	TestShell shell;
	Sample::GroundGame game;
	Sim::SaveGame own;
	game.WriteSave(own, shell);
	CHECK_NOTHROW(game.ReadSave(own, shell));
	Sim::SaveGame another;
	another.info.details.push_back({"galaxy", "galaxy"});
	CHECK_THROWS_WITH_AS(
	    game.ReadSave(another, shell), "the save is not the ground sample's", std::runtime_error);
}


TEST_CASE("Ground: the settings screen switches the game UI's palette live, and shows the one it is in")
{
	Vfs::FileSystem files;
	files.AddMount({"assets", JETTISON_ASSET_SOURCE_DIR, false});
	files.AddMount({"base", JETTISON_GROUND_CONTENT, false});
	Ui::UiSystem ui{files, 640, 480};
	ui.LoadFont("fonts/Roboto-Medium.ttf");
	ui.SetLanguage("en");
	TestShell shell;
	Sample::GroundGame game;
	game.OpenUi(ui, shell);
	const Ui::DocumentHandle document = ui.LoadDocument("ui/settings.rml");
	ui.Show(document);

	// A frame of the shell's: the theme it is in set from its palette, as its DrawUI sets it, then laid
	// out. A button's ground, Subtle, then says which palette the screen is drawn in, and Primary,
	// which the chosen button takes, that it shows one chosen.
	double time = 0.0;
	const auto drawnIn = [&](const std::array<std::uint8_t, 4> &colour)
	{
		ui.SetTheme(shell.Palette());
		ui.Update(time += 0.1);
		return std::ranges::any_of(
		    ui.Overlay().Vertices(),
		    [&colour](const Render::OverlayVertex &vertex) { return vertex.color == colour; });
	};
	const std::array<std::uint8_t, 4> mochaSubtle{0x45, 0x47, 0x5a, 0xff};
	const std::array<std::uint8_t, 4> mochaPrimary{0x89, 0xb4, 0xfa, 0xff};
	const std::array<std::uint8_t, 4> latteSubtle{0xbc, 0xc0, 0xcc, 0xff};
	const std::array<std::uint8_t, 4> lattePrimary{0x1e, 0x66, 0xf5, 0xff};
	CHECK(drawnIn(mochaSubtle));
	CHECK(drawnIn(mochaPrimary));

	CHECK(ui.Click(document, "latte"));
	CHECK(shell.palette == "latte");
	CHECK(drawnIn(latteSubtle));
	CHECK(drawnIn(lattePrimary));
	CHECK_FALSE(drawnIn(mochaSubtle));

	// And back, the next frame.
	CHECK(ui.Click(document, "mocha"));
	CHECK(shell.palette == "mocha");
	CHECK(drawnIn(mochaSubtle));
	CHECK_FALSE(drawnIn(latteSubtle));
	CHECK(ui.Problems() == 0);
}


TEST_CASE(
    "Ground: the settings screen sets the display, says what waits for a restart and what cannot be")
{
	Vfs::FileSystem files;
	files.AddMount({"assets", JETTISON_ASSET_SOURCE_DIR, false});
	files.AddMount({"base", JETTISON_GROUND_CONTENT, false});
	Ui::UiSystem ui{files, 1920, 1080};
	ui.LoadFont("fonts/Roboto-Medium.ttf");
	ui.SetLanguage("en");
	TestShell shell;
	Sample::GroundGame game;
	game.OpenUi(ui, shell);
	const Ui::DocumentHandle document = ui.LoadDocument("ui/settings.rml");
	ui.Show(document);
	double time = 0.0;
	const auto note = [&](std::string_view key)
	{
		game.UpdateUi(shell);
		ui.Update(time += 0.1);
		return ui.ElementText(document, std::string{key} + "-note");
	};
	CHECK(
	    note("render.rayTracing") == "Changes at the next start. On: this graphics card cannot do it");
	CHECK(note("render.meshlets") == "Changes at the next start");
	CHECK(note("render.frameLimit").empty());
	CHECK(ui.ElementText(document, "render.frameLimit-60") == "60 fps");

	CHECK(ui.Click(document, "render.frameLimit-60"));
	CHECK(ui.Click(document, "render.meshlets-false"));
	CHECK(ui.Click(document, "render.rayTracing-true"));
	CHECK(shell.display[0].current == "60");
	CHECK(shell.display[1].value == "false");
	CHECK(shell.display[1].current == "true");
	CHECK(shell.display[2].value == "false");
	CHECK(note("render.meshlets") == "Now On: it takes a restart");

	// In another language from the next frame.
	ui.SetLanguage("de");
	CHECK(note("render.meshlets") == "Jetzt Ein: es braucht einen Neustart");
	CHECK(ui.ElementText(document, "render.frameLimit-60") == "60 Bilder/s");
	CHECK(ui.Problems() == 0);
}


TEST_CASE(
    "Ground: the walker stands, runs, jumps, falls and lands by its file, never falling off a step")
{
	TestShell shell;
	Sample::GroundGame game;
	game.Register(shell);
	game.SceneLoaded(shell);
	const Scene::SceneUpdateSystem update{&shell.resources};
	entt::registry &scene = shell.scene.Registry();
	const entt::entity model = scene.view<const Animation::AnimationControlComponent>().front();
	for (int load = 0; load < 3; ++load)
	{
		update.Update(scene, 0.0f);
		shell.worker.WaitIdle();
		shell.resources.Update();
	}
	const Test::LogCapture log;
	std::vector<std::string> states;
	std::map<std::string, int> frames;
	while (shell.snapshot.time < 9.5)
	{
		Frame(game, shell);
		game.AnimateWalker(scene, shell);
		update.Update(scene, static_cast<float>(kStep));
		const std::string &state =
		    scene.get<Animation::AnimationControlComponent>(model).layers[0].state;
		if (states.empty() || states.back() != state)
			states.push_back(state);
		++frames[state];
		if (shell.snapshot.time < 5.0)
			CHECK(state == "ground");
	}
	CHECK(
	    states ==
	    std::vector<std::string>{
	        "ground", "jump", "fall", "land", "ground", "jump", "fall", "land", "ground", ""});

	// Each jump is a third of a second up and as long down; the landing run through is left at once,
	// and the one stood up from plays its clip out.
	CHECK(frames["jump"] > 30);
	CHECK(frames["fall"] > 30);
	CHECK(frames["land"] > 25);
	CHECK(frames["land"] < 35);
	CHECK(!log.Contains("Control file"));
}


TEST_CASE("Ground: the walker stands, walks, runs and sits, from its speed and its tag")
{
	TestShell shell;
	Sample::GroundGame game;
	game.Register(shell);
	game.SceneLoaded(shell);
	Jobs::WorkerPool pool{4};
	const Scene::SceneUpdateSystem update{&shell.resources, &pool};
	entt::registry &scene = shell.scene.Registry();
	const auto models = scene.view<const Animation::AnimationControlComponent>();
	REQUIRE(models.size() == 1);
	const entt::entity model = models.front();
	CHECK(scene.all_of<Scene::BuiltComponent>(model));
	for (int load = 0; load < 3; ++load)
	{
		update.Update(scene, 0.0f);
		shell.worker.WaitIdle();
		shell.resources.Update();
	}

	// The blend space as the game plays it, to say which clip leads at the walker's speed.
	const std::string text =
	    Core::ReadTextFile(std::string{JETTISON_GROUND_COOKED} + "/animations/walker.blendspace.yaml");
	const Animation::BlendSpace space = Animation::ReadBlendSpace(text, "walker.blendspace.yaml");
	const auto velocity = [&] { return scene.get<Animation::LocomotionComponent>(model).velocity; };
	const auto leading = [&]
	{
		std::vector<float> weights;
		Animation::BlendWeights(space, Animation::BlendPoint(space, velocity()), weights);
		return space
		    .samples[static_cast<std::size_t>(std::ranges::max_element(weights) - weights.begin())]
		    .clip;
	};
	const auto &player = [&]() -> const Animation::AnimationPlayerComponent &
	{ return scene.get<Animation::AnimationControlComponent>(model).layers[0].layer.player; };
	const auto until = [&](double seconds)
	{
		while (shell.snapshot.time < seconds)
		{
			Frame(game, shell);
			game.AnimateWalker(scene, shell);
			update.Update(scene, static_cast<float>(kStep));
		}
	};

	// Standing, its idle leads the blend; walking and running, forward on the model's +Z at the
	// walk's and the run's speeds, theirs; stopped and sat, the Sit clip in the blend's place.
	until(0.5);
	CHECK(player().blendSpace == "animations/walker.blendspace.yaml");
	CHECK(leading() == "Idle");
	until(3.0);
	CHECK(leading() == "Walk");
	CHECK(velocity().z == doctest::Approx(1.2).epsilon(0.02));
	const float walking = player().phase;
	until(3.2);
	CHECK(player().phase != walking);
	until(6.0);
	CHECK(leading() == "Run");
	CHECK(velocity().z == doctest::Approx(3.5).epsilon(0.02));
	until(9.5);
	CHECK(player().clipName == "Sit");
	CHECK(player().blendSpace.empty());
	CHECK(Cues::HasTag(scene.get<Cues::TagsComponent>(model), Core::StringId{"body.seated"}));
	CHECK(glm::length(velocity()) < 0.01f);

	// It went away from the rover, along the world's +Z, the stroll's 14 m.
	const entt::entity walker = Sample::FindWalker(shell.world.Registry());
	CHECK(shell.world.Registry().get<Sim::Transform>(walker).position.z > 25.0);
}


namespace
{
// The height of what the walker crosses at a place along its way, by its boxes (Ground.cpp).
double SurfaceAt(double z)
{
	if (z >= 15.0 && z < 15.35)
		return 0.12;
	if (z >= 15.35 && z < 15.7)
		return 0.24;
	if (z >= 15.7 && z < 16.7)
		return 0.36;
	if (z >= 16.7 && z < 18.2)
		return 0.36 * (18.2 - z) / 1.5;
	return 0.0;
}


std::size_t NodeOf(const Animation::Rig &rig, std::string_view name)
{
	const auto found = std::ranges::find(rig.nodeNames, name);
	REQUIRE(found != rig.nodeNames.end());
	return static_cast<std::size_t>(found - rig.nodeNames.begin());
}


glm::dmat4 PlaceOf(std::span<const Animation::RigNode> nodes, std::size_t node)
{
	glm::dmat4 place{1.0};
	for (int at = static_cast<int>(node); at >= 0; at = nodes[static_cast<std::size_t>(at)].parent)
	{
		const Animation::RigNode &own = nodes[static_cast<std::size_t>(at)];
		place = glm::translate(glm::dmat4{1.0}, glm::dvec3{own.translation}) *
		        glm::mat4_cast(glm::dquat{own.rotation}) *
		        glm::scale(glm::dmat4{1.0}, glm::dvec3{own.scale}) * place;
	}
	return place;
}
} // namespace


TEST_CASE("Ground: the walker's feet land on the steps, the landing and the ramp, and never in them")
{
	TestShell shell;
	Sample::GroundGame game;
	game.Register(shell);
	game.SceneLoaded(shell);
	const Scene::SceneUpdateSystem update{&shell.resources};
	entt::registry &scene = shell.scene.Registry();
	const entt::entity model = scene.view<const Animation::AnimationControlComponent>().front();
	for (int load = 0; load < 3; ++load)
	{
		update.Update(scene, 0.0f);
		shell.worker.WaitIdle();
		shell.resources.Update();
	}
	const Animation::Rig &rig = *shell.resources.TryGet(scene.get<Scene::RigComponent>(model).rig);

	// Each frame of the walk, from before the steps until it runs, by each foot's sole, 9 cm wide and
	// 25 cm long: the most any of it is in what is under it, and, while the clip has the foot down, how
	// far its nearest part is above that.
	double deepest = 0.0;
	double highest = 0.0;
	double sum = 0.0;
	int planted = 0;
	int raised = 0;
	while (shell.snapshot.time < 4.0)
	{
		Frame(game, shell);
		game.AnimateWalker(scene, shell);
		update.Update(scene, static_cast<float>(kStep));
		if (shell.snapshot.time < 1.0)
			continue;
		const glm::dmat4 world = scene.get<Scene::WorldTransformComponent>(model).matrix;
		const auto &posed = scene.get<Animation::SkeletonComponent>(model).pose.nodes;
		const auto &clip =
		    scene.get<Animation::AnimationControlComponent>(model).layers[0].layer.player.pose.nodes;
		for (const std::string_view foot : {"foot.L", "foot.R"})
		{
			const std::size_t node = NodeOf(rig, foot);
			const glm::dmat4 rest = PlaceOf(rig.nodes, node);
			const glm::dmat4 fromRest = world * PlaceOf(posed, node) * glm::inverse(rest);
			double nearest = 1.0;
			double surface = 0.0;
			for (const double side : {-0.045, 0.045})
				for (int part = 0; part <= 25; ++part)
				{
					const glm::dvec3 sole = glm::dvec3{
					    fromRest *
					    glm::dvec4{rest[3].x + side, 0.0, rest[3].z - 0.075 + 0.01 * part, 1.0}};
					const double gap = sole.y - SurfaceAt(sole.z);
					deepest = std::min(deepest, gap);
					nearest = std::min(nearest, gap);
					surface = std::max(surface, SurfaceAt(sole.z));
				}
			if (PlaceOf(clip, node)[3].y > rest[3].y + 1.0e-3)
				continue;
			highest = std::max(highest, nearest);
			sum += nearest;
			++planted;
			raised += surface > 0.01 ? 1 : 0;
		}
	}
	MESSAGE(
	    "deepest ", deepest, " m, highest planted ", highest, " m, mean ", sum / planted, " m over ",
	    planted, " planted, ", raised, " of them raised");
	CHECK(deepest > -2.0e-3);

	// No more than the most the ground rises within a cell, a step's 12 cm.
	CHECK(highest < 0.12 + 1.0e-3);
	CHECK(sum / planted < 0.03);
	CHECK(raised > 60);
}


TEST_CASE(
    "Ground: the lander flies, draws in its gear, lands on it and opens its hatch, by the console")
{
	TestShell shell;
	Sample::GroundGame game;
	game.Register(shell);
	game.SceneLoaded(shell);
	Console::Console console;
	game.AddCommands(console, shell);
	const entt::entity lander = Sample::FindLander(shell.world.Registry());
	REQUIRE(lander != entt::null);
	const auto run = [&](double seconds)
	{
		for (int frame = 0; frame < static_cast<int>(seconds / kStep); ++frame)
			Frame(game, shell);
	};
	const auto height = [&] { return shell.world.Registry().get<Sim::Transform>(lander).position.y; };
	const auto state = [&](std::string_view part)
	{
		return Physics::StateOf(
		    *Physics::FindPart(shell.world.Registry().get<Physics::Parts>(lander), part));
	};

	// It opens standing on its gear, on its pad.
	run(1.0);
	CHECK(height() == doctest::Approx(Sample::kLanderStands).epsilon(0.02));
	CHECK(state(Sample::kGear) == Physics::PartState::Out);
	CHECK(state(Sample::kHatch) == Physics::PartState::Stowed);

	console.Execute("lander up");
	run(4.0);
	const double hover = height();
	CHECK(hover == doctest::Approx(Sample::kLanderHovers).epsilon(0.02));
	console.Execute("part gear 0");
	run(3.1);
	CHECK(state(Sample::kGear) == Physics::PartState::Stowed);
	CHECK(height() == doctest::Approx(hover).epsilon(0.01));
	console.Execute("part gear 1");
	run(1.5);
	CHECK(state(Sample::kGear) == Physics::PartState::Moving);
	run(1.6);
	CHECK(state(Sample::kGear) == Physics::PartState::Out);
	console.Execute("lander down");
	run(5.0);
	CHECK(height() == doctest::Approx(Sample::kLanderStands).epsilon(0.02));
	console.Execute("part hatch 1");
	run(1.6);
	CHECK(state(Sample::kHatch) == Physics::PartState::Out);
	CHECK(console.ErrorsPrinted() == 0);
	console.Execute("part hatch wide");
	console.Execute("lander sideways");
	CHECK(console.ErrorsPrinted() == 2);
}


TEST_CASE("Ground: the lander's model shows its parts where they are, its legs where it stands on them")
{
	TestShell shell;
	Sample::GroundGame game;
	game.Register(shell);
	game.SceneLoaded(shell);
	const Scene::SceneUpdateSystem update{&shell.resources};
	entt::registry &scene = shell.scene.Registry();
	entt::registry &world = shell.world.Registry();
	const entt::entity lander = Sample::FindLander(world);
	entt::entity model = entt::null;
	for (const auto [proxy, component] : scene.view<const Scene::SimProxyComponent>().each())
		if (component.simEntity == lander)
			model = proxy;
	REQUIRE(model != entt::null);
	for (int load = 0; load < 3; ++load)
	{
		update.Update(scene, 0.0f);
		shell.worker.WaitIdle();
		shell.resources.Update();
	}
	const Animation::Rig &rig = *shell.resources.TryGet(scene.get<Scene::RigComponent>(model).rig);
	const auto &definition = *shell.session->Definitions().Find<Physics::PartsDefinition>("lander");
	for (const Physics::PartDefinition &part : definition.parts)
	{
		const Animation::Clip *clip = Animation::FindClip(rig.clips, part.name);
		REQUIRE(clip != nullptr);
		CHECK(clip->duration == doctest::Approx(part.seconds));
	}

	// The nodes as they are drawn with the gear and the hatch at the places given, half way between two
	// snapshots.
	Physics::Parts &parts = world.get<Physics::Parts>(lander);
	const auto drawn = [&](entt::entity on, double gear, double hatch)
	{
		parts.parts = {{"gear", gear - 0.1, 1.0}, {"hatch", hatch, hatch}};
		const Sim::Snapshot previous = Sim::Capture(shell.world);
		parts.parts[0].position = gear + 0.1;
		App::PoseParts(scene, on, shell.resources, previous, Sim::Capture(shell.world), 0.5, lander);
		update.Update(scene, static_cast<float>(kStep));
		return scene.get<Animation::SkeletonComponent>(on).pose.nodes;
	};
	const auto pad = [&](const std::vector<Animation::RigNode> &nodes)
	{ return glm::dvec3{PlaceOf(nodes, NodeOf(rig, "pad-front-starboard"))[3]}; };
	const auto shut = drawn(model, 0.0, 0.0);
	const auto out = drawn(model, 1.0, 1.0);
	const auto half = drawn(model, 0.5, 0.0);

	// The ankle folds along the hull and stands under it, within the box that carries the weight there,
	// its pad's thickness over the sole; the hatch keeps still while the gear moves.
	const Physics::ShapeDefinition &leg = definition.parts[0].shapes[0];
	CHECK(pad(shut).y == doctest::Approx(-0.45).epsilon(0.001));
	CHECK(pad(out).x == doctest::Approx(leg.offset.x).epsilon(0.001));
	CHECK(pad(out).z == doctest::Approx(leg.offset.z).epsilon(0.001));
	CHECK(pad(out).y - 0.08 == doctest::Approx(leg.offset.y - leg.halfExtents.y).epsilon(0.001));
	CHECK(pad(half).y < pad(shut).y - 0.2);
	CHECK(pad(half).y > pad(out).y + 0.05);
	const std::size_t hatch = NodeOf(rig, "hatch");
	CHECK(half[hatch].rotation == shut[hatch].rotation);
	CHECK(
	    glm::degrees(glm::angle(out[hatch].rotation * glm::inverse(shut[hatch].rotation))) ==
	    doctest::Approx(110.0).epsilon(0.001));

	// A model without the parts' clips stays at rest.
	const entt::entity person = scene.create();
	scene.emplace<Scene::TransformComponent>(person);
	Scene::MeshComponent mesh;
	mesh.model = "models/person.glb";
	scene.emplace<Scene::RigComponent>(person, shell.resources.Load<Animation::Rig>(mesh.model));
	scene.emplace<Scene::MeshComponent>(person, std::move(mesh));
	const auto still = drawn(person, 0.5, 0.5);
	const Animation::Rig &other = *shell.resources.TryGet(scene.get<Scene::RigComponent>(person).rig);
	REQUIRE(still.size() == other.nodes.size());
	for (std::size_t node = 0; node < still.size(); ++node)
		CHECK(still[node].rotation == other.nodes[node].rotation);
}


namespace
{
// The network between a client and its server, in steps: 10 is 167 ms, about the 160 ms each way of a
// player across the world from their server.
constexpr std::uint64_t kDelaySteps = 10;

// The client's controls for a step of its world, stamped with it.
struct Input
{
	std::uint64_t step{0};
	Physics::FlightControls controls;
};

// The server's rover as a snapshot gives it, at the step its world's clock read.
struct Truth
{
	std::uint64_t step{0};
	Sim::Transform transform;
	Physics::Velocity velocity;
};

// How far ahead of its server the client steps: the inputs' delay and jitter, so the server has each
// by the step it is stamped for unless it is lost.
constexpr std::uint64_t kLead = 12;

// The steps between snapshots, as the net module's default interval of 100 ms.
constexpr std::uint64_t kSnapshotSteps = 6;

struct Flight
{
	std::uint64_t serverSteps{0};
	int replays{0};
	int snaps{0};

	// The client's rover against the server's at the same step, as the client first drew it, once its
	// predictions began from a correction rather than a snap: the most apart while it drove, after the
	// server's shove, and at the end, once the shove has settled.
	double worstDriving{0.0};
	double worstShoved{0.0};
	double worstSettled{0.0};
};


// The rover flown on a client's world predicted against a server's world over a line of the loss and
// jitter given each way, for kTicks steps of the server's: the client joins a second in, drives ahead,
// turns and lets go, and the server shoves its rover sideways, which the client cannot predict.
Flight Fly(double loss, int jitter)
{
	constexpr std::uint64_t kTicks = 660;
	constexpr std::uint64_t kShove = 420;
	constexpr std::uint64_t kSettle = 120;
	const auto session = StartGround();
	Sim::SimWorld &server = session->World();
	const entt::entity rover = Sample::FindRover(server.Registry());
	const auto clientSession = StartGround();
	Sim::SimWorld &client = clientSession->World();
	REQUIRE(Sample::FindRover(client.Registry()) == rover);
	Sim::Predictor predictor{client};
	Net::DelayLine<Input> up{Net::Channel::Unreliable, Math::Random{1}, kDelaySteps, jitter, loss};
	Net::DelayLine<Truth> down{Net::Channel::Unreliable, Math::Random{2}, kDelaySteps, jitter, loss};
	std::map<std::uint64_t, Physics::FlightControls> waiting;
	std::map<std::uint64_t, glm::dvec3> serverAt;
	std::map<std::uint64_t, glm::dvec3> clientAt;
	std::optional<std::uint64_t> shoved;
	std::uint64_t snapped = 0;
	std::optional<std::uint64_t> joined;
	Flight flight;
	const auto at = [&](const Sim::SimWorld &world)
	{ return world.Registry().get<Sim::Transform>(rover); };
	for (std::uint64_t tick = 0; tick < kTicks; ++tick)
	{
		// The server applies what has come for its step, the newest of any late, and waits for nothing.
		for (Input &input : up.Receive(static_cast<std::int64_t>(tick)))
			waiting.insert_or_assign(input.step, input.controls);
		const std::uint64_t step = server.Clock().Step();
		if (const auto due = waiting.upper_bound(step); due != waiting.begin())
		{
			server.Commands().Push(Physics::SetFlightControls{kPlayer, rover, std::prev(due)->second});
			waiting.erase(waiting.begin(), due);
		}
		if (tick == kShove)
		{
			server.Registry().get<Physics::Velocity>(rover).linear.x += 6.0f;
			shoved = step;
		}
		serverAt[step] = at(server).position;
		server.Step();
		if (server.Clock().Step() % kSnapshotSteps == 0)
			down.Send(
			    static_cast<std::int64_t>(tick),
			    {server.Clock().Step(), at(server), server.Registry().get<Physics::Velocity>(rover)});

		// The client takes what the server says of its rover, at the step it says it of. It joins at
		// the first: as far ahead of it as the snapshot's nominal delay and its lead.
		for (const Truth &truth : down.Receive(static_cast<std::int64_t>(tick)))
		{
			if (!joined)
			{
				client.StartAt(truth.step + kDelaySteps + kLead);
				joined = tick;
			}
			const std::size_t replayed = predictor.Correct(
			    truth.step,
			    [&](Sim::SimWorld &world)
			    {
				    world.Registry().get<Sim::Transform>(rover) = truth.transform;
				    world.Registry().get<Physics::Velocity>(rover) = truth.velocity;
			    });
			++(replayed == 0 ? flight.snaps : flight.replays);
			if (replayed == 0)
				snapped = client.Clock().Step();
		}
		if (!joined)
			continue;

		const std::uint64_t flown = tick - *joined;
		Physics::FlightControls controls;
		if (flown < 210)
			controls.linear.z = -1.0f;
		if (flown >= 120 && flown < 210)
			controls.angular.y = 1.0f;
		const std::uint64_t predicted = client.Clock().Step();
		client.Commands().Push(Physics::SetFlightControls{kPlayer, rover, controls});
		up.Send(static_cast<std::int64_t>(tick), {predicted, controls});
		clientAt[predicted] = at(client).position;
		predictor.Step();
	}
	flight.serverSteps = server.Clock().Step();
	for (const auto &[step, position] : clientAt)
		if (const auto truth = serverAt.find(step);
		    step >= snapped + Sim::Predictor::kWindow && truth != serverAt.end())
		{
			double &worst = step < *shoved             ? flight.worstDriving
			                : step < *shoved + kSettle ? flight.worstShoved
			                                           : flight.worstSettled;
			worst = std::max(worst, glm::length(position - truth->second));
		}
	return flight;
}
} // namespace


TEST_CASE("Ground: a client's rover predicted against its server's over a slow line converges to it")
{
	// Inputs and snapshots alike 150 to 183 ms each way, one in twenty lost.
	const Flight flight = Fly(0.05, 1);
	MESSAGE(
	    "replays ", flight.replays, ", snaps ", flight.snaps, ", worst while driving ",
	    flight.worstDriving, " m, shoved ", flight.worstShoved, " m, settled ", flight.worstSettled,
	    " m");

	// The server stepped every tick, never waiting on the client's inputs.
	CHECK(flight.serverSteps == 660);

	// The client joined with a snap, snapped until it had kept steps to go back to, and went back for
	// every snapshot after.
	CHECK(flight.snaps >= 1);
	CHECK(flight.snaps <= 5);
	CHECK(flight.replays > 90);

	// Pulled back to the server's shove, which it could not predict, and then to the server's rover.
	CHECK(flight.worstDriving < 0.01);
	CHECK(flight.worstShoved > 1.0);
	CHECK(flight.worstSettled < 1e-4);
}


TEST_CASE("Ground: a client's world steps as its server's does, given the same inputs in time")
{
	// No loss and no jitter: every input arrives for its step, and the rover carries on from a load to
	// the same bits, so nothing is left apart.
	const Flight flight = Fly(0.0, 0);
	MESSAGE(
	    "replays ", flight.replays, ", snaps ", flight.snaps, ", worst while driving ",
	    flight.worstDriving, " m, shoved ", flight.worstShoved, " m, settled ", flight.worstSettled,
	    " m");
	CHECK(flight.worstDriving == 0.0);
	CHECK(flight.worstSettled == 0.0);
}


// What prediction costs a step and a correction, on the ground with as many crates as given at rest
// on it beside the rover, which drives. Skipped in the gate; run it from a Release tree with
//
//   build/clang-release/source/samples/ground/jettison_sample_ground_tests --no-skip -tc='Ground
//   benchmark*'
TEST_CASE("Ground benchmark: a save each step, and a correction across the window" * doctest::skip())
{
	using Clock = std::chrono::steady_clock;
	const auto milliseconds = [](Clock::duration duration)
	{ return std::chrono::duration<double, std::milli>(duration).count(); };
	std::printf(
	    "%8s %10s %10s %10s %10s %14s\n", "crates", "step ms", "save ms", "save KiB", "load ms",
	    "correct ms");
	for (const int crates : {0, 100, 1'000, 4'000})
	{
		Fixture fixture;
		entt::registry &registry = fixture.world.Registry();
		const int side = static_cast<int>(std::ceil(std::sqrt(crates)));
		for (int crate = 0; crate < crates; ++crate)
		{
			const entt::entity made = registry.create();
			const int row = crate / side;
			const double x = -190.0 + 380.0 * (crate % side) / side;
			const double z = 10.0 + 180.0 * row / side;
			registry.emplace<Sim::Transform>(made, Sim::Transform{{x, 0.4, z}});
			registry.emplace<Sim::InFrame>(made, Sample::GroundFrame());
			registry.emplace<Physics::Body>(
			    made, Physics::Body{Physics::BodyKind::Dynamic, "rover", 800.0f});
			registry.emplace<Physics::Velocity>(made);
		}
		Physics::FlightControls ahead;
		ahead.linear.z = -1.0f;
		fixture.Drive(ahead, 60);

		constexpr int kSteps = 120;
		const auto stepping = Clock::now();
		for (int step = 0; step < kSteps; ++step)
			fixture.world.Step();
		const double stepMs = milliseconds(Clock::now() - stepping) / kSteps;
		std::vector<std::byte> save;
		const auto saving = Clock::now();
		for (int step = 0; step < kSteps; ++step)
			save = fixture.world.Save();
		const double saveMs = milliseconds(Clock::now() - saving) / kSteps;
		const auto loading = Clock::now();
		fixture.world.Load(save);
		const double loadMs = milliseconds(Clock::now() - loading);

		Sim::Predictor predictor{fixture.world};
		for (std::size_t step = 0; step < Sim::Predictor::kWindow; ++step)
			predictor.Step();
		const auto correcting = Clock::now();
		const std::size_t replayed = predictor.Correct(
		    fixture.world.Clock().Step() - Sim::Predictor::kWindow, [](Sim::SimWorld &) {});
		const double correctMs = milliseconds(Clock::now() - correcting);
		REQUIRE(replayed == Sim::Predictor::kWindow);
		std::printf(
		    "%8d %10.3f %10.3f %10.1f %10.3f %14.2f\n", crates, stepMs, saveMs,
		    static_cast<double>(save.size()) / 1024.0, loadMs, correctMs);
	}
}


namespace
{
// The mixer's frames in a frame of the shell's.
constexpr std::size_t kMixedAFrame = Audio::kMixRate / 60;

// Where the rover passes the one who hears it: a man's height up, 6 m from its way and 60 m along it.
constexpr glm::dvec3 kRoadside{6.0, 1.5, -60.0};

struct PassBy
{
	// Interleaved stereo, a frame of the shell's after another, and how fast the rover went in each.
	std::vector<float> heard;
	std::vector<double> speeds;
	std::uint64_t asked{0};


	// The left channel over the half second about the time.
	std::vector<float> About(double seconds) const
	{
		std::vector<float> left;
		const auto first = static_cast<std::size_t>((seconds - 0.25) * Audio::kMixRate);
		for (std::size_t frame = first; frame < first + Audio::kMixRate / 2; ++frame)
			left.push_back(heard.at(frame * Audio::kMixChannels));
		return left;
	}


	// Written as a WAV for someone to listen to, where the environment names a directory for it.
	void Write(const char *name) const
	{
		const char *directory = std::getenv("JETTISON_PASS_BY_DIR"); // NOLINT(concurrency-mt-unsafe)
		if (directory == nullptr)
			return;
		std::vector<std::byte> wav;
		const auto text = [&](std::string_view tag)
		{
			for (const char letter : tag)
				wav.push_back(static_cast<std::byte>(letter));
		};
		const std::size_t bytes = heard.size() * 2;
		text("RIFF");
		Core::AppendLittleEndian(wav, 36 + bytes, 4);
		text("WAVEfmt ");
		Core::AppendLittleEndian(wav, 16, 4);
		Core::AppendLittleEndian(wav, 1, 2);
		Core::AppendLittleEndian(wav, Audio::kMixChannels, 2);
		Core::AppendLittleEndian(wav, Audio::kMixRate, 4);
		Core::AppendLittleEndian(wav, std::size_t{Audio::kMixRate} * Audio::kMixChannels * 2, 4);
		Core::AppendLittleEndian(wav, std::size_t{Audio::kMixChannels} * 2, 2);
		Core::AppendLittleEndian(wav, 16, 2);
		text("data");
		Core::AppendLittleEndian(wav, bytes, 4);
		for (const float sample : heard)
			Core::AppendLittleEndian(
			    wav,
			    static_cast<std::uint16_t>(
			        static_cast<std::int16_t>(std::lround(std::clamp(sample, -1.0f, 1.0f) * 32767.0f))),
			    2);
		Core::WriteFileDurably(std::filesystem::path{directory} / name, wav);
	}
};


// The rover driven past from a standing start by W held, heard as the shell hears it, by one who stands
// at the roadside looking across it, with a wall between them and the road where it passes, or none.
PassBy HearRoverPass(bool wall)
{
	using Jettison::Input::Keys::Character;
	TestShell shell;
	shell.world.ShowInSnapshots<Physics::Body>();
	auto &physics = dynamic_cast<Physics::PhysicsWorld &>(
	    *shell.world.FindService(Physics::PhysicsWorld::kServiceName));
	if (wall)
	{
		Physics::ShapeDefinition box;
		box.halfExtents = {0.25f, 3.0f, 8.0f};
		physics.DefineShape("wall", box);
		entt::registry &world = shell.world.Registry();
		const entt::entity entity = world.create();
		world.emplace<Sim::Transform>(entity, Sim::Transform{{3.0, 3.0, kRoadside.z}});
		world.emplace<Sim::InFrame>(entity, Sample::GroundFrame());
		world.emplace<Physics::Body>(entity, Physics::Body{Physics::BodyKind::Static, "wall"});
	}
	shell.Resync();
	Sample::GroundGame game;
	game.Register(shell);
	game.SceneLoaded(shell);

	Audio::RegisterTypes();
	Sim::DefinitionRegistry definitions{shell.assets};
	definitions.Load<Audio::DrivenSound>(
	    Audio::kDrivenSoundDirectory, Serialise::FormatVersion{Audio::kDrivenSoundVersion});
	Audio::DrivenSounds engines{definitions};
	Audio::AudioSystem audio{shell.assets, {.output = Audio::Output::None}};
	const Physics::SnapshotPicker picker{physics};
	audio.SetObstruction(
	    [&](const glm::dvec3 &listener, const glm::dvec3 &sound, entt::entity emitter)
	    {
		    return App::Obstruction{picker, shell.snapshot,        shell.snapshot,
		                            1.0,    Sample::GroundFrame(), entt::null}(
		        listener, sound, emitter);
	    });
	const glm::dquat across = glm::angleAxis(glm::half_pi<double>(), glm::dvec3{0.0, 1.0, 0.0});

	PassBy pass;
	entt::registry &scene = shell.scene.Registry();
	Scene::SceneUpdateSystem update{&shell.resources};
	std::vector<float> mixed(kMixedAFrame * Audio::kMixChannels);
	shell.input.SetButton(Character('w'), true);
	for (int frame = 0; frame < 600; ++frame)
	{
		Frame(game, shell);
		update.Update(scene, static_cast<float>(kStep));
		game.DriveEngine(scene);
		audio.SetListener(kRoadside, across, glm::dvec3{0.0});
		engines.Update(scene, audio, kStep);
		audio.Update();
		REQUIRE(audio.Mix(mixed) == kMixedAFrame);
		pass.heard.insert(pass.heard.end(), mixed.begin(), mixed.end());
		const entt::entity rover = Sample::FindRover(shell.world.Registry());
		pass.speeds.push_back(
		    glm::length(glm::dvec3{shell.world.Registry().get<Physics::Velocity>(rover).linear}));
	}
	CHECK(audio.Problems() == 0);
	pass.asked = audio.Counters().obstructionsAsked;
	return pass;
}


// How strongly a frequency sounds, as the amplitude of a sine.
double Level(std::span<const float> samples, double frequency)
{
	double real = 0.0;
	double imaginary = 0.0;
	for (std::size_t index = 0; index < samples.size(); ++index)
	{
		const double phase =
		    2.0 * std::numbers::pi * frequency * static_cast<double>(index) / Audio::kMixRate;
		real += static_cast<double>(samples[index]) * std::cos(phase);
		imaginary += static_cast<double>(samples[index]) * std::sin(phase);
	}
	return 2.0 * std::hypot(real, imaginary) / static_cast<double>(samples.size());
}


// The strongest frequency from one to another.
double Loudest(std::span<const float> samples, double from, double to)
{
	double loudest = from;
	double most = 0.0;
	for (double frequency = from; frequency <= to; frequency += 0.25)
		if (const double level = Level(samples, frequency); level > most)
		{
			most = level;
			loudest = frequency;
		}
	return loudest;
}
} // namespace


TEST_CASE("Ground: the rover's engine is heard to pass, falling in pitch, and dull from behind a wall")
{
	const PassBy open = HearRoverPass(false);
	const PassBy behind = HearRoverPass(true);
	open.Write("rover-pass-by.wav");
	behind.Write("rover-behind-wall.wav");

	// It goes by at its top speed.
	const auto frameAt = [](double seconds) { return static_cast<std::size_t>(seconds * 60.0); };
	const double speed = open.speeds.at(frameAt(4.0));
	CHECK(speed > 0.9 * Sample::kRoverTopSpeed);
	CHECK(open.speeds.at(frameAt(8.5)) == doctest::Approx(speed).epsilon(0.02));

	// The drive's lowest note, 110 Hz raised by the drive: above what the engine makes as it comes, and
	// below it as it goes, by Doppler's share of the speed.
	const double made = 110.0 * std::lerp(0.7, 1.4, speed / Sample::kRoverTopSpeed);
	const double coming = Loudest(open.About(4.0), made * 0.9, made * 1.1);
	const double going = Loudest(open.About(8.5), made * 0.9, made * 1.1);
	constexpr double kSound = 343.0;
	CHECK(coming == doctest::Approx(made * kSound / (kSound - speed)).epsilon(0.006));
	CHECK(going == doctest::Approx(made * kSound / (kSound + speed)).epsilon(0.006));

	// The same until the wall is between them; then quieter, and its high notes the more so. A ray or
	// two a frame, for its engine's two layers.
	CHECK(open.About(1.0) == behind.About(1.0));
	std::size_t nearest = 0;
	for (double seconds = 0.0; nearest < open.speeds.size(); ++nearest)
		if ((seconds += open.speeds[nearest] / 60.0) > -kRoadside.z)
			break;
	const double passing = static_cast<double>(nearest) / 60.0;
	const std::vector<float> clear = open.About(passing);
	const std::vector<float> dull = behind.About(passing);
	const double low = Level(dull, made) / Level(clear, made);
	const double high = Level(dull, made * 10.0) / Level(clear, made * 10.0);
	CHECK(low < 0.5);
	CHECK(low > 0.3);
	CHECK(high < low * 0.6);
	CHECK(behind.asked <= std::uint64_t{2} * behind.speeds.size());
	CHECK(behind.asked >= behind.speeds.size());
}


TEST_CASE(
    "Ground: what stands before a sound is a body between, not its own, the listener's or the floor")
{
	TestShell shell;
	shell.world.ShowInSnapshots<Physics::Body>();

	// The first step holds the ground.
	shell.world.Step();
	shell.Resync();
	const Physics::SnapshotPicker picker{dynamic_cast<const Physics::PhysicsWorld &>(
	    *shell.world.FindService(Physics::PhysicsWorld::kServiceName))};
	const entt::entity rover = Sample::FindRover(shell.world.Registry());
	const auto between = [&](const glm::dvec3 &sound, entt::entity emitter, entt::entity listenerBody)
	{
		// From one side of the rover, which stands at the origin, 0.8 m high.
		return App::Obstruction{picker, shell.snapshot,        shell.snapshot,
		                        1.0,    Sample::GroundFrame(), listenerBody}(
		    {5.0, 0.4, 0.0}, sound, emitter);
	};
	const glm::dvec3 beyond{-5.0, 0.4, 0.0};
	CHECK(between(beyond, entt::null, entt::null));
	CHECK_FALSE(between(beyond, entt::null, rover));
	CHECK_FALSE(between({0.0, 0.4, 0.0}, rover, entt::null));
	CHECK(between({0.0, 0.4, 0.0}, entt::null, entt::null));

	// Over the rover, on the ground and under it, and where the listener is.
	CHECK_FALSE(between({-5.0, 3.0, 0.0}, entt::null, entt::null));
	CHECK_FALSE(between({5.0, 0.0, 10.0}, entt::null, entt::null));
	CHECK(between({5.0, -0.5, 10.0}, entt::null, entt::null));
	CHECK_FALSE(between({5.0, 0.4, 0.0}, entt::null, entt::null));
}


TEST_CASE("Ground: the walker's steps sound of the ground, the metal steps and, on neither, of any")
{
	TestShell shell;
	shell.world.ShowInSnapshots<Physics::Body>();
	Sample::GroundGame game;
	game.Register(shell);
	game.SceneLoaded(shell);
	const Scene::SceneUpdateSystem update{&shell.resources};
	entt::registry &scene = shell.scene.Registry();
	for (int load = 0; load < 3; ++load)
	{
		update.Update(scene, 0.0f);
		shell.worker.WaitIdle();
		shell.resources.Update();
	}
	Audio::RegisterTypes();
	Sim::DefinitionRegistry definitions{shell.assets};
	definitions.Load<Audio::EventSound>(
	    Audio::kEventSoundDirectory, Serialise::FormatVersion{Audio::kEventSoundVersion});

	// What a cue of a step on a surface sounds like, a named one's first or, given one, its next.
	const auto heard = [&](Audio::EventSounds &sounds, std::string_view surface)
	{
		Audio::AudioSystem audio{shell.assets, {.output = Audio::Output::None}};
		Cues::Cue step{.name = "foot.left"};
		if (!surface.empty())
			step.Add(App::kSurfaceValue, surface);
		CHECK(sounds.Answer("foot", step, {audio, scene, {}}) == 1);
		CHECK(audio.Problems() == 0);
		std::vector<float> mixed(std::size_t{Audio::kMixChannels} * Audio::kMixRate / 4);
		audio.Mix(mixed);
		return mixed;
	};
	const auto first = [&](std::string_view surface)
	{
		Audio::EventSounds sounds{definitions};
		return heard(sounds, surface);
	};
	CHECK(first("earth") != first("metal"));
	CHECK(first("rubber") == first(""));
	CHECK(first("earth") != first(""));
	CHECK(first("metal") != first(""));

	// Each thing the hills are laid of has steps of its own.
	for (const std::string_view surface : {"grass", "gravel", "rock"})
	{
		CAPTURE(surface);
		CHECK(first(surface) != first(""));
		CHECK(first(surface) != first("earth"));
	}
	Audio::EventSounds walked{definitions};
	CHECK(heard(walked, "metal") != heard(walked, "metal"));

	// The stroll, its steps answered as the shell answers them.
	Audio::EventSounds sounds{definitions};
	Audio::AudioSystem audio{shell.assets, {.output = Audio::Output::None}};
	auto &physics = dynamic_cast<Physics::PhysicsWorld &>(
	    *shell.world.FindService(Physics::PhysicsWorld::kServiceName));
	const Physics::SnapshotPicker picker{physics};
	std::vector<std::string> on;
	double fastest = 0.0;
	std::size_t started = 0;
	REQUIRE(sounds.CueNames() == std::vector<std::string>{"clap", "foot"});
	shell.cues.Listen(
	    "foot",
	    [&](const Cues::Cue &cue)
	    {
		    const auto *pSurface = cue.Get<std::string_view>(App::kSurfaceValue);
		    REQUIRE(pSurface != nullptr);
		    if (on.empty() || on.back() != *pSurface)
			    on.emplace_back(*pSurface);
		    fastest = std::max(fastest, *cue.Get<double>(App::kSpeedValue));
		    started += sounds.Answer("foot", cue, {audio, scene, {}});
	    });
	std::vector<Scene::ClipEventFired> events;
	std::size_t steps = 0;
	while (shell.snapshot.time < 8.0)
	{
		Frame(game, shell);
		game.AnimateWalker(scene, shell);
		events.clear();
		update.Update(scene, static_cast<float>(kStep), &events);
		const App::Footing footing{picker, shell.snapshot, shell.snapshot, 1.0, Sample::GroundFrame()};
		for (const Scene::ClipEventFired &event : events)
			App::SendClipEvent(shell.cues, scene, event, &footing);
		steps += static_cast<std::size_t>(std::ranges::count_if(
		    events,
		    [](const Scene::ClipEventFired &event) { return event.name.starts_with("foot."); }));
		shell.cues.Deliver();
	}
	CHECK(on == std::vector<std::string>{"earth", "metal", "rubber", "earth", "gravel", "earth"});
	CHECK(fastest == doctest::Approx(3.5).epsilon(0.05));
	CHECK(steps > 10);
	CHECK(started == steps);
	CHECK(audio.Problems() == 0);
}


TEST_CASE("Ground: a clap outside, in the cave and in the tunnel is three sounds, with no step between")
{
	Vfs::FileSystem files;
	files.AddMount({"base", JETTISON_GROUND_COOKED, false});
	Scene::Scene scene;
	scene.Load(files, "scene/main.yaml");
	Scene::SceneUpdateSystem{}.Update(scene.Registry(), 0.0f);
	Audio::RegisterTypes();
	Audio::RegisterRooms();
	Audio::RegisterSurfaceSounds();
	Sim::DefinitionRegistry definitions{files};
	definitions.Load<Audio::EventSound>(
	    Audio::kEventSoundDirectory, Serialise::FormatVersion{Audio::kEventSoundVersion});
	definitions.Load<Audio::RoomDefinition>(
	    Audio::kRoomDirectory, Serialise::FormatVersion{Audio::kRoomVersion});
	definitions.Load<Audio::SurfaceSound>(
	    Audio::kSurfaceSoundDirectory, Serialise::FormatVersion{Audio::kSurfaceSoundVersion});
	Audio::Rooms rooms{definitions};

	// Where each sequence's camera goes, by its rail: in from the open, and in the room all the way.
	using Rail = std::vector<glm::dvec3>;
	// And how a voice at either end of it is heard: no step in how far off, from where or how dull.
	const auto walk = [&](std::string_view name, const Rail &rail)
	{
		CAPTURE(name);
		double last = -1.0;
		bool inside = false;
		bool byMouth = false;
		std::array<std::optional<Audio::SoundWay>, 2> before;
		for (std::size_t leg = 0; leg + 1 < rail.size(); ++leg)
			for (double along = 0.0; along < 1.0;
			     along += 0.01 / glm::distance(rail[leg], rail[leg + 1]))
			{
				const auto heard =
				    rooms.At(scene.Registry(), glm::mix(rail[leg], rail[leg + 1], along));
				double gain = 0.0;
				double share = 0.0;
				for (const Audio::HeardRoom &room : heard)
				{
					REQUIRE((room.name == name || room.share == 0.0f));
					if (room.name != name)
						continue;
					gain = double{room.Gain()};
					share = double{room.share};
				}
				REQUIRE((last < 0.0 || std::abs(gain - last) < 0.02));
				REQUIRE((!inside || share == doctest::Approx(1.0)));
				inside = share > 0.999;
				last = gain;
				const glm::dvec3 stood = glm::mix(rail[leg], rail[leg + 1], along);
				for (const std::size_t end : {std::size_t{0}, std::size_t{1}})
				{
					// A pace to the side, so that the walk goes by it.
					const glm::dvec3 to =
					    (end == 0 ? rail.front() : rail.back()) + glm::dvec3{0.0, 0.0, 1.0} - stood;
					const std::optional<Audio::SoundWay> found = rooms.WayOf(stood + to);
					byMouth = byMouth || found;
					const Audio::SoundWay way = found.value_or(
					    Audio::SoundWay{.toward = glm::normalize(to), .metres = glm::length(to)});
					if (before[end])
					{
						REQUIRE(std::abs(way.metres - before[end]->metres) < 0.03);
						REQUIRE(glm::distance(way.toward, before[end]->toward) < 0.05);
						REQUIRE(std::abs(way.turn - before[end]->turn) < 0.05);
					}
					before[end] = way;
				}
			}
		CHECK(inside);
		CHECK(byMouth);
	};
	walk(
	    "cave", {{-178, 1.8, 25.4},
	             {-166, 2.1, 25},
	             {-155, 2.1, 24.8},
	             {-147, 2.1, 22.6},
	             {-142, 2.1, 18.6},
	             {-137.5, 1.8, 10}});
	walk(
	    "tunnel", {{-104.5, 1.8, -50},
	               {-109, 0.6, -28},
	               {-110.4, 0.4, -10},
	               {-113.8, 0.4, 10},
	               {-111.6, 0.4, 28}});

	const auto mixed = [&](const glm::dvec3 &place, const glm::dvec3 &listener, bool room)
	{
		Audio::AudioSystem audio{files, {.output = Audio::Output::None}};
		Audio::EventSounds sounds{definitions};
		audio.SetListener(listener, glm::dquat{1.0, 0.0, 0.0, 0.0});
		audio.SetRoomWays([&](const glm::dvec3 &sound, std::uint64_t before)
		                  { return rooms.WayFrom(sound, before); });
		if (room)
			audio.SetRooms(rooms.At(scene.Registry(), listener));
		CHECK(
		    sounds.Answer("clap", {.name = "clap", .place = place}, {audio, scene.Registry(), {}}) ==
		    1);
		std::vector<float> heard(std::size_t{Audio::kMixChannels} * Audio::kMixRate * 3);
		audio.Mix(heard);
		return heard;
	};
	const auto clap = [&](const glm::dvec3 &place)
	{
		const std::vector<float> heard = mixed(place, place, true);

		// When the last of it that is over 60 dB under full scale is heard, in seconds.
		const auto loud = std::ranges::find_if(
		    heard.rbegin(), heard.rend(), [](float sample) { return std::abs(sample) > 0.001f; });
		return static_cast<double>(heard.rend() - loud) / Audio::kMixChannels / Audio::kMixRate;
	};
	const double outside = clap({0.0, 1.7, 5.0});
	const double cave = clap({-137.5, 1.8, 10.0});
	const double tunnel = clap({-113.8, 0.4, 10.0});
	CHECK(outside < 0.13);
	CHECK(cave > 0.4);
	CHECK(tunnel > 1.4 * cave);

	// A clap 5 m within the tunnel's south mouth, from the mouth, and from 10 m out, by the mouth's
	// area.
	const glm::dvec3 out{std::sin(0.1526), 0.0, std::cos(0.1526)};
	const glm::dvec3 mouth = glm::dvec3{-112.0, 0.6, 25.0} + 13.2 * out;
	const auto ringFrom = [&](const glm::dvec3 &listener)
	{
		const std::vector<float> with = mixed(mouth - 5.0 * out, listener, true);
		const std::vector<float> without = mixed(mouth - 5.0 * out, listener, false);
		double energy = 0.0;
		for (std::size_t at = 0; at < with.size(); ++at)
			energy += std::pow(double{with[at]} - double{without[at]}, 2.0);
		return energy;
	};
	constexpr double kMouth = 4.0 * 4.8 * 2.4;
	const double law = kMouth / (kMouth + 8.0 * std::numbers::pi * 10.0 * 10.0);
	const double measured = ringFrom(mouth + 10.0 * out) / ringFrom(mouth);
	CHECK(std::abs(10.0 * std::log10(measured / law)) < 2.0);
}


TEST_CASE("Ground: with its numbers left out, the tunnel is worked out to be what was set by hand")
{
	const Test::Scratch scratch{"rooms-worked-out"};
	for (const char *room : {"tunnel", "cave"})
		scratch.Put(
		    std::string{"defs/rooms/"} + room + ".patch.yaml",
		    "version: 1\nseconds: null\nbright: null\nlow: null\nacross: null\n");
	Audio::RegisterRooms();
	Audio::RegisterSurfaceSounds();
	const auto heard = [&](bool workedOut, const glm::dvec3 &place)
	{
		Vfs::FileSystem files;
		files.AddMount({"base", JETTISON_GROUND_COOKED, false});
		if (workedOut)
			files.AddMount({"mod", scratch.Directory(), false});
		Scene::Scene scene;
		scene.Load(files, "scene/main.yaml");
		Scene::SceneUpdateSystem{}.Update(scene.Registry(), 0.0f);
		Sim::DefinitionRegistry definitions{files};
		definitions.Load<Audio::RoomDefinition>(
		    Audio::kRoomDirectory, Serialise::FormatVersion{Audio::kRoomVersion});
		definitions.Load<Audio::SurfaceSound>(
		    Audio::kSurfaceSoundDirectory, Serialise::FormatVersion{Audio::kSurfaceSoundVersion});
		CHECK(definitions.Names<Audio::SurfaceSound>().size() == 12);
		return Audio::Rooms{definitions}.At(scene.Registry(), place).front().sound;
	};
	constexpr glm::dvec3 kTunnel{-113.8, 0.4, 10.0};
	const Audio::RoomSound byHand = heard(false, kTunnel);
	CHECK(byHand.seconds == 2.2f);
	const Audio::RoomSound tunnel = heard(true, kTunnel);
	MESSAGE("tunnel: ", tunnel.seconds, " ", tunnel.bright, " ", tunnel.low, " ", tunnel.across);
	CHECK(tunnel.seconds == doctest::Approx(byHand.seconds).epsilon(0.1));
	CHECK(tunnel.bright == doctest::Approx(byHand.bright).epsilon(0.1));
	CHECK(tunnel.low == doctest::Approx(byHand.low).epsilon(0.1));

	// Its boxes are a metre wider than it is, and hold a quarter more.
	CHECK(tunnel.across == doctest::Approx(byHand.across).epsilon(0.15));
	const Audio::RoomSound cave = heard(true, {-137.5, 1.8, 10.0});
	MESSAGE("cave: ", cave.seconds, " ", cave.bright, " ", cave.low, " ", cave.across);
	CHECK(cave.seconds > 1.2f);
}


TEST_CASE("Ground: the lander's landing is the sample's own cue, and lights the sample's own lamp")
{
	TestShell shell;
	Sample::GroundGame game;
	game.Register(shell);
	game.SceneLoaded(shell);
	Console::Console console;
	game.AddCommands(console, shell);
	Ecs::Scheduler frame;
	for (const char *name : {"camera.rig", "camera.sequence", "scene.update", "audio.update"})
		frame.Register({name, Ecs::TickPhase::Presentation, {}, {}, [](entt::registry &, double) {}});
	game.RegisterFrame(frame, shell);
	int landings = 0;
	shell.cues.Listen("lander", [&](const Cues::Cue &) { ++landings; });
	entt::registry &scene = shell.scene.Registry();
	const auto lights = [&]
	{ return scene.view<const Scene::LightComponent, const Scene::BuiltComponent>(); };
	const auto run = [&](double seconds)
	{
		std::size_t lit = 0;
		for (int step = 0; step < static_cast<int>(seconds / kStep); ++step)
		{
			Frame(game, shell);
			frame.Run(Ecs::TickPhase::Presentation, scene, kStep);
			shell.cues.Deliver();
			for (const entt::entity light : lights())
			{
				CHECK(
				    scene.get<Scene::TransformComponent>(light).translation.x ==
				    doctest::Approx(-12.0));
				++lit;
			}
		}
		return lit;
	};
	CHECK(run(1.0) == 0);
	console.Execute("lander up");
	CHECK(run(4.0) == 0);
	CHECK(landings == 0);
	console.Execute("lander down");
	CHECK(run(8.0) > 60);
	CHECK(landings == 1);
	CHECK(lights().begin() == lights().end());
}
