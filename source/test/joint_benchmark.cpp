#include <glm/gtc/quaternion.hpp>

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <functional>
#include <memory>
#include <numbers>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include <jettison/physics/Components.h>
#include <jettison/physics/Joint.h>
#include <jettison/physics/PhysicsWorld.h>
#include <jettison/sim/SimWorld.h>
#include <jettison/sim/Snapshot.h>

// The joint benchmark (docs/physics.md, "Joints"; J143): the CPU time a step takes a hundred bodies
// under gravity alone, each hung by a hinge of its own, and all in one chain, on the thread that steps
// the world, and what the chain's save and load take.
//
//   joint_benchmark [joints]

namespace
{
using namespace Jettison;
using Clock = std::chrono::steady_clock;

constexpr int kDefaultJoints = 100;
constexpr int kSteps = 600;
constexpr double kFixedStep = 1.0 / 60.0;

// A link's half length, and how far apart the bodies that hang alone are, in metres.
constexpr float kHalf = 0.5f;
constexpr double kApart = 3.0;
constexpr float kMass = 10.0f;


class Falling final : public Physics::FrameModel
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
		return [](const glm::dvec3 &) { return glm::dvec3{0.0, -9.81, 0.0}; };
	}
};


enum class Hung
{
	Not,
	Alone,
	Chained
};


void Attach(Sim::SimWorld &world)
{
	Physics::PhysicsWorld &physics = Physics::ComposePhysicalWorld(world);
	physics.AttachJoints(world);
	Physics::ShapeDefinition link;
	link.halfExtents = {kHalf, 0.1f, 0.1f};
	physics.DefineShape("link", link);
	physics.DefineFrame(Sim::FrameId("bench"), std::make_unique<Falling>());
}


void Make(Sim::SimWorld &world, int count, Hung hung)
{
	Attach(world);
	entt::registry &registry = world.Registry();
	const glm::quat aboutZ =
	    glm::angleAxis(-std::numbers::pi_v<float> / 2.0f, glm::vec3{0.0f, 1.0f, 0.0f});
	entt::entity last = entt::null;
	for (int index = 0; index < count; ++index)
	{
		const glm::dvec3 end = hung == Hung::Chained ? glm::dvec3{2.0 * double{kHalf} * index, 0.0, 0.0}
		                                             : glm::dvec3{0.0, 0.0, kApart * index};
		const entt::entity body = registry.create();
		registry.emplace<Sim::Transform>(
		    body, Sim::Transform{end + glm::dvec3{double{kHalf}, 0.0, 0.0}});
		registry.emplace<Sim::InFrame>(body, Sim::FrameId("bench"));
		registry.emplace<Physics::Body>(
		    body, Physics::Body{Physics::BodyKind::Dynamic, "link", kMass});
		if (hung == Hung::Not)
			continue;
		Physics::JointEnd from{entt::null, glm::vec3{end}, aboutZ};
		if (hung == Hung::Chained && last != entt::null)
			from = {last, {kHalf, 0.0f, 0.0f}, aboutZ};
		registry.emplace<Physics::Joint>(
		    registry.create(), Physics::Joint{
		                           .kind = Physics::JointKind::Hinge,
		                           .first = from,
		                           .second = {body, {-kHalf, 0.0f, 0.0f}, aboutZ}});
		last = body;
	}
}


double Milliseconds(const std::function<void()> &work, int times)
{
	const auto start = Clock::now();
	for (int time = 0; time < times; ++time)
		work();
	return std::chrono::duration<double, std::milli>(Clock::now() - start).count() / times;
}
} // namespace


int main(int argc, char **argv)
{
	try
	{
		Physics::RegisterTypes();
		const int count = argc > 1 ? std::stoi(argv[1]) : kDefaultJoints;
		for (const auto &[hung, name] :
		     {std::pair{Hung::Not, "falling, no joints"}, std::pair{Hung::Alone, "hung one by one"},
		      std::pair{Hung::Chained, "in one chain"}})
		{
			Sim::SimWorld world{kFixedStep, 1};
			Make(world, count, hung);
			world.Step();
			std::printf(
			    "%d bodies %s: %.4f ms a step\n", count, name,
			    Milliseconds([&] { world.Step(); }, kSteps));
			if (hung != Hung::Chained)
				continue;
			const std::vector<std::byte> save = world.Save();
			Sim::SimWorld loaded{kFixedStep, 1};
			Attach(loaded);
			constexpr int kTimes = 20;
			std::printf(
			    "the chain saved: %.4f ms, %zu bytes; loaded: %.4f ms\n",
			    Milliseconds([&] { (void)world.Save(); }, kTimes), save.size(),
			    Milliseconds([&] { loaded.Load(save); }, kTimes));
		}
	}
	catch (const std::exception &error)
	{
		std::fprintf(stderr, "joint_benchmark: %s\n", error.what());
		return EXIT_FAILURE;
	}
	return EXIT_SUCCESS;
}
