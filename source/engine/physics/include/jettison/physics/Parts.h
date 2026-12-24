#pragma once

#include <entt/entt.hpp>

#include <any>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include <jettison/physics/Shape.h>
#include <jettison/sim/Controller.h>
#include <jettison/sim/Reason.h>
#include <jettison/sim/SimWorld.h>

namespace Jettison::Sim
{
class DefinitionRegistry;
}

namespace Jettison::Physics
{
class PhysicsWorld;

// A vehicle's own moving parts (docs/physics.md, "A vehicle's moving parts"): landing gear that
// unfolds, a hatch that opens, each driven from 0, stowed, to 1, out. The simulation holds where each
// is, and the vehicle's model shows it by its clip of the part's name (App::PoseParts).

// One part: its name, which its clip has too; how many seconds it takes from stowed to out, its clip's
// length; and the shapes it adds to the body while it is locked out, in the body's axes, a foot or a
// wheel, which then carries the vehicle's weight, or none for a part that carries nothing. Registered
// with Reflect as "Physics.PartDefinition", every field Saved, by RegisterTypes.
struct PartDefinition
{
	std::string name;
	float seconds{1.0f};
	std::vector<ShapeDefinition> shapes{};
};

// The parts of one kind of vehicle, and the shape its body has with every part stowed, by name
// (PhysicsWorld::DefineShape). defs/parts/<name>.yaml. Registered with Reflect as
// "Physics.PartsDefinition", every field Saved, by RegisterTypes.
struct PartsDefinition
{
	std::string shape;
	std::vector<PartDefinition> parts;
};

inline constexpr std::uint32_t kPartsVersion = 1;
inline constexpr std::string_view kPartsDirectory = "defs/parts";

// The most parts of a vehicle that may carry its weight: each set of them that may be out is a shape of
// its own, 64 at six.
inline constexpr std::size_t kMaxCarryingParts = 6;

// Where a part is, from 0, stowed, to 1, out, and where it is driven to. Registered with Reflect, every
// field Saved, by RegisterTypes.
struct Part
{
	std::string name;
	double position{0.0};
	double target{0.0};

	bool operator==(const Part &) const = default;
};

// A vehicle's parts, in its definition's order (VehicleParts::Stowed makes them). Shown in snapshots.
// Registered with Reflect, every field Saved, by RegisterTypes.
struct Parts
{
	// A PartsDefinition's name.
	std::string definition;
	std::vector<Part> parts;

	bool operator==(const Parts &) const = default;
};

// Held is at rest part way, where it was driven to.
enum class PartState : std::uint8_t
{
	Stowed,
	Moving,
	Out,
	Held
};

PartState StateOf(const Part &part);

// The part of that name, or null.
const Part *FindPart(const Parts &parts, std::string_view name);

// The command that drives a part to a position from 0 to 1 at its own pace, from where it is, so one
// part way turns back at once. A vehicle no longer in the world is not one to drive, and the command
// does nothing. Refused, with a DrivePartRefused, from a sender not at the vehicle's helm
// (Sim::MayFly), for a part the vehicle does not have, and for a position that is not one. Registered
// with Reflect, every field Saved, by RegisterTypes.
struct DrivePart
{
	Sim::Controller sender;
	entt::entity vehicle{entt::null};
	std::string part;
	double target{0.0};
};

struct DrivePartRefused
{
	Sim::Controller sender;
	entt::entity vehicle{entt::null};
	std::string part;
	Sim::Reason reason;
};

// A part's motion, for a game's rules and its sounds: PartStarted as it starts from rest or turns back,
// with where it is bound; then, as it comes to rest, one of PartOut, locked out, PartStowed, or
// PartStopped, held part way. Registered with Reflect, every field Saved, by RegisterTypes.
struct PartStarted
{
	entt::entity vehicle{entt::null};
	std::string part;
	double target{0.0};
};

struct PartOut
{
	entt::entity vehicle{entt::null};
	std::string part;
};

struct PartStowed
{
	entt::entity vehicle{entt::null};
	std::string part;
};

struct PartStopped
{
	entt::entity vehicle{entt::null};
	std::string part;
	double position{0.0};
};

// Moves vehicles' parts in the simulation's fixed step, as the system "parts" (kSystemName), before
// "physics". Each step a part moves towards its target by the step's share of its seconds. Its
// vehicle's body then has the definition's shape with the shapes of the parts that are out, and physics
// makes the body again when that changes, keeping its velocity (Body): a foot carries weight from the
// step it locks out until the step it starts back, and none on the way. A world that does not attach it
// saves and hashes as it did.
class VehicleParts final : public Sim::WorldService
{
  public:
	static constexpr std::string_view kServiceName = "parts";
	static constexpr std::string_view kSystemName = "parts";

	// Registers Parts, the command and the system with the world, which owns the service. The physics
	// is that world's.
	static VehicleParts &Attach(Sim::SimWorld &world, PhysicsWorld &physics);

	// Defines a kind of vehicle's parts, and the shapes its body has with them out, named
	// "<shape>+<part>+<part>", at start-up, once its own shape is defined. Throws std::invalid_argument
	// naming it, for a name already defined, a shape not defined, no parts, a part with no name or
	// another's, seconds that are not positive and finite, or more than kMaxCarryingParts with shapes;
	// and as PhysicsWorld::DefineShape does.
	void Define(const std::string &name, const PartsDefinition &definition);

	// Every PartsDefinition loaded in the registry.
	void Define(const Sim::DefinitionRegistry &definitions);

	// The parts of a vehicle of that definition, all stowed. A game that starts one with a part out
	// sets its position and its target to 1. Throws std::invalid_argument for one that is not defined.
	Parts Stowed(std::string_view definition) const;

	// Drives a part as DrivePart does, for a game's own rules in the step: why it cannot, or nothing.
	static std::optional<Sim::Reason> Drive(
	    Sim::SimWorld &world, entt::entity vehicle, std::string_view part, double target);

	// Writes nothing: the parts are components.
	void Save(Serialise::BinaryWriter &writer) const override;

	// Refuses parts that are not their definition's, or that are nowhere.
	std::any Prepare(
	    Serialise::BinaryReader &reader, const entt::registry &loaded,
	    std::span<const entt::meta_any> queued, double simSeconds) const override;

	void Commit(std::any &prepared) noexcept override;

  private:
	struct Defined
	{
		PartsDefinition definition;

		// The body's shape for each set of carrying parts out, a bit for each in the definition's
		// order.
		std::vector<std::string> shapes;
	};

	explicit VehicleParts(PhysicsWorld &physics);

	// What keeps the parts from being stepped, or nothing.
	std::optional<std::string> Problem(const Parts &parts) const;

	// The shape of a body with its parts where they are.
	const std::string &ShapeOf(const Parts &parts) const;

	// Whether a dynamic vehicle's part has room for its shapes where the last step left the bodies. A
	// kinematic or a static body is not pushed by what it is in, so it always has.
	bool HasRoom(const entt::registry &registry, entt::entity vehicle, std::string_view shape) const;

	void Step(Sim::SimWorld &world, double fixedStep) const;

	// Whether a step would change nothing.
	bool AtRest(const entt::registry &registry) const;

	PhysicsWorld &m_physics;
	std::map<std::string, Defined, std::less<>> m_defined;
};
} // namespace Jettison::Physics
