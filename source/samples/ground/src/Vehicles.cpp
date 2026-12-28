#include "Vehicles.h"

#include <format>
#include <stdexcept>

#include <jettison/physics/Components.h>
#include <jettison/physics/Flight.h>
#include <jettison/physics/PhysicsWorld.h>
#include <jettison/physics/Shape.h>
#include <jettison/physics/Wheels.h>
#include <jettison/reflect/Reflect.h>
#include <jettison/sim/DefinitionRegistry.h>
#include <jettison/sim/Order.h>
#include <jettison/sim/SimWorld.h>
#include <jettison/sim/Snapshot.h>

#include "Ground.h"

namespace Jettison::Sample
{
void RegisterVehicleTypes()
{
	static const bool registered = []
	{
		constexpr Reflect::Attribute kSaved = Reflect::Attribute::Saved;
		Reflect::RegisterType<VehicleDefinition>("Ground.VehicleDefinition")
		    .Field<&VehicleDefinition::mass>("mass", kSaved)
		    .Field<&VehicleDefinition::at>("at", kSaved)
		    .Field<&VehicleDefinition::model>("model", kSaved)
		    .Field<&VehicleDefinition::sound>("sound", kSaved);
		Reflect::RegisterType<Board>("Ground.Board")
		    .Field<&Board::sender>("sender", kSaved)
		    .Field<&Board::vehicle>("vehicle", kSaved);
		return true;
	}();
	(void)registered;
}


void LoadVehicles(Sim::DefinitionRegistry &definitions)
{
	Physics::RegisterTypes();
	RegisterVehicleTypes();
	definitions.Load<Physics::TyreDefinition>(
	    Physics::kTyresDirectory, Serialise::FormatVersion{Physics::kTyresVersion});
	definitions.Load<Physics::WheelsDefinition>(
	    Physics::kWheelsDirectory, Serialise::FormatVersion{Physics::kWheelsVersion});
	definitions.Load<VehicleDefinition>(kVehiclesDirectory, Serialise::FormatVersion{kVehiclesVersion});
}


const VehicleDefinition &VehicleNamed(const Sim::DefinitionRegistry &definitions, std::string_view name)
{
	const auto *vehicle = definitions.Find<VehicleDefinition>(name);
	if (vehicle == nullptr)
		throw std::runtime_error(std::format("no {}/{}.yaml", kVehiclesDirectory, name));
	return *vehicle;
}


void DefineVehicles(Physics::PhysicsWorld &physics, const Sim::DefinitionRegistry &definitions)
{
	for (const std::string &name : definitions.Names<Physics::WheelsDefinition>())
	{
		Physics::ShapeDefinition hull;
		hull.halfExtents = definitions.Find<Physics::WheelsDefinition>(name)->chassis;
		physics.DefineShape(name, hull);
	}
}


entt::entity MakeVehicle(
    entt::registry &world, const Sim::DefinitionRegistry &definitions, const std::string &name)
{
	const VehicleDefinition &vehicle = VehicleNamed(definitions, name);
	const auto *wheels = definitions.Find<Physics::WheelsDefinition>(name);
	if (wheels == nullptr || wheels->wheels.empty())
		throw std::runtime_error(std::format("no {}/{}.yaml", Physics::kWheelsDirectory, name));
	const Physics::WheelDefinition &wheel = wheels->wheels.front();
	const entt::entity entity = world.create();
	world.emplace<Sim::Transform>(
	    entity, Sim::Transform{vehicle.at + glm::dvec3{0.0, wheel.stands - wheel.mount.y, 0.0}});
	world.emplace<Sim::InFrame>(entity, GroundFrame());
	world.emplace<Physics::Body>(entity, Physics::Body{Physics::BodyKind::Dynamic, name, vehicle.mass});
	world.emplace<Physics::Velocity>(entity);

	// No Handling, so the flight model leaves it to its wheels.
	world.emplace<Physics::FlightControls>(entity);
	world.emplace<Physics::Wheels>(entity, name);
	return entity;
}


void TakeHelm(entt::registry &world, entt::entity vehicle, Sim::Controller controller)
{
	world.emplace<Sim::Helm>(vehicle, controller);
	world.emplace<Physics::Keeper>(vehicle, kPlayersKeeper);
}


void TakeWheel(Sim::SimWorld &world, const Board &command)
{
	entt::registry &registry = world.Registry();
	const entt::entity from = FindDriven(registry);
	if (from == entt::null || registry.get<Sim::Helm>(from).controller != command.sender ||
	    !registry.valid(command.vehicle) ||
	    !registry.all_of<Physics::Wheels, Physics::FlightControls>(command.vehicle) ||
	    registry.all_of<Sim::Helm>(command.vehicle))
		return;
	registry.get<Physics::FlightControls>(from) = {};
	registry.remove<Sim::Helm, Physics::Keeper>(from);
	TakeHelm(registry, command.vehicle, command.sender);
}


std::vector<entt::entity> FindVehicles(const entt::registry &world)
{
	return Sim::InEntityOrder<Physics::Wheels, Physics::FlightControls>(world);
}


entt::entity FindDriven(const entt::registry &world)
{
	const auto driven = world.view<const Sim::Helm>();
	return driven.empty() ? entt::entity{entt::null} : driven.front();
}


entt::entity FindRover(const entt::registry &world)
{
	return FindShaped(world, kRover);
}


entt::entity FindShaped(const entt::registry &world, std::string_view shape)
{
	for (const auto [entity, body] : world.view<const Physics::Body>().each())
		if (body.shape == shape)
			return entity;
	return entt::null;
}
} // namespace Jettison::Sample
