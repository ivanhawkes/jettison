#include <jettison/physics/Wheels.h>

#include <glm/geometric.hpp>
#include <glm/gtc/constants.hpp>

#include <algorithm>
#include <cmath>
#include <format>
#include <limits>
#include <memory>
#include <set>
#include <stdexcept>
#include <utility>

#include <jettison/physics/Components.h>
#include <jettison/physics/Flight.h>
#include <jettison/physics/Keepers.h>
#include <jettison/physics/PhysicsWorld.h>
#include <jettison/physics/Shape.h>
#include <jettison/serialise/Binary.h>
#include <jettison/sim/DefinitionRegistry.h>
#include <jettison/sim/Order.h>

namespace Jettison::Physics
{
namespace
{
// The gravity a wheel's WheelDefinition::stands is said for, in metres a second squared.
constexpr double kStandingGravity = 9.81;

// The cosine of how far what a wheel meets may lean from the vehicle's own up, 60 degrees: past it, a
// wall.
constexpr double kLeastUpright = 0.5;

// Each wheel's hold on the ground disturbs the others', so they are worked out in turn this many times
// over: once lets a rover parked across a slope creep 8 cm in 10 s, and four times do not.
constexpr int kPasses = 8;

// With nothing asked of it and slower than this, in metres and in radians a second, on enough wheels to
// stand on, a vehicle stops dead. Touching nothing in Jolt, it is put to sleep for an instant every
// half second it stands, which stops it at a time a save does not hold: still already, it loads to the
// same bits.
constexpr double kStill = 0.01;
constexpr std::size_t kStandingWheels = 3;


// The angular frequency of a wheel's spring, in radians a second.
double RateOf(const WheelDefinition &wheel)
{
	return wheel.frequency * glm::two_pi<double>();
}


// A demand, held to [-1, 1]; one that is not a number asks for nothing.
double Demand(float value)
{
	return std::isfinite(value) ? std::clamp(double{value}, -1.0, 1.0) : 0.0;
}


// What a wheel at a mount in the frame stands on, if it stands on anything.
std::optional<CastHit> Under(
    const entt::registry &registry, const PhysicsWorld &physics, entt::entity vehicle,
    const glm::dvec3 &mount, const glm::dvec3 &up, double reach)
{
	const auto &body = registry.get<Body>(vehicle);
	const std::optional<CastHit> hit = physics.CastRay(
	    Sim::FrameOf(registry, vehicle), mount, -up, reach,
	    {.ignore = vehicle,
	     .layer = body.layer,
	     .localFrame = std::string{LocalFrameOf(registry, vehicle)},
	     .group = body.group});
	if (!hit || glm::dot(glm::dvec3{hit->normal}, up) < kLeastUpright)
		return std::nullopt;
	return hit;
}


// The share of its grip a tyre has on what a ray met.
double GripOn(
    const entt::registry &registry, const PhysicsWorld &physics, const TyreDefinition &tyre,
    const CastHit &hit)
{
	const ShapeDefinition *shape = physics.FindShapeDefinition(registry.get<Body>(hit.entity).shape);
	if (shape == nullptr)
		return 1.0;
	const auto found = std::ranges::find(
	    tyre.surfaces, SurfaceOf(*shape, hit.part, hit.surface), &SurfaceGrip::surface);
	return found == tyre.surfaces.end() ? 1.0 : found->grip;
}


// Whether a vehicle has all that is stepped. One that is not dynamic, as one docked or on rails, stands
// by what holds it.
bool Goes(const entt::registry &registry, entt::entity vehicle)
{
	const auto *body = registry.try_get<Body>(vehicle);
	return body != nullptr && body->kind == BodyKind::Dynamic &&
	       registry.all_of<Sim::Transform, Velocity>(vehicle) &&
	       Sim::FrameOf(registry, vehicle) != Sim::kNoFrame;
}


bool AtLeast(double value, double least)
{
	return std::isfinite(value) && value >= least;
}


bool Positive(double value)
{
	return std::isfinite(value) && value > 0.0;
}


// The first thing wrong with one wheel, but for its tyre, or nothing.
std::string_view Problem(const WheelDefinition &wheel)
{
	if (!std::isfinite(wheel.mount.x) || !std::isfinite(wheel.mount.y) || !std::isfinite(wheel.mount.z))
		return "its mount is nowhere";
	if (!Positive(wheel.radius) || !Positive(wheel.width))
		return "its radius or its width is not more than 0";
	if (!AtLeast(wheel.stands, wheel.radius))
		return "its mount stands lower than its axle";
	if (!Positive(wheel.frequency) || wheel.frequency > kMostFrequency)
		return "its spring's frequency is not from 0 to 6";
	if (!AtLeast(wheel.damping, 0.0) || wheel.damping > kMostDamping)
		return "its damping is not from 0 to 1";
	if (!(std::abs(wheel.steer) <= 1.0))
		return "its steer is not from -1 to 1";
	if (!AtLeast(wheel.drive, 0.0) || !AtLeast(wheel.brake, 0.0) || !AtLeast(wheel.handbrake, 0.0))
		return "its share of the drive or the brakes is less than 0";
	return {};
}


// And with the rest of a vehicle.
std::string_view Problem(const WheelsDefinition &definition)
{
	if (!Positive(definition.chassis.x) || !Positive(definition.chassis.y) ||
	    !Positive(definition.chassis.z))
		return "its chassis has a side that is not more than 0";
	if (!Positive(definition.carries) || definition.carries > 1.0)
		return "its wheels carry no share of it, or more than all";
	if (!AtLeast(definition.topSpeed, 0.0))
		return "its top speed is less than 0";
	double before = -1.0;
	for (const DriveForce &at : definition.drive)
	{
		if (!AtLeast(at.speed, 0.0) || at.speed <= before)
			return "its drive's speeds do not rise from 0";
		if (!AtLeast(at.force, 0.0))
			return "its drive has a force less than 0";
		before = at.speed;
	}
	if (!AtLeast(definition.reverse, 0.0) || !AtLeast(definition.brake, 0.0) ||
	    !AtLeast(definition.handbrake, 0.0))
		return "its reverse or its brakes have a force less than 0";
	const SteeringDefinition &steering = definition.steering;
	if (!AtLeast(steering.lock, 0.0) || !Positive(steering.cornering))
		return "its steering's lock is less than 0, or its cornering not more";
	if (!Positive(steering.lockSeconds) || !Positive(steering.centreSeconds))
		return "its steering takes no time";
	if (definition.wheels.empty())
		return "it has no wheels";
	return {};
}
} // namespace


ChassisMotion::ChassisMotion(
    double mass, const glm::dvec3 &halfExtents, const glm::dquat &orientation, const glm::dvec3 &linear,
    const glm::dvec3 &angular)
    : m_mass{mass}, m_orientation{orientation}, m_linear{linear}, m_angular{angular}
{
	const glm::dvec3 square = halfExtents * halfExtents;
	m_inertia = mass / 3.0 * glm::dvec3{square.y + square.z, square.x + square.z, square.x + square.y};
}


glm::dvec3 ChassisMotion::At(const glm::dvec3 &arm) const
{
	return m_linear + glm::cross(m_angular, arm);
}


void ChassisMotion::Push(const glm::dvec3 &arm, const glm::dvec3 &impulse)
{
	m_linear += impulse / m_mass;
	m_angular += Turned(glm::cross(arm, impulse));
}


double ChassisMotion::Heft(const glm::dvec3 &arm, const glm::dvec3 &direction) const
{
	const glm::dvec3 lever = glm::cross(arm, direction);
	return 1.0 / (1.0 / m_mass + glm::dot(lever, Turned(lever)));
}


glm::dvec3 ChassisMotion::Turned(const glm::dvec3 &moment) const
{
	return m_orientation * (glm::conjugate(m_orientation) * moment / m_inertia);
}


double ReachOf(const WheelDefinition &wheel)
{
	const double rate = RateOf(wheel);
	return wheel.stands + kStandingGravity / (rate * rate);
}


std::optional<WheelContact> MeetGround(
    const entt::registry &registry, const PhysicsWorld &physics, entt::entity vehicle,
    const glm::dquat &orientation, const WheelDefinition &wheel, const TyreDefinition &tyre,
    double carries, const glm::dvec3 &heading, const ChassisMotion &motion, double fixedStep)
{
	const glm::dvec3 up = orientation * glm::dvec3{0.0, 1.0, 0.0};
	const glm::dvec3 &position = registry.get<Sim::Transform>(vehicle).position;
	const double reach = ReachOf(wheel);
	const std::optional<CastHit> hit =
	    Under(registry, physics, vehicle, position + orientation * wheel.mount, up, reach);
	if (!hit)
		return std::nullopt;
	const double rate = RateOf(wheel);
	const double stiffness = carries * rate * rate;
	const double damping = 2.0 * wheel.damping * carries * rate;
	WheelContact contact;
	contact.arm = hit->point - position;
	contact.normal = glm::normalize(glm::dvec3{hit->normal});
	const double push = stiffness * (reach - hit->distance) -
	                    damping * glm::dot(motion.At(contact.arm), contact.normal);
	contact.load = std::max(push, 0.0) * fixedStep;
	contact.side = glm::normalize(glm::cross(heading, contact.normal));
	contact.ahead = glm::cross(contact.normal, contact.side);
	const double grip = GripOn(registry, physics, tyre, *hit);
	contact.along = tyre.along * grip;
	contact.across = tyre.across * grip;
	return contact;
}


void ShareOut(
    std::span<WheelContact> contacts, std::span<const WheelDefinition> wheels,
    double WheelDefinition::*share, double impulse)
{
	// By the load on each: shared alike, braking took all the grip of a rover's rear pair, which it
	// lightens, and spun it out of a turn.
	double all = 0.0;
	for (const WheelContact &contact : contacts)
		all += wheels[contact.wheel].*share * contact.load;
	const double each = all > 0.0 ? impulse / all : 0.0;
	for (WheelContact &contact : contacts)
		if (const double own = wheels[contact.wheel].*share; own > 0.0)
			contact.asked = each * (own * contact.load);
}


void Grip(ChassisMotion &motion, std::span<const WheelContact> contacts)
{
	struct Hold
	{
		// The most it holds sideways with, and what it does.
		double most{0.0};
		double held{0.0};
	};
	std::vector<Hold> holds;
	holds.reserve(contacts.size());
	for (const WheelContact &contact : contacts)
	{
		const double grip = contact.along * contact.load;
		const double along = std::clamp(contact.asked, -grip, grip);
		holds.push_back({contact.across / contact.along * std::sqrt(grip * grip - along * along)});
		motion.Push(contact.arm, contact.ahead * along);
	}
	for (int pass = 0; pass < kPasses; ++pass)
		for (std::size_t index = 0; index < contacts.size(); ++index)
		{
			const WheelContact &contact = contacts[index];
			Hold &hold = holds[index];
			const double slip = glm::dot(motion.At(contact.arm), contact.side);
			const double held = std::clamp(
			    hold.held - slip * motion.Heft(contact.arm, contact.side), -hold.most, hold.most);
			motion.Push(contact.arm, contact.side * (held - hold.held));
			hold.held = held;
		}
}


double ForceAt(std::span<const DriveForce> drive, double speed)
{
	if (drive.empty())
		return 0.0;
	const auto next = std::ranges::upper_bound(drive, speed, {}, &DriveForce::speed);
	if (next == drive.begin())
		return next->force;
	const DriveForce &before = *std::prev(next);
	if (next == drive.end())
		return before.force;
	return std::lerp(before.force, next->force, (speed - before.speed) / (next->speed - before.speed));
}


double SteerOf(const WheelsDefinition &definition, double demand, double speed)
{
	const auto [front, rear] = std::ranges::minmax(
	    definition.wheels, {}, [](const WheelDefinition &wheel) { return wheel.mount.z; });
	const double turned = front.steer - rear.steer;

	// The distance along it that one turned and one not would be apart to turn it so.
	const double wheelbase = turned != 0.0 ? std::abs((rear.mount.z - front.mount.z) / turned) : 0.0;
	const SteeringDefinition &steering = definition.steering;
	const double pull = steering.cornering * wheelbase;
	const double squared = speed * speed;

	// Wheels that all turn alike turn it nowhere, so nothing lessens them.
	const bool full = turned == 0.0 || squared * steering.lock <= pull;
	return demand * (full ? steering.lock : pull / squared);
}


float EaseSteer(const SteeringDefinition &steering, float from, float asked, float seconds)
{
	const float goal = from * asked < 0.0f ? 0.0f : asked;
	const bool centring = std::abs(goal) < std::abs(from);
	const float reach = seconds / (centring ? steering.centreSeconds : steering.lockSeconds);
	return std::abs(goal - from) <= reach ? goal : from + std::copysign(reach, goal - from);
}


WheeledVehicles::WheeledVehicles(PhysicsWorld &physics) : m_physics{physics}
{
}


WheeledVehicles &WheeledVehicles::Attach(Sim::SimWorld &world, PhysicsWorld &physics)
{
	RegisterTypes();
	std::unique_ptr<WheeledVehicles> owned{new WheeledVehicles{physics}};
	WheeledVehicles &wheels = *owned;
	world.AddService(std::string{kServiceName}, std::move(owned));
	world.RegisterComponent<Wheels>();
	world.ShowInSnapshots<WheelsShown>();
	const Sim::Quiet quiet{
	    .next = [](const Sim::SimWorld &target)
	    {
		    return target.Registry().view<const Wheels>().empty()
		               ? std::numeric_limits<std::uint64_t>::max()
		               : target.Clock().Step();
	    }};
	Ecs::SystemDescription step{
	    std::string{kSystemName},
	    Ecs::TickPhase::Simulation,
	    Ecs::Access::Of<Sim::InFrame, LocalFrame, Wheels, Body, FlightControls, Stopped>()
	        .Writing<Sim::Transform, Velocity, WheelsShown>(),
	    {std::string{kFlightSystemName}},
	    [&wheels, &world](entt::registry &registry, double fixedStep)
	    { wheels.Step(registry, world.Clock().Now(), fixedStep); }};
	step.before = {std::string{PhysicsWorld::kSystemName}};
	world.RegisterSystem(std::move(step), quiet);
	world.RegisterSystem(
	    {std::string{kShownSystemName},
	     Ecs::TickPhase::Simulation,
	     Ecs::Access::Of<
	         Sim::InFrame, LocalFrame, Wheels, Body, FlightControls, Sim::Transform, Velocity>()
	         .Writing<WheelsShown>(),
	     {std::string{PhysicsWorld::kSystemName}},
	     [&wheels](entt::registry &registry, double /*fixedStep*/) { wheels.Show(registry); }},
	    quiet);
	return wheels;
}


void WheeledVehicles::Define(const std::string &name, const TyreDefinition &definition)
{
	const auto refuse = [&](std::string_view problem)
	{ throw std::invalid_argument{std::format("Physics: tyre '{}': {}", name, problem)}; };
	if (m_tyres.contains(name))
		refuse("already defined");
	if (!Positive(definition.along) || !Positive(definition.across))
		refuse("its grip is not more than 0");
	std::set<std::string_view> surfaces;
	for (const SurfaceGrip &on : definition.surfaces)
	{
		if (on.surface.empty() || !surfaces.insert(on.surface).second)
			refuse(std::format("'{}' is no surface, or one it has already", on.surface));
		if (!Positive(on.grip))
			refuse(std::format("its grip on '{}' is not more than 0", on.surface));
	}
	m_tyres.emplace(name, definition);
}


void WheeledVehicles::Define(const std::string &name, const WheelsDefinition &definition)
{
	const auto refuse = [&](std::string_view problem)
	{ throw std::invalid_argument{std::format("Physics: wheels '{}': {}", name, problem)}; };
	if (m_kinds.contains(name))
		refuse("already defined");
	if (const std::string_view problem = Problem(definition); !problem.empty())
		refuse(problem);
	for (std::size_t index = 0; index < definition.wheels.size(); ++index)
	{
		const WheelDefinition &wheel = definition.wheels[index];
		if (const std::string_view problem = Problem(wheel); !problem.empty())
			refuse(std::format("wheel {}: {}", index, problem));
		if (!m_tyres.contains(wheel.tyre))
			refuse(std::format("wheel {}: tyre '{}' is not defined", index, wheel.tyre));
	}
	m_kinds.emplace(name, definition);
}


void WheeledVehicles::Define(const Sim::DefinitionRegistry &definitions)
{
	for (const std::string &name : definitions.Names<TyreDefinition>())
		Define(name, *definitions.Find<TyreDefinition>(name));
	for (const std::string &name : definitions.Names<WheelsDefinition>())
		Define(name, *definitions.Find<WheelsDefinition>(name));
}


const WheelsDefinition *WheeledVehicles::Find(std::string_view name) const
{
	const auto found = m_kinds.find(name);
	return found == m_kinds.end() ? nullptr : &found->second;
}


const WheelsDefinition &WheeledVehicles::KindOf(
    const entt::registry &registry, entt::entity vehicle) const
{
	const std::string &name = registry.get<Wheels>(vehicle).definition;
	const WheelsDefinition *kind = Find(name);
	if (kind == nullptr)
		throw std::invalid_argument{std::format(
		    "Physics: {} goes on wheels '{}', which are not defined", Sim::Describe(vehicle), name)};
	return *kind;
}


void WheeledVehicles::Step(entt::registry &registry, double simSeconds, double fixedStep) const
{
	const std::vector<entt::entity> vehicles = Sim::InEntityOrder<Wheels>(registry);
	for (const entt::entity vehicle : vehicles)
		KindOf(registry, vehicle);
	for (const entt::entity vehicle : vehicles)
	{
		registry.get_or_emplace<WheelsShown>(vehicle).effort = 0.0f;
		if (Goes(registry, vehicle) && !registry.all_of<Stopped>(vehicle))
			StepVehicle(registry, vehicle, simSeconds, fixedStep);
	}
}


// shortcut: what a wheel stands on is taken as still and is not pushed back; give a contact its body's
// velocity, and the body the opposite push, when a game drives over what moves.
void WheeledVehicles::StepVehicle(
    entt::registry &registry, entt::entity vehicle, double simSeconds, double fixedStep) const
{
	const WheelsDefinition &kind = KindOf(registry, vehicle);
	auto &transform = registry.get<Sim::Transform>(vehicle);
	auto &velocity = registry.get<Velocity>(vehicle);
	const auto *flown = registry.try_get<FlightControls>(vehicle);
	const FlightControls controls = flown != nullptr ? *flown : FlightControls{};
	const double mass = double{registry.get<Body>(vehicle).mass};
	const glm::dvec3 chassis{kind.chassis};
	const glm::dquat orientation = glm::normalize(transform.orientation);

	// Physics makes a loaded body's rotation of unit length again, which may move its last bit from the
	// unbroken world's. Written here, it is made so in both.
	transform.orientation = orientation;
	const glm::dvec3 forward = orientation * glm::dvec3{0.0, 0.0, -1.0};
	const glm::dvec3 right = orientation * glm::dvec3{1.0, 0.0, 0.0};
	const double speed = glm::dot(glm::dvec3{velocity.linear}, forward);
	const double turned = SteerOf(kind, Demand(controls.angular.y), speed);
	const ChassisMotion before{
	    mass, chassis, orientation, glm::dvec3{velocity.linear}, glm::dvec3{velocity.angular}};
	const double carries = mass * kind.carries / static_cast<double>(kind.wheels.size());
	std::vector<WheelContact> contacts;
	contacts.reserve(kind.wheels.size());
	for (std::size_t index = 0; index < kind.wheels.size(); ++index)
	{
		const WheelDefinition &wheel = kind.wheels[index];
		const TyreDefinition &tyre = m_tyres.find(wheel.tyre)->second;
		std::optional<WheelContact> contact = MeetGround(
		    registry, m_physics, vehicle, orientation, wheel, tyre, carries,
		    forward - right * (wheel.steer * turned), before, fixedStep);
		if (!contact)
			continue;
		contact->wheel = index;
		contacts.push_back(*contact);
	}
	if (contacts.empty())
		return;

	// What gravity is about to add is held against too, or a vehicle parked on a slope would creep by a
	// step's fall every step.
	const glm::dvec3 fall =
	    m_physics.Gravity(Sim::FrameOf(registry, vehicle), transform.position, simSeconds) * fixedStep;
	ChassisMotion motion{
	    mass, chassis, orientation, glm::dvec3{velocity.linear} + fall, glm::dvec3{velocity.angular}};
	for (const WheelContact &contact : contacts)
		motion.Push(contact.arm, contact.normal * contact.load);

	const double demand = -Demand(controls.linear.z);
	const double going = glm::dot(motion.Linear(), forward);
	const double change = demand * kind.topSpeed - going;

	// Driven faster the way it goes, and braked otherwise.
	const bool driven = demand * change > 0.0 && demand * speed >= 0.0;
	const double driving = demand < 0.0 ? kind.reverse : ForceAt(kind.drive, speed);
	const double most = (driven ? driving : kind.brake) / mass * fixedStep;
	const double given = std::clamp(change, -most, most);
	ShareOut(
	    contacts, kind.wheels, driven ? &WheelDefinition::drive : &WheelDefinition::brake,
	    given * mass);
	if (driven && most > 0.0)
		registry.get<WheelsShown>(vehicle).effort = static_cast<float>(std::abs(given) / most);
	if (const double held = std::max(-Demand(controls.linear.y), 0.0); held > 0.0)
	{
		const double hold = held * kind.handbrake / mass * fixedStep;
		ShareOut(
		    contacts, kind.wheels, &WheelDefinition::handbrake, std::clamp(-going, -hold, hold) * mass);
	}
	Grip(motion, contacts);
	if (demand == 0.0 && contacts.size() >= kStandingWheels && glm::length(motion.Linear()) < kStill &&
	    glm::length(motion.Angular()) < kStill)
	{
		velocity = {glm::vec3{-fall}, glm::vec3{0.0f}};
		return;
	}
	velocity.linear = glm::vec3{motion.Linear() - fall};
	velocity.angular = glm::vec3{motion.Angular()};
}


void WheeledVehicles::Show(entt::registry &registry) const
{
	for (const entt::entity vehicle : Sim::InEntityOrder<Wheels>(registry))
	{
		if (!Goes(registry, vehicle))
			continue;
		const WheelsDefinition &kind = KindOf(registry, vehicle);
		const auto &transform = registry.get<Sim::Transform>(vehicle);
		const auto &velocity = registry.get<Velocity>(vehicle);
		const glm::dvec3 up = transform.orientation * glm::dvec3{0.0, 1.0, 0.0};
		const glm::dvec3 forward = transform.orientation * glm::dvec3{0.0, 0.0, -1.0};
		const glm::dvec3 right = transform.orientation * glm::dvec3{1.0, 0.0, 0.0};
		const auto *controls = registry.try_get<FlightControls>(vehicle);
		auto &shown = registry.get_or_emplace<WheelsShown>(vehicle);
		const double speed = glm::dot(glm::dvec3{velocity.linear}, forward);
		shown.speed = static_cast<float>(speed);
		const double turned =
		    controls != nullptr ? SteerOf(kind, Demand(controls->angular.y), speed) : 0.0;
		shown.wheels.resize(kind.wheels.size());
		for (std::size_t index = 0; index < kind.wheels.size(); ++index)
		{
			const WheelDefinition &wheel = kind.wheels[index];
			const glm::dvec3 arm = transform.orientation * wheel.mount;
			const double reach = ReachOf(wheel);
			const std::optional<CastHit> hit =
			    Under(registry, m_physics, vehicle, transform.position + arm, up, reach);
			const double steer = std::atan(wheel.steer * turned);
			const glm::dvec3 ahead = forward * std::cos(steer) - right * std::sin(steer);
			const glm::dvec3 moving =
			    glm::dvec3{velocity.linear} + glm::cross(glm::dvec3{velocity.angular}, arm);
			shown.wheels[index] = {
			    static_cast<float>((hit ? hit->distance : reach) - wheel.radius),
			    static_cast<float>(steer), static_cast<float>(glm::dot(moving, ahead) / wheel.radius)};
		}
	}
}


void WheeledVehicles::Save(Serialise::BinaryWriter & /*writer*/) const
{
}


std::any WheeledVehicles::Prepare(
    Serialise::BinaryReader &reader, const entt::registry &loaded,
    std::span<const entt::meta_any> /*queued*/, double /*simSeconds*/) const
{
	for (const entt::entity vehicle : Sim::InEntityOrder<Wheels>(loaded))
		if (const std::string &name = loaded.get<Wheels>(vehicle).definition; Find(name) == nullptr)
			reader.Fail(
			    std::format(
			        "{} goes on wheels '{}', which are not defined", Sim::Describe(vehicle), name));
	return {};
}


void WheeledVehicles::Commit(std::any & /*prepared*/) noexcept
{
}
} // namespace Jettison::Physics
