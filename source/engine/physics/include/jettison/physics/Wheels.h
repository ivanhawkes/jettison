#pragma once

#include <entt/entt.hpp>
#include <glm/gtc/quaternion.hpp>
#include <glm/vec3.hpp>

#include <any>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include <jettison/sim/SimWorld.h>
#include <jettison/sim/Snapshot.h>

namespace Jettison::Sim
{
class DefinitionRegistry;
}

namespace Jettison::Physics
{
class PhysicsWorld;

// Vehicles on wheels (docs/physics.md, "Vehicles on wheels"): a ray down from the chassis at each
// wheel, a spring that carries the chassis and a grip on the ground, worked out from nothing each step.
// A vehicle is a definition; WheeledVehicles steps those a world has. The free functions are its parts,
// for a game that steps its own.

// What a tyre is worth on one surface, by the name a shape gives it (ShapeDefinition::surface): the
// share of the tyre's grip it has there.
struct SurfaceGrip
{
	std::string surface;
	double grip{1.0};
};

// A tyre: the most it pulls along the ground the way it rolls, and across it, as shares of the load on
// it, and what the surfaces that are not as good as its best leave of that. One it does not name leaves
// all. defs/tyres/<name>.yaml. Registered with Reflect as "Physics.TyreDefinition", every field Saved,
// by RegisterTypes, as the definitions below are.
struct TyreDefinition
{
	double along{0.9};
	double across{0.9};
	std::vector<SurfaceGrip> surfaces{};
};

struct WheelDefinition
{
	// Where it meets the chassis, from the chassis's middle in its axes, in metres: ahead is -Z.
	glm::dvec3 mount{0.0};

	// In metres.
	double radius{0.0};
	double width{0.0};

	// How high its mount is over level ground as the vehicle stands there under 9.81 m/s². Its spring
	// then reaches as far below that as such a load sinks it.
	double stands{0.0};

	// Its spring: how often a second it bounces its share of the chassis, and its damper, as a share of
	// what would stop it bouncing at all.
	double frequency{0.0};
	double damping{0.0};

	// A TyreDefinition's name.
	std::string tyre;

	// How far it turns as the vehicle steers, as a share of the steering's lock: 1 all of it, 0 not at
	// all, less than 0 the other way, as a rear wheel does.
	double steer{0.0};

	// Its share of the drive, of the brakes and of the handbrake, against the other wheels': each is
	// given out by this and by the load on the wheel. 0 for none.
	double drive{0.0};
	double brake{1.0};
	double handbrake{0.0};
};

// The drive's force in newtons at a speed in metres a second.
struct DriveForce
{
	double speed{0.0};
	double force{0.0};
};

struct SteeringDefinition
{
	// The tangent of the furthest a wheel turns: the distance between the axles over it is the radius
	// of the tightest circle.
	double lock{0.0};

	// The most a full turn pulls sideways, in metres a second squared: the faster it goes, the less it
	// steers, so a full turn asks for no more than this.
	double cornering{1.0};

	// How long the steer takes from centre to full lock, and back, in seconds (EaseSteer).
	float lockSeconds{1.0f};
	float centreSeconds{1.0f};
};

// A kind of vehicle on wheels, or of trailer. Forces are in newtons, all the wheels' together.
// defs/wheels/<name>.yaml. Its mass is its Body's.
struct WheelsDefinition
{
	// Half the sides of the box its mass is spread over, in metres, about the body's origin.
	glm::vec3 chassis{0.0f};

	// The share of its mass its wheels carry: less than all of a trailer's, whose hitch has the rest.
	double carries{1.0};

	// What a full demand drives it at, ahead or astern, in metres a second, and the drive's force ahead
	// by speed, straight between those given and level past either end; and astern.
	double topSpeed{0.0};
	std::vector<DriveForce> drive{};
	double reverse{0.0};

	// Full on whenever it is asked to go slower than it does or the other way, or for nothing.
	double brake{0.0};
	double handbrake{0.0};
	SteeringDefinition steering{};
	std::vector<WheelDefinition> wheels{};
};

inline constexpr std::uint32_t kTyresVersion = 1;
inline constexpr std::string_view kTyresDirectory = "defs/tyres";
inline constexpr std::uint32_t kWheelsVersion = 1;
inline constexpr std::string_view kWheelsDirectory = "defs/wheels";

// The quickest spring a wheel may have, in bounces a second, and its hardest damper: stiffer, and a
// step of a sixtieth of a second overshoots, and throws the vehicle.
inline constexpr double kMostFrequency = 6.0;
inline constexpr double kMostDamping = 1.0;

// What a vehicle goes on, by its WheelsDefinition's name. Its FlightControls drive it, where it has
// any: linear.z ahead (less than 0) and astern, angular.y to the left, and linear.y less than 0 the
// handbrake. Registered with Reflect, its field Saved, by RegisterTypes.
struct Wheels
{
	std::string definition;

	bool operator==(const Wheels &) const = default;
};

// What one wheel shows: how far its axle is below its mount, in metres, by its spring; its angle about
// the chassis's up, left positive; and how fast it turns to roll over the ground it covers, in radians
// a second, ahead positive. A wheel here is a ray with no spin of its own, so it never locks or spins.
struct WheelShown
{
	float drop{0.0f};
	float steer{0.0f};
	float turning{0.0f};

	bool operator==(const WheelShown &) const = default;
};

// What a vehicle on wheels shows, for its model and its engine's sound: each wheel, in its definition's
// order; how fast it goes along its own way, in metres a second, astern less than 0; and what its
// engine does, from 0 to 1, as a share of the drive's force at its speed, 0 as it brakes or rolls. Not
// state: made each step from where the vehicle is, neither saved nor hashed. Shown in snapshots.
struct WheelsShown
{
	std::vector<WheelShown> wheels;
	float speed{0.0f};
	float effort{0.0f};

	bool operator==(const WheelsShown &) const = default;
};

// A chassis's motion as its wheels push it: its inertia is a box's of uniform density, as physics has a
// box shape's. In doubles, about its middle.
class ChassisMotion
{
  public:
	ChassisMotion(
	    double mass, const glm::dvec3 &halfExtents, const glm::dquat &orientation,
	    const glm::dvec3 &linear, const glm::dvec3 &angular);

	// Its velocity at an arm from its middle.
	glm::dvec3 At(const glm::dvec3 &arm) const;

	void Push(const glm::dvec3 &arm, const glm::dvec3 &impulse);

	// The impulse there, along the direction, that changes the speed there by a metre a second.
	double Heft(const glm::dvec3 &arm, const glm::dvec3 &direction) const;

	const glm::dvec3 &Linear() const
	{
		return m_linear;
	}


	const glm::dvec3 &Angular() const
	{
		return m_angular;
	}

  private:
	glm::dvec3 Turned(const glm::dvec3 &moment) const;

	double m_mass;
	glm::dquat m_orientation;
	glm::dvec3 m_linear;
	glm::dvec3 m_angular;
	glm::dvec3 m_inertia{0.0};
};

// A wheel on the ground for a step. Impulses are in newton seconds.
struct WheelContact
{
	// Which of the vehicle's.
	std::size_t wheel{0};

	// From the chassis's middle.
	glm::dvec3 arm{0.0};
	glm::dvec3 normal{0.0};

	// Along the ground: the way it rolls, and to its right.
	glm::dvec3 ahead{0.0};
	glm::dvec3 side{0.0};

	// What it presses the ground with, and the shares of that it grips with, on what it stands on.
	double load{0.0};
	double along{0.0};
	double across{0.0};

	// What the drive and the brakes ask it to push along its way with (ShareOut).
	double asked{0.0};
};

// How far below its mount a wheel's spring lets it reach the ground, in metres.
double ReachOf(const WheelDefinition &wheel);

// One wheel's ray and spring: where the wheel, pointing along the heading, meets the ground, or nothing
// for one over none or against what leans past 60 degrees from the vehicle's up. Its spring carries
// that many kilograms of the chassis, which moves as the motion says, over the step. The ray meets what
// the vehicle's Body would. What it stands on is taken for still, and is not pushed back.
std::optional<WheelContact> MeetGround(
    const entt::registry &registry, const PhysicsWorld &physics, entt::entity vehicle,
    const glm::dquat &orientation, const WheelDefinition &wheel, const TyreDefinition &tyre,
    double carries, const glm::dvec3 &heading, const ChassisMotion &motion, double fixedStep);

// The drive that shares power out: gives the impulse out among the wheels on the ground, by each one's
// load and its share (WheelDefinition::drive, brake or handbrake), in place of what they were asked. A
// wheel with no share is left as it was.
void ShareOut(
    std::span<WheelContact> contacts, std::span<const WheelDefinition> wheels,
    double WheelDefinition::*share, double impulse);

// The grip: has each wheel push the chassis along its way by what is asked of it, and hold it from
// sliding sideways with what its grip has left.
void Grip(ChassisMotion &motion, std::span<const WheelContact> contacts);

// The drive's force ahead at a speed.
double ForceAt(std::span<const DriveForce> drive, double speed);

// The tangent of a wheel's angle, left positive, whose steer is 1, for a demand from -1 to 1 at a
// speed.
double SteerOf(const WheelsDefinition &definition, double demand, double speed);

// The steer after the seconds given, from where it is towards what is asked, each from -1 to 1: away
// from centre and back to it at the definition's rates, whatever asks. It comes to exactly what is
// asked, and asked for the other side it stops at centre on the way. For what sends the controls, so
// the simulation holds nothing of it.
float EaseSteer(const SteeringDefinition &steering, float from, float asked, float seconds);

// Steps vehicles on wheels in the simulation's fixed step, as the system "wheels" (kSystemName),
// between "flight" and "physics": changes each one's Velocity, and its Transform's rounding, by what
// its wheels do. A vehicle is a dynamic Body with Wheels and a Velocity, and no Handling, or the flight
// model flies it too. After physics, "wheels.shown" writes its WheelsShown. Nothing is kept from step
// to step, so a load carries on as the world saved. A world that does not attach it saves and hashes as
// it did.
class WheeledVehicles final : public Sim::WorldService
{
  public:
	static constexpr std::string_view kServiceName = "wheels";
	static constexpr std::string_view kSystemName = "wheels";
	static constexpr std::string_view kShownSystemName = "wheels.shown";

	// Registers Wheels and the systems with the world, which owns the service, and shows WheelsShown in
	// the snapshots. The physics is that world's.
	static WheeledVehicles &Attach(Sim::SimWorld &world, PhysicsWorld &physics);

	// Define a tyre, and a kind of vehicle on tyres defined before it, at start-up. Throw
	// std::invalid_argument naming it and what is wrong with it, for a name already defined or a value
	// no vehicle could go on.
	void Define(const std::string &name, const TyreDefinition &definition);
	void Define(const std::string &name, const WheelsDefinition &definition);

	// Every one the registry has loaded.
	void Define(const Sim::DefinitionRegistry &definitions);

	// The kind of that name, or null.
	const WheelsDefinition *Find(std::string_view name) const;

	// Writes nothing: nothing is kept.
	void Save(Serialise::BinaryWriter &writer) const override;

	// Refuses a vehicle of a kind that is not defined.
	std::any Prepare(
	    Serialise::BinaryReader &reader, const entt::registry &loaded,
	    std::span<const entt::meta_any> queued, double simSeconds) const override;

	void Commit(std::any &prepared) noexcept override;

  private:
	explicit WheeledVehicles(PhysicsWorld &physics);

	// The vehicle's kind. Throws std::invalid_argument naming the vehicle for one that is not defined.
	const WheelsDefinition &KindOf(const entt::registry &registry, entt::entity vehicle) const;

	void Step(entt::registry &registry, double simSeconds, double fixedStep) const;

	void StepVehicle(
	    entt::registry &registry, entt::entity vehicle, double simSeconds, double fixedStep) const;

	void Show(entt::registry &registry) const;

	PhysicsWorld &m_physics;
	std::map<std::string, TyreDefinition, std::less<>> m_tyres;
	std::map<std::string, WheelsDefinition, std::less<>> m_kinds;
};
} // namespace Jettison::Physics
