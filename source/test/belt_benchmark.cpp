#include <jettison/app/Game.h>
#include <jettison/app/RenderApplication.h>
#include <jettison/host/Session.h>

#include <entt/entt.hpp>
#include <glm/gtc/constants.hpp>
#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <format>
#include <memory>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include <jettison/animation/Rig.h>
#include <jettison/math/Random.h>
#include <jettison/physics/Components.h>
#include <jettison/physics/PhysicsWorld.h>
#include <jettison/physics/Shape.h>
#include <jettison/resource/ResourceManager.h>
#include <jettison/scene/Components.h>
#include <jettison/scene/Scene.h>
#include <jettison/sim/SimWorld.h>
#include <jettison/sim/Snapshot.h>

// The belt benchmark (docs/build-and-gates.md, "Benchmark"; J72): the station kit's scene with 2,000
// dynamic rocks in a belt about it, half drifting and tumbling and half still and so asleep, each a
// body of its own in the simulation and drawn by a proxy the shell places from the snapshots. What a
// frame costs the CPU with that many entities each with a mesh and physics, the step included: run with
// --frame-step at the simulation's step, so each frame takes one.

namespace
{
using namespace Jettison;

constexpr std::size_t kRocks = 2'000;

// The belt as scripts/make-benchmark-scene.py lays it: metres from the hab's centre, clear of the
// kit's wings, and its half-height a share of the distance out.
constexpr double kInner = 60.0;
constexpr double kOuter = 1500.0;
constexpr double kThickness = 0.12;

// The seed is fixed: every run makes the same belt.
constexpr std::uint64_t kSeed = 72;

// How fast a rock drifts along each axis and turns about each, at most: metres and radians a second.
// Its turn keeps it above Jolt's speed for sleep, so every body is stepped every step.
constexpr double kDrift = 2.0;
constexpr double kTumble = 0.3;

// A rock of the model's own size, in kilograms; a smaller or larger one by its volume.
constexpr float kRockMass = 1.0e6f;

// Room for the rocks and the kit, past PhysicsSettings' default of 8,192.
constexpr std::uint32_t kMaxBodies = 16'384;

// The threads Jolt steps on beside the main thread, unless JETTISON_BELT_THREADS names another
// number: one a core but the main thread's.
std::uint32_t PhysicsThreads()
{
	if (const char *named = std::getenv("JETTISON_BELT_THREADS"))
		return static_cast<std::uint32_t>(std::stoul(named));
	return std::max(std::thread::hardware_concurrency(), 1u) - 1;
}

// The models' semi-axes, in metres, as source/test/test_meshes.cpp makes them (kAsteroids: the radius
// times the stretch), whose lumps the hulls leave out.
struct RockModel
{
	std::string_view name;
	glm::vec3 semiAxes;
};

constexpr std::array kModels{
    RockModel{"asteroid-small", {14.4f, 10.8f, 10.8f}},
    RockModel{"asteroid-shard", {15.3f, 5.4f, 7.2f}}, RockModel{"asteroid-chunk", {7.0f, 7.7f, 5.95f}}};

// The sizes a rock comes in, scales of its model: a body has no scale of its own, so each is a shape.
// The meshlet benchmark's rocks are 0.3 to 1.6.
constexpr std::array kSizes{0.4f, 0.7f, 1.0f, 1.4f};

std::uint64_t BeltFrame()
{
	return Sim::FrameId("belt");
}


std::string ShapeName(std::size_t model, std::size_t size)
{
	return std::format("{}-{}", kModels.at(model).name, size);
}


// Space: no body of its own and no gravity.
class BeltModel final : public Physics::FrameModel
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
};


// A rock's model and size, which its proxy is drawn as: what its body's shape is named for.
struct Rock
{
	std::size_t model{0};
	std::size_t size{0};
};


class BeltWorld final : public Host::Game
{
  public:
	void RegisterTypes() override
	{
		Sim::RegisterTypes();
	}


	void RegisterWorld(Sim::SimWorld &world, const Sim::DefinitionRegistry & /*definitions*/) override
	{
		world.RegisterComponent<Sim::Transform>();
		world.RegisterComponent<Sim::InFrame>();
		Physics::PhysicsWorld &physics = Physics::PhysicsWorld::Attach(
		    world, Physics::PhysicsSettings{.maxBodies = kMaxBodies, .threads = PhysicsThreads()});

		// An ellipsoid's hull by an icosahedron's twelve corners on it.
		const float golden = (1.0f + std::sqrt(5.0f)) / 2.0f;
		const float length = std::sqrt(1.0f + golden * golden);
		std::vector<glm::vec3> corners;
		for (const float a : {-1.0f, 1.0f})
			for (const float b : {-golden, golden})
			{
				corners.emplace_back(0.0f, a, b);
				corners.emplace_back(a, b, 0.0f);
				corners.emplace_back(b, 0.0f, a);
			}
		for (std::size_t model = 0; model < kModels.size(); ++model)
			for (std::size_t size = 0; size < kSizes.size(); ++size)
			{
				Physics::ShapeDefinition hull;
				hull.kind = Physics::ShapeKind::ConvexHull;
				for (const glm::vec3 &corner : corners)
					hull.points.push_back(
					    corner / length * kModels.at(model).semiAxes * kSizes.at(size));
				physics.DefineShape(ShapeName(model, size), hull);
			}
		physics.DefineFrame(BeltFrame(), std::make_unique<BeltModel>());
	}


	void CreateInitialState(Sim::SimWorld &world) override
	{
		entt::registry &registry = world.Registry();
		Math::Random random{kSeed};
		const auto between = [&random](double low, double high)
		{ return low + (high - low) * random.NextDouble(); };
		for (std::size_t index = 0; index < kRocks; ++index)
		{
			// Even over the belt's area, so the near rocks are as dense as the far.
			const double radius = std::sqrt(between(kInner * kInner, kOuter * kOuter));
			const double angle = between(0.0, glm::two_pi<double>());
			const glm::dvec3 position{
			    radius * std::cos(angle), between(-kThickness, kThickness) * radius,
			    radius * std::sin(angle)};
			const glm::dquat turn{glm::dvec3{
			    between(0.0, glm::two_pi<double>()), between(0.0, glm::two_pi<double>()),
			    between(0.0, glm::two_pi<double>())}};
			const Rock rock{
			    static_cast<std::size_t>(
			        random.Range(0, static_cast<std::int32_t>(kModels.size()) - 1)),
			    static_cast<std::size_t>(
			        random.Range(0, static_cast<std::int32_t>(kSizes.size()) - 1))};
			const float size = kSizes.at(rock.size);

			const entt::entity entity = registry.create();
			registry.emplace<Sim::Transform>(entity, Sim::Transform{position, turn});
			registry.emplace<Sim::InFrame>(entity, BeltFrame());
			registry.emplace<Physics::Body>(
			    entity, Physics::Body{
			                Physics::BodyKind::Dynamic, ShapeName(rock.model, rock.size),
			                kRockMass * size * size * size});

			// Every other rock is still, and Jolt puts it to sleep half a second in, inside the
			// warm-up.
			if (index % 2 == 1)
				continue;
			registry.emplace<Physics::Velocity>(
			    entity,
			    Physics::Velocity{
			        glm::vec3{
			            between(-kDrift, kDrift), between(-kDrift, kDrift), between(-kDrift, kDrift)},
			        glm::vec3{
			            between(-kTumble, kTumble), between(-kTumble, kTumble),
			            between(-kTumble, kTumble)}});
		}
	}
};


// Each rock's proxy in the scene, its model at its size, which the shell places from the snapshots.
class BeltGame final : public App::Game
{
  public:
	bool StepsBesideFrame() const override
	{
		return true;
	}


	std::string_view DefaultScene() const override
	{
		return "scene/kit.yaml";
	}


	void SceneLoaded(App::Shell &shell) override
	{
		const entt::registry &world = shell.World().Registry();
		entt::registry &scene = shell.Scene().Registry();
		std::vector<entt::entity> rocks;
		for (const entt::entity entity : world.view<const Physics::Body>())
			rocks.push_back(entity);
		std::ranges::sort(rocks, {}, [](entt::entity entity) { return entt::to_integral(entity); });
		for (const entt::entity rock : rocks)
		{
			const std::string &shape = world.get<Physics::Body>(rock).shape;
			const std::size_t split = shape.rfind('-');
			const auto size = static_cast<std::size_t>(std::stoul(shape.substr(split + 1)));
			const entt::entity proxy = scene.create();
			scene.emplace<Scene::BuiltComponent>(proxy);
			scene.emplace<Scene::TransformComponent>(
			    proxy, glm::dvec3{0.0}, glm::vec3{0.0f}, glm::vec3{kSizes.at(size)});
			Scene::MeshComponent mesh;
			mesh.model = std::format("models/asteroids/{}.glb", shape.substr(0, split));
			scene.emplace<Scene::RigComponent>(
			    proxy, shell.Resources().Load<Animation::Rig>(mesh.model));
			scene.emplace<Scene::MeshComponent>(proxy, std::move(mesh));
			scene.emplace<Scene::SimProxyComponent>(proxy, rock);
		}
	}
};
} // namespace


int main(int argc, char **argv)
{
	BeltGame game;
	return App::RunRenderApplication(
	    argc, argv, "Belt", JETTISON_ASSET_SUBDIRECTORY, std::make_unique<BeltWorld>(), &game,
	    JETTISON_CONTENT_SUBDIRECTORY);
}
