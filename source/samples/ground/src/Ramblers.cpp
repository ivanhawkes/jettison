#include "Ramblers.h"

#include <entt/entity/registry.hpp>
#include <glm/vec3.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <string>
#include <string_view>
#include <utility>

#include <jettison/ai/Walking.h>
#include <jettison/ecs/Scheduler.h>
#include <jettison/physics/Components.h>
#include <jettison/physics/PhysicsWorld.h>
#include <jettison/reflect/Reflect.h>
#include <jettison/sim/Order.h>
#include <jettison/sim/SimWorld.h>
#include <jettison/sim/Snapshot.h>
#include <jettison/spatial/FrameIndices.h>

#include "Ground.h"
#include "Wood.h"

namespace Jettison::Sample
{
namespace
{
// The mesh they walk by (assets/defs/navigation, and defs/walkers).
constexpr std::string_view kMesh = "hills/person";

// They set out in rows, so far apart, from the first's place.
constexpr std::size_t kRamblers = 20;
constexpr std::size_t kInRow = 4;
constexpr double kApart = 1.1;
constexpr glm::dvec3 kFirst{6.0, 0.0, 22.0};

// A brisk walk, in metres a second, that the model's clips keep step with, no two quite alike.
constexpr float kSlowest = 1.25f;
constexpr float kFaster = 0.015f;

// The round: the bridge's two ends, the tunnel's mouth, its middle, since the way over its hill is no
// longer, its other mouth, and the start again.
constexpr std::array<glm::dvec3, 6> kRound{{
    {74.0, 0.35, 98.0},
    {21.0, 0.3, 86.0},
    {-100.5, -0.1, 72.0},
    {-114.0, -1.6, 12.0},
    {-104.5, -0.1, -50.0},
    {7.5, 0.0, 24.0},
}};

// A rambler, by where in the round it is going. Registered with Reflect, its field Saved, by
// RegisterRamblerTypes.
struct Rambler
{
	std::uint32_t leg{0};

	bool operator==(const Rambler &) const = default;
};


// Bound for a place of the round, each a little to a side of it, as they set out.
Ai::WalkTo To(std::uint32_t leg, std::size_t rambler, std::uint64_t step)
{
	Ai::WalkTo to;
	to.destination = kRound.at(leg);
	to.destination.z += kApart * (static_cast<double>(rambler % kInRow) - 1.5);
	to.due = to.marked = step;
	return to;
}


void Send(Sim::SimWorld &world, bool on)
{
	entt::registry &registry = world.Registry();
	if (on != FindRamblers(registry).empty())
		return;
	if (!on)
	{
		for (const entt::entity rambler : FindRamblers(registry))
			registry.destroy(rambler);
		registry.clear<Ai::Blocks>();
		return;
	}

	// What stands on the ground shuts it, but for the wood, whose one body is all of its trunks.
	const entt::entity wood = FindWood(registry);
	for (const entt::entity entity : Sim::InEntityOrder<Physics::Body>(registry))
	{
		const auto &body = registry.get<Physics::Body>(entity);
		if (body.kind != Physics::BodyKind::Character && body.layer != kGroundLayer && entity != wood)
			registry.emplace_or_replace<Ai::Blocks>(entity);
	}
	for (std::size_t index = 0; index < kRamblers; ++index)
	{
		const entt::entity rambler = registry.create();
		registry.emplace<Sim::Transform>(
		    rambler, Sim::Transform{
		                 kFirst + glm::dvec3{
		                              kApart * static_cast<double>(index % kInRow),
		                              double{kWalkerHalfHeight} + double{kWalkerRadius},
		                              kApart * static_cast<double>(index / kInRow)}});
		registry.emplace<Sim::InFrame>(rambler, GroundFrame());
		registry.emplace<Physics::Body>(
		    rambler,
		    Physics::Body{Physics::BodyKind::Character, std::string{kWalkerShape}, kWalkerMass});
		registry.emplace<Ai::Walker>(
		    rambler, std::string{kMesh}, entt::null, kSlowest + (kFaster * static_cast<float>(index)));
		registry.emplace<Rambler>(rambler);
		registry.emplace<Ai::WalkTo>(rambler, To(0, index, world.Clock().Step()));
	}
}


void GoOn(Sim::SimWorld &world)
{
	entt::registry &registry = world.Registry();
	const std::vector<entt::entity> ramblers = FindRamblers(registry);
	for (std::size_t index = 0; index < ramblers.size(); ++index)
	{
		if (registry.get<Ai::WalkTo>(ramblers[index]).state != Ai::WalkState::Arrived)
			continue;
		std::uint32_t &leg = registry.get<Rambler>(ramblers[index]).leg;
		leg = (leg + 1) % static_cast<std::uint32_t>(kRound.size());
		registry.replace<Ai::WalkTo>(ramblers[index], To(leg, index, world.Clock().Step() + 1));
	}
}
} // namespace


void RegisterRamblerTypes()
{
	static const bool registered = []
	{
		Reflect::RegisterType<SendRamblers>("Ground.SendRamblers")
		    .Field<&SendRamblers::on>("on", Reflect::Attribute::Saved);
		Reflect::RegisterType<Rambler>("Ground.Rambler")
		    .Field<&Rambler::leg>("leg", Reflect::Attribute::Saved);
		return true;
	}();
	(void)registered;
}


void AttachRamblers(
    Sim::SimWorld &world, Physics::PhysicsWorld &physics, const Spatial::FrameIndices &indices,
    Ai::NavigationMeshes meshes, Ai::PiecedMeshes pieced)
{
	Ai::Walking::Attach(world, physics, indices, std::move(meshes), std::move(pieced));
	world.RegisterComponent<Rambler>();
	world.RegisterCommand<SendRamblers>([](Sim::SimWorld &target, const SendRamblers &command)
	                                    { Send(target, command.on); });
	world.RegisterSystem(
	    {"ramblers",
	     Ecs::TickPhase::Simulation,
	     Ecs::Access::Of<>().Writing<Ai::WalkTo, Rambler>(),
	     {std::string{Ai::Walking::kSystemName}},
	     [&world](entt::registry & /*registry*/, double /*fixedStep*/) { GoOn(world); }},
	    {.next = [](const Sim::SimWorld &target)
	     {
		     return FindRamblers(target.Registry()).empty() ? std::numeric_limits<std::uint64_t>::max()
		                                                    : target.Clock().Step();
	     }});
}


std::vector<entt::entity> FindRamblers(const entt::registry &world)
{
	return Sim::InEntityOrder<Rambler>(world);
}
} // namespace Jettison::Sample
