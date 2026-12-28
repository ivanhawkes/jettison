#pragma once

#include <entt/entt.hpp>
#include <glm/vec3.hpp>

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include <jettison/sim/Controller.h>

namespace Jettison::Physics
{
class PhysicsWorld;
}
namespace Jettison::Sim
{
class DefinitionRegistry;
class SimWorld;
} // namespace Jettison::Sim

namespace Jettison::Sample
{
// The vehicles the sample has to drive (docs/sample-game.md, "The vehicles"), each by data alone, under
// one name: how it drives (Physics::WheelsDefinition, defs/wheels), and this.

// defs/vehicles/<name>.yaml. Registered with Reflect, every field Saved, by RegisterVehicleTypes.
struct VehicleDefinition
{
	// In kilograms.
	float mass{0.0f};

	// Where on the ground it starts, in metres, facing -Z.
	glm::dvec3 at{0.0};

	// What draws it but for its wheels, a scene group about its body's middle; and its engine's sound,
	// a driven sound's definition, or none.
	std::string model;
	std::string sound;
};

inline constexpr std::uint32_t kVehiclesVersion = 1;
inline constexpr std::string_view kVehiclesDirectory = "defs/vehicles";

// The one the player starts in, and hitches the trailer to.
inline constexpr std::string_view kRover = "rover";

// The command that puts its sender at a vehicle's helm, in place of the one it is at, whose controls it
// lets go of, so that one stops. Does nothing for a sender at none, and for what is no vehicle to drive
// or has another at its helm. Registered with Reflect, every field Saved, by RegisterVehicleTypes.
struct Board
{
	Sim::Controller sender;
	entt::entity vehicle{entt::null};
};

void RegisterVehicleTypes();

// Loads the vehicles' definitions, their wheels' and their tyres'.
void LoadVehicles(Sim::DefinitionRegistry &definitions);

// Throws std::runtime_error for a name with none.
const VehicleDefinition &VehicleNamed(
    const Sim::DefinitionRegistry &definitions, std::string_view name);

// The shape of each kind of thing on wheels, by its name: its hull's box.
void DefineVehicles(Physics::PhysicsWorld &physics, const Sim::DefinitionRegistry &definitions);

// The vehicle of that name, standing where its definition has it.
entt::entity MakeVehicle(
    entt::registry &world, const Sim::DefinitionRegistry &definitions, const std::string &name);

// Puts the controller at the vehicle's helm, and has the ground held about it (kPlayersKeeper).
void TakeHelm(entt::registry &world, entt::entity vehicle, Sim::Controller controller);

// Does what Board asks.
void TakeWheel(Sim::SimWorld &world, const Board &command);

// The vehicles there are to drive, in entity order.
std::vector<entt::entity> FindVehicles(const entt::registry &world);

// The one the player is at the helm of, the one entity the world has with a Sim::Helm, or null for
// none.
entt::entity FindDriven(const entt::registry &world);

// The rover, or null for none.
entt::entity FindRover(const entt::registry &world);

// The first body of the shape there is, or null for none.
entt::entity FindShaped(const entt::registry &world, std::string_view shape);
} // namespace Jettison::Sample
