#include <jettison/ai/Steering.h>

#include <jettison/ai/Types.h>
#include <jettison/math/Vector.h>
#include <jettison/physics/Components.h>
#include <jettison/physics/Flight.h>
#include <jettison/physics/Parts.h>
#include <jettison/physics/PhysicsWorld.h>
#include <jettison/profile/Profile.h>
#include <jettison/sim/Order.h>
#include <jettison/sim/SimWorld.h>
#include <jettison/sim/Snapshot.h>
#include <jettison/spatial/FrameIndices.h>

#include <glm/geometric.hpp>
#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
#include <memory>
#include <optional>
#include <utility>

namespace Jettison::Ai
{
namespace
{
// Within the last metres of an arrival, or of an obstacle's clearance, the speed is no more than
// the distance over this: an approach that slows as it nears, where √(2ad) alone, its slope
// unbounded at the end, would be overshot a step at a time.
constexpr double kSettleSeconds = 1.0;

// The soonest an avoidance plans to have made up its shortfall by, so a threat already at hand is
// turned from fast but not at an unbounded speed.
constexpr double kSoonestSeconds = 0.5;

// The share of a vehicle's weakest thruster it brakes with, and of its angular acceleration it stops
// a turn with: the rest is for turning and avoiding while it does.
constexpr double kBrakingShare = 0.5;
constexpr double kTurnShare = 0.5;

// Below this speed a vehicle holds its heading rather than turn to a velocity that is mostly the
// last few centimetres of an arrival.
constexpr double kFacingSpeed = 1.0;

// How much further than its target a vehicle kept clear by its shape may meet something, in metres, and
// still be going to its target rather than into what it meets: a landing's target hovers a little
// above the deck.
constexpr double kShapeSlack = 0.5;

// The least braking a vehicle's reach for what it meets is reckoned with, in metres a second squared,
// so one with no thrusters looks a long way ahead rather than without end.
constexpr double kLeastBraking = 0.1;

// How many times Brake holds the velocity to each obstacle's limit in turn and then to its speed, each
// pass undoing less of what the one before did. In the steering suite's gathering sixteen leave at
// most 5 mm/s over a limit, where four left 0.65 m/s and took eighty velocities that could meet every
// limit for ones that could not (measured 2026-12-10); a pass past the first runs only for a vehicle
// the first left over a limit.
constexpr int kBrakingPasses = 16;

// How much faster than its limit a velocity may close on an obstacle, in metres a second, and still
// be taken as within it: twenty times what the passes leave over in the steering suite's gathering,
// against the metres a second of limits that cannot all be met.
constexpr double kBrakingSlack = 0.1;


// A direction square to the vector, chosen by the vector alone: crossed with the axis least along
// it, so the vector reversed gives the direction reversed.
glm::dvec3 Square(const glm::dvec3 &vector)
{
	const glm::dvec3 size = glm::abs(vector);
	glm::dvec3 axis{0.0};
	if (size.x <= size.y && size.x <= size.z)
		axis.x = 1.0;
	else if (size.y <= size.z)
		axis.y = 1.0;
	else
		axis.z = 1.0;
	return glm::normalize(glm::cross(vector, axis));
}


// The speed to close with what is the gap away at, stopping as it closes: √(2ad), and within the
// last metres the gap over kSettleSeconds. A gap that is negative, within, is backed out of at
// that rate.
double ClosingSpeed(double gap, double acceleration)
{
	if (gap <= 0.0)
		return gap / kSettleSeconds;
	return std::min(std::sqrt(2.0 * acceleration * gap), gap / kSettleSeconds);
}


// A capability, none if it is not a positive number, as the flight model reads one.
// A turn of the angle about the axis, in the vehicle's axes, as rates a share of each axis's most: at
// the rate the turn can still be stopped from at a share of the angular acceleration, about the
// axes it is given (pitch and yaw, or all three).
glm::vec3 Turn(
    const Physics::Handling &handling, const glm::dvec3 &axis, double angle, glm::length_t axes)
{
	double maxRate = std::numeric_limits<double>::infinity();
	double acceleration = std::numeric_limits<double>::infinity();
	for (glm::length_t index = 0; index < axes; ++index)
	{
		maxRate = std::min(maxRate, Physics::Capability(handling.maxAngularRate[index]));
		acceleration = std::min(acceleration, Physics::Capability(handling.angularAcceleration[index]));
	}
	const glm::dvec3 turn =
	    axis * std::min(maxRate, std::sqrt(2.0 * kTurnShare * acceleration * angle));
	glm::vec3 demand{0.0f};
	for (glm::length_t index = 0; index < axes; ++index)
	{
		const double rate = Physics::Capability(handling.maxAngularRate[index]);
		demand[index] =
		    rate > 0.0 ? static_cast<float>(std::clamp(turn[index] / rate, -1.0, 1.0)) : 0.0f;
	}
	return demand;
}


// The controls that fly the velocity: with assist, a share of maxSpeed along each of the vehicle's
// axes, and a turn of the nose (-Z) towards it about the axis square to both, at the rate the turn
// can still be stopped from; or, given a facing, a turn to that orientation, rolled too.
Physics::FlightControls Controls(
    const glm::dquat &orientation, const Physics::Handling &handling, const glm::dvec3 &velocity,
    const glm::dquat *facing)
{
	Physics::FlightControls controls;
	controls.assist = true;
	const glm::dquat inverse = glm::conjugate(glm::normalize(orientation));
	if (const double maxSpeed = Physics::Capability(handling.maxSpeed); maxSpeed > 0.0)
		controls.linear = glm::vec3{glm::clamp(inverse * velocity / maxSpeed, -1.0, 1.0)};

	if (facing)
	{
		// Turned level, not the short way round, which swings a long vehicle's ends up and down,
		// into the deck or the roof under a low cover: about the facing's up to its heading, about
		// the nose to its up, and the nose's own pitch only ever brought back to level.
		const glm::dquat turned = glm::normalize(orientation);
		const glm::dvec3 up = glm::normalize(*facing) * glm::dvec3{0.0, 1.0, 0.0};
		const glm::dvec3 heading = glm::normalize(*facing) * glm::dvec3{0.0, 0.0, -1.0};
		const glm::dvec3 nose = turned * glm::dvec3{0.0, 0.0, -1.0};
		const glm::dvec3 top = turned * glm::dvec3{0.0, 1.0, 0.0};

		// A turn about the axis, in the facing's axes, from one direction to the other square to it.
		const auto about = [&](const glm::dvec3 &axis, const glm::dvec3 &from, const glm::dvec3 &to)
		{
			const double angle = std::atan2(glm::dot(glm::cross(from, to), axis), glm::dot(from, to));
			return angle == 0.0 ? glm::vec3{0.0f}
			                    : Turn(
			                          handling, inverse * (angle > 0.0 ? axis : -axis), std::abs(angle),
			                          glm::length_t{3});
		};
		glm::vec3 demand = about(up, nose - up * glm::dot(nose, up), heading);
		demand += about(nose, top, up - nose * glm::dot(up, nose));
		const glm::dvec3 level = glm::cross(nose, up);
		if (glm::length(level) > 1.0e-9)
			demand +=
			    about(glm::normalize(level), nose, glm::normalize(nose - up * glm::dot(nose, up)));
		else
			demand += about(turned * glm::dvec3{1.0, 0.0, 0.0}, nose, top * -glm::dot(nose, up));
		controls.angular = glm::clamp(demand, -1.0f, 1.0f);
		return controls;
	}

	const double speed = glm::length(velocity);
	if (speed <= kFacingSpeed)
		return controls;
	const glm::dvec3 heading = inverse * (velocity / speed);
	const glm::dvec3 nose{0.0, 0.0, -1.0};
	glm::dvec3 axis = glm::cross(nose, heading);
	const double sine = glm::length(axis);
	const double angle = std::atan2(sine, glm::dot(nose, heading));
	if (sine > 1.0e-9)
		axis /= sine;
	else if (angle > 0.0)
		axis = {0.0, 1.0, 0.0};
	else
		return controls;

	controls.angular = Turn(handling, axis, angle, glm::length_t{2});
	return controls;
}


void RefuseDestination(Sim::SimWorld &world, const Sim::Controller &sender, entt::entity vehicle)
{
	world.Events().Emit(DestinationRefused{sender, vehicle, Sim::MakeReason(Reason::NotController)});
}
} // namespace


void LetGo(entt::registry &registry, entt::entity vehicle)
{
	if (auto *controls = registry.try_get<Physics::FlightControls>(vehicle))
		*controls = Physics::FlightControls{};
}


void StopSteering(entt::registry &registry, entt::entity vehicle)
{
	registry.remove<Destination>(vehicle);
	LetGo(registry, vehicle);
}


glm::dvec3 Seek(const Agent &agent, const glm::dvec3 &target)
{
	const glm::dvec3 way = target - agent.position;
	const double distance = glm::length(way);
	return distance > 0.0 ? way * (agent.maxSpeed / distance) : glm::dvec3{0.0};
}


glm::dvec3 Arrive(const Agent &agent, const glm::dvec3 &target, const glm::dvec3 &targetVelocity)
{
	const glm::dvec3 way = target - agent.position;
	const double distance = glm::length(way);
	if (distance <= 0.0)
		return targetVelocity;
	const double speed = std::min(agent.maxSpeed, ClosingSpeed(distance, agent.maxAcceleration));
	return targetVelocity + way * (speed / distance);
}


namespace
{
// How much sooner than it reaches the end of a corridor a vehicle is back on its line (ArriveAlong).
constexpr double kLineSpare = 2.0;
} // namespace


glm::dvec3 ArriveAlong(
    const Agent &agent, const glm::dvec3 &start, const glm::dvec3 &target,
    const glm::dvec3 &targetVelocity)
{
	const glm::dvec3 line = target - start;
	const double length = glm::length(line);
	if (length <= 0.0)
		return Arrive(agent, target, targetVelocity);
	const glm::dvec3 along = line / length;

	// How far it has still to go along the line, and how far off it it is.
	const glm::dvec3 from = agent.position - target;
	const double left = -glm::dot(from, along);
	const glm::dvec3 off = from + along * left;
	const double offset = glm::length(off);
	double closing = std::min(agent.maxSpeed, ClosingSpeed(std::abs(left), agent.maxAcceleration));
	const double back = std::min(agent.maxSpeed, ClosingSpeed(offset, agent.maxAcceleration));

	// No faster down the line than it comes back onto it, with time to spare, so it is on the line
	// before the end of it: the way narrows to the target as a cone does.
	if (offset > 0.0 && back > 0.0)
		closing = std::min(closing, back * std::abs(left) / (offset * kLineSpare));
	glm::dvec3 velocity = along * (left >= 0.0 ? closing : -closing);
	if (offset > 0.0)
		velocity -= off * (back / offset);
	return targetVelocity + Math::ClampLength(velocity, agent.maxSpeed);
}


double BrakingAcceleration(const Physics::Handling &handling)
{
	return kBrakingShare *
	       std::min(
	           {Physics::Capability(handling.forward), Physics::Capability(handling.reverse),
	            Physics::Capability(handling.lateral), Physics::Capability(handling.vertical)});
}


glm::dvec3 Avoid(
    const Agent &agent, const glm::dvec3 &desired, std::span<const Obstacle> obstacles,
    double lookahead, double clearance)
{
	// The first the desired velocity would bring the agent within the clearance of: when, and how
	// near it would pass.
	double soonest = std::numeric_limits<double>::infinity();
	glm::dvec3 miss{0.0};
	glm::dvec3 motion{0.0};
	double shortfall = 0.0;
	for (const Obstacle &obstacle : obstacles)
	{
		const glm::dvec3 offset = obstacle.position - agent.position;
		const double reach = agent.radius + obstacle.radius + clearance;
		const glm::dvec3 relative = desired - obstacle.velocity;
		double time = 0.0;
		glm::dvec3 closest = offset;
		if (glm::dot(offset, offset) >= reach * reach)
		{
			const double closing = glm::dot(relative, relative);
			if (closing <= 0.0)
				continue;
			time = glm::dot(offset, relative) / closing;
			if (time <= 0.0 || time > lookahead)
				continue;
			closest = offset - relative * time;
			if (glm::dot(closest, closest) >= reach * reach)
				continue;
		}
		if (time < soonest)
		{
			soonest = time;
			miss = closest;
			motion = relative;
			shortfall = reach - glm::length(closest);
		}
	}

	glm::dvec3 velocity = desired;
	if (std::isfinite(soonest))
	{
		const double missed = glm::length(miss);
		glm::dvec3 away{0.0};
		if (missed > 1.0e-6)
			away = -miss / missed;
		else if (glm::dot(motion, motion) > 0.0)
			away = Square(motion);
		velocity += away * (shortfall / std::max(soonest, kSoonestSeconds));
	}
	return velocity;
}


namespace
{
// How the agent stands to an obstacle: the way to it, how far its shape is outside the clearance,
// and the fastest it may close on it; none for an obstacle at its own position.
struct Limit
{
	glm::dvec3 towards{0.0};
	double gap{0.0};
	double allowed{0.0};
};

std::optional<Limit> LimitOf(const Agent &agent, const Obstacle &obstacle, double clearance)
{
	const glm::dvec3 offset = obstacle.position - agent.position;
	const double distance = glm::length(offset);
	if (distance <= 0.0)
		return std::nullopt;
	const double gap = distance - (agent.radius + obstacle.radius + clearance);
	return Limit{offset / distance, gap, ClosingSpeed(gap, agent.maxAcceleration)};
}


// The most of the wanted speed the agent may go that way at, its direction kept: within every
// obstacle's limit, and within its own speed and the ceiling as Brake holds it to them.
double SpeedAlong(
    const Agent &agent, const glm::dvec3 &way, double wanted, std::span<const Obstacle> obstacles,
    double clearance, const glm::dvec3 &goalVelocity, double ceiling)
{
	const double goalAlong = glm::dot(goalVelocity, way);
	const double goalAcrossSquared = glm::dot(goalVelocity, goalVelocity) - goalAlong * goalAlong;
	const double own =
	    goalAlong + std::sqrt(std::max(0.0, agent.maxSpeed * agent.maxSpeed - goalAcrossSquared));
	double speed = std::min({wanted, ceiling, own});
	for (const Obstacle &obstacle : obstacles)
		if (const std::optional<Limit> limit = LimitOf(agent, obstacle, clearance))
			if (const double share = glm::dot(way, limit->towards); share > 0.0)
				speed = std::min(
				    speed, (limit->allowed + glm::dot(obstacle.velocity, limit->towards)) / share);
	return std::max(0.0, speed);
}
} // namespace


glm::dvec3 Brake(
    const Agent &agent, const glm::dvec3 &proposed, std::span<const Obstacle> obstacles,
    double clearance, const glm::dvec3 &goalVelocity, double ceiling)
{
	const auto held = [&](const glm::dvec3 &velocity)
	{
		return Math::ClampLength(
		    goalVelocity + Math::ClampLength(velocity - goalVelocity, agent.maxSpeed), ceiling);
	};
	const auto closing = [](const glm::dvec3 &velocity, const Obstacle &obstacle, const Limit &limit)
	{ return glm::dot(velocity - obstacle.velocity, limit.towards); };

	glm::dvec3 velocity = proposed;
	for (int pass = 0; pass < kBrakingPasses; ++pass)
	{
		bool braked = false;
		for (const Obstacle &obstacle : obstacles)
			if (const std::optional<Limit> limit = LimitOf(agent, obstacle, clearance))
				if (const double over = closing(velocity, obstacle, *limit) - limit->allowed;
				    over > 0.0)
				{
					velocity -= limit->towards * over;
					braked = true;
				}
		const glm::dvec3 limited = held(velocity);
		if (!braked && limited == velocity)
			return velocity;
		velocity = limited;
	}

	// Still over a limit: slowed towards rest as far as the limits ask, where resting is within them
	// all, or else braked hardest from the nearest obstacle it closes on too fast, now or at rest.
	bool over = false;
	double scale = 1.0;
	bool restIsWithin = true;
	std::optional<Limit> nearest;
	for (const Obstacle &obstacle : obstacles)
	{
		const std::optional<Limit> limit = LimitOf(agent, obstacle, clearance);
		if (!limit)
			continue;
		const double atRest = closing(glm::dvec3{0.0}, obstacle, *limit);
		const double now = closing(velocity, obstacle, *limit);
		const bool overNow = now > limit->allowed + kBrakingSlack;
		const bool overAtRest = atRest > limit->allowed;
		restIsWithin = restIsWithin && !overAtRest;
		over = over || overNow;
		if (overNow && !overAtRest)
			scale = std::min(scale, (limit->allowed - atRest) / (now - atRest));
		if ((overNow || overAtRest) && (!nearest || limit->gap < nearest->gap))
			nearest = limit;
	}
	if (!over)
		return velocity;
	if (restIsWithin)
		return velocity * scale;
	return held(goalVelocity - nearest->towards * agent.maxSpeed);
}


glm::dvec3 Separate(const Agent &agent, std::span<const Obstacle> neighbours, double separation)
{
	glm::dvec3 push{0.0};
	for (const Obstacle &neighbour : neighbours)
	{
		const glm::dvec3 offset = agent.position - neighbour.position;
		const double distance = glm::length(offset);
		const double reach = agent.radius + neighbour.radius + separation;
		if (distance <= 0.0 || distance >= reach)
			continue;
		push += offset * ((reach - distance) / (distance * kSettleSeconds));
	}
	return Math::ClampLength(push, agent.maxSpeed);
}


Steering &Steering::Attach(
    Sim::SimWorld &world, const Physics::PhysicsWorld &physics, const Spatial::FrameIndices &indices)
{
	RegisterTypes();

	// Shared by the commands and the system, which the world keeps for as long as it lives.
	std::shared_ptr<Steering> steering{new Steering{physics, indices}};
	world.RegisterComponent<Steered>();
	world.RegisterComponent<Destination>();
	world.RegisterCommand<SetDestination>(
	    [](Sim::SimWorld &target, const SetDestination &command)
	    {
		    entt::registry &registry = target.Registry();
		    if (!registry.valid(command.vehicle))
			    return;
		    if (!Sim::MayCommand(registry, command.vehicle, command.sender))
			    return RefuseDestination(target, command.sender, command.vehicle);
		    Destination destination = command.destination;
		    destination.next = 0;
		    destination.arrived = false;
		    destination.commanded = true;
		    registry.emplace_or_replace<Destination>(command.vehicle, std::move(destination));
	    });
	world.RegisterCommand<ClearDestination>(
	    [](Sim::SimWorld &target, const ClearDestination &command)
	    {
		    entt::registry &registry = target.Registry();
		    if (!registry.valid(command.vehicle))
			    return;
		    if (!Sim::MayCommand(registry, command.vehicle, command.sender))
			    return RefuseDestination(target, command.sender, command.vehicle);
		    StopSteering(registry, command.vehicle);
	    });
	Ecs::SystemDescription system{
	    std::string{kSystemName},
	    Ecs::TickPhase::Simulation,
	    Ecs::Access::Of<
	        Steered, Physics::Handling, Physics::Velocity, Physics::Body, Physics::LocalFrame,
	        Physics::OnRails, Sim::Transform, Sim::InFrame>()
	        .Writing<Destination, Physics::FlightControls, Sim::EventQueue>(),
	    {std::string{Spatial::FrameIndices::kSystemName}},
	    [steering, &world](entt::registry & /*registry*/, double /*fixedStep*/)
	    { steering->Step(world); }};
	system.before = {std::string{Physics::kFlightSystemName}};
	system.afterIfRegistered = {std::string{Physics::VehicleParts::kSystemName}};

	// A vehicle with somewhere to go in a frame is flown there every step.
	world.RegisterSystem(
	    std::move(system),
	    {.next = [](const Sim::SimWorld &target)
	     {
		     const entt::registry &registry = target.Registry();
		     for (const entt::entity vehicle :
		          registry.view<
		              const Steered, const Destination, const Physics::Handling,
		              const Physics::FlightControls, const Physics::Velocity, const Physics::Body,
		              const Sim::Transform, const Sim::InFrame>())
			     if (registry.get<const Sim::InFrame>(vehicle).frame != Sim::kNoFrame)
				     return target.Clock().Step();
		     return std::numeric_limits<std::uint64_t>::max();
	     }});
	return *steering;
}


glm::dvec3 Steering::ShapeLimited(
    std::uint64_t frame, std::string_view localFrame, entt::entity vehicle, const Physics::Body &body,
    const Sim::Transform &at, const Agent &agent, const glm::dvec3 &velocity, const glm::dvec3 &target,
    std::span<const Obstacle> obstacles, double clearance, const glm::dvec3 &goalVelocity,
    double ceiling) const
{
	const double speed = glm::length(velocity);
	if (speed <= 1.0e-6)
		return velocity;
	const glm::dvec3 way = velocity / speed;

	// As far as it could need to stop from a speed, and the clearance past that.
	const auto reach = [&](double from)
	{
		return from * from / (2.0 * std::max(agent.maxAcceleration, 1.0e-6)) + from * kSettleSeconds +
		       clearance + kShapeSlack;
	};

	// What it would pass through is not in its way, as Step leaves it out of the obstacles.
	const Physics::CastOptions options{
	    .ignore = vehicle,
	    .layer = body.layer,
	    .localFrame = std::string{localFrame},
	    .group = body.group};
	const std::optional<Physics::CastHit> hit =
	    m_physics.CastShape(frame, body.shape, at, way, reach(speed), options);
	if (!hit)
		return velocity;

	// What it meets beyond where it is going, the deck under a berth it lands on, is not in its way.
	if (glm::distance(at.position, target) <= hit->distance + kShapeSlack)
		return velocity;
	const double allowed = ClosingSpeed(hit->distance - clearance, agent.maxAcceleration);
	if (allowed >= speed)
		return velocity;

	// Only the speed towards the face it meets is slowed, as much as the whole would be, and along the
	// face it goes on: one that meets a face aslant, off its course, slides back onto it rather than
	// stopping against it. A face met edge on is taken as met head on.
	glm::dvec3 face = glm::normalize(glm::dvec3{hit->normal});
	double square = -glm::dot(way, face);
	if (square <= 0.0)
	{
		face = -way;
		square = 1.0;
	}
	if (allowed >= 0.0)
		return velocity + face * (square * (speed - allowed));

	// Within the clearance it backs away from the face, as fast as what is that way leaves it room to
	// stop for, and not at all where that is as near, as for a vehicle between a deck and the roof over
	// it: it holds off both, going on along them and turning as it was going to.
	double back = SpeedAlong(agent, face, -allowed, obstacles, clearance, goalVelocity, ceiling);
	if (const std::optional<Physics::CastHit> behind =
	        m_physics.CastShape(frame, body.shape, at, face, reach(back), options))
		back = std::min(back, ClosingSpeed(behind->distance - clearance, agent.maxAcceleration));
	return velocity - face * glm::dot(velocity, face) + face * std::max(0.0, back);
}


glm::dvec3 Steering::PlaceVelocity(
    const Sim::SimWorld &world, entt::entity entity, std::string_view localFrame,
    const glm::dvec3 &place) const
{
	const entt::registry &registry = world.Registry();
	if (const auto *moving = registry.try_get<Physics::Velocity>(entity))
		return glm::dvec3{moving->linear} +
		       glm::cross(
		           glm::dvec3{moving->angular},
		           registry.get<const Sim::Transform>(entity).orientation * place);
	if (const auto *rails = registry.try_get<Physics::OnRails>(entity))
		return glm::dvec3{m_physics
		                      .RailsVelocity(
		                          registry.get<const Sim::InFrame>(entity).frame,
		                          Physics::PlaceOn(*rails, place), localFrame, world.Clock().Now(),
		                          world.FixedStep())
		                      .linear};
	return glm::dvec3{0.0};
}


void Steering::Step(Sim::SimWorld &world)
{
	ZoneScopedN("Ai::Steering::Step");
	entt::registry &registry = world.Registry();
	const double now = world.Clock().Now();
	const std::vector<entt::entity> vehicles = Sim::InEntityOrder<
	    Steered, Destination, Physics::Handling, Physics::FlightControls, Physics::Velocity,
	    Physics::Body, Sim::Transform, Sim::InFrame>(registry);

	// Each frame's origin as the step begins, as it is asked for.
	std::map<std::pair<std::uint64_t, std::string>, glm::dvec3> origins;
	const auto originOf = [&](std::uint64_t frame, std::string_view localFrame) -> const glm::dvec3 &
	{
		std::pair<std::uint64_t, std::string> key{frame, std::string{localFrame}};
		auto found = origins.find(key);
		if (found == origins.end())
			found =
			    origins.emplace(std::move(key), m_physics.FrameOrigin(frame, localFrame, now)).first;
		return found->second;
	};

	const Physics::LayerDefinitions &layers = m_physics.Layers();

	// Whether a body is one to go round: not a sensor, nor in a layer steering leaves be.
	const auto goneRound = [&](const Physics::Body &body)
	{
		if (body.sensor)
			return false;
		if (!body.layer)
			return true;
		const auto found = layers.find(*body.layer);
		return found == layers.end() || found->second.steeredRound;
	};

	// The fastest body in each local frame as the step begins, as it is asked for: the most anything
	// there can close on a vehicle at, its own speed aside.
	std::map<std::pair<std::uint64_t, std::string>, double> fastest;
	const auto fastestIn = [&](std::uint64_t frame, std::string_view localFrame)
	{
		std::pair<std::uint64_t, std::string> key{frame, std::string{localFrame}};
		auto found = fastest.find(key);
		if (found == fastest.end())
		{
			double most = 0.0;
			for (const auto [entity, velocity, inFrame] :
			     registry.view<const Physics::Velocity, const Sim::InFrame>().each())
				if (inFrame.frame == frame && Physics::LocalFrameOf(registry, entity) == localFrame)
					most = std::max(most, glm::length(glm::dvec3{velocity.linear}));
			found = fastest.emplace(std::move(key), most).first;
		}
		return found->second;
	};

	// How far a shape of what is near can reach beyond its place: the widest shape defined, or, where
	// a layer is not steered round, the widest body to go round in the local frame, as it is asked
	// for, so that ground does not widen every search.
	const double largest = m_physics.LargestShapeRadius();
	const bool someLeft = std::ranges::any_of(
	    layers, [](const auto &layer) { return !layer.second.steeredRound; });
	std::map<std::pair<std::uint64_t, std::string>, double> widest;
	const auto widestIn = [&](std::uint64_t frame, std::string_view localFrame)
	{
		if (!someLeft)
			return largest;
		std::pair<std::uint64_t, std::string> key{frame, std::string{localFrame}};
		auto found = widest.find(key);
		if (found == widest.end())
		{
			double most = 0.0;
			for (const auto [entity, body, inFrame] :
			     registry.view<const Physics::Body, const Sim::InFrame>().each())
				if (inFrame.frame == frame && goneRound(body) &&
				    Physics::LocalFrameOf(registry, entity) == localFrame)
					most = std::max(most, m_physics.ShapeRadius(body.shape));
			found = widest.emplace(std::move(key), most).first;
		}
		return found->second;
	};

	std::vector<entt::entity> near;
	std::vector<Obstacle> obstacles;
	std::vector<Obstacle> neighbours;
	for (const entt::entity vehicle : vehicles)
	{
		const std::uint64_t frame = registry.get<const Sim::InFrame>(vehicle).frame;
		if (frame == Sim::kNoFrame)
			continue;
		const Steered &steered = registry.get<const Steered>(vehicle);
		Destination &destination = registry.get<Destination>(vehicle);
		const Physics::Handling &handling = registry.get<const Physics::Handling>(vehicle);
		const Sim::Transform &transform = registry.get<const Sim::Transform>(vehicle);
		const Physics::Body &own = registry.get<const Physics::Body>(vehicle);
		const std::string_view localFrame = Physics::LocalFrameOf(registry, vehicle);
		const glm::dvec3 &origin = originOf(frame, localFrame);

		// Where the destination is, how it moves, and which way to face there.
		glm::dvec3 target = origin + destination.offset;
		glm::dvec3 targetVelocity{0.0};
		glm::dquat facing = destination.facing;

		// The rails of what is kept clear of by its shape, none if nothing is; and where the
		// waypoints are reckoned from, and how they are turned.
		std::string_view shapeRails;
		glm::dvec3 course = origin;
		glm::dquat courseTurn{1.0, 0.0, 0.0, 0.0};
		if (destination.entity != entt::null)
		{
			const entt::entity entity = destination.entity;
			std::optional<Reason> lost;
			if (!registry.valid(entity) || !registry.all_of<Sim::Transform, Sim::InFrame>(entity))
				lost = Reason::DestinationGone;
			else if (registry.get<const Sim::InFrame>(entity).frame != frame)
				lost = Reason::DestinationOtherFrame;
			else if (Physics::LocalFrameOf(registry, entity) != localFrame)
				lost = Reason::DestinationOtherLocalFrame;
			if (lost)
			{
				StopSteering(registry, vehicle);
				world.Events().Emit(DestinationLost{vehicle, Sim::MakeReason(*lost)});
				continue;
			}
			const Sim::Transform &at = registry.get<const Sim::Transform>(entity);
			if (destination.waypointsOnEntity)
			{
				course = at.position;
				courseTurn = at.orientation;
			}
			const glm::dvec3 offset = at.orientation * destination.offset;
			target = at.position + offset;
			facing = at.orientation * destination.facing;
			if (const auto *rails = registry.try_get<Physics::OnRails>(entity);
			    rails && destination.byShape)
				shapeRails = rails->body;
			targetVelocity = PlaceVelocity(world, entity, localFrame, destination.offset);
		}
		const auto waypoint = [&](std::uint32_t index)
		{ return course + courseTurn * destination.waypoints[index]; };
		while (destination.next < destination.waypoints.size() &&
		       glm::distance(transform.position, waypoint(destination.next)) <=
		           double{destination.passRadius})
			++destination.next;

		const double maxSpeed =
		    destination.speed > 0.0f
		        ? std::min(double{destination.speed}, Physics::Capability(handling.maxSpeed))
		        : Physics::Capability(handling.maxSpeed);
		const Agent agent{
		    transform.position, glm::dvec3{registry.get<const Physics::Velocity>(vehicle).linear},
		    maxSpeed, BrakingAcceleration(handling), m_physics.ShapeRadius(own.shape)};

		// What is near, in its frame.
		obstacles.clear();
		neighbours.clear();
		const double lookahead = std::max(0.0, double{steered.lookahead});
		const double clearance = std::max(0.0, double{steered.clearance});
		const double separation = std::max(0.0, double{steered.separation});
		if (const Spatial::Octree *index = m_indices.Find(frame))
		{
			// As far as two vehicles at its speed close in the lookahead, and as far as it and the
			// fastest body near it, at its speed or as fast as it is going, close in the lookahead or
			// it takes to brake from that: a slow destination does not hide fast traffic.
			const double closing =
			    std::max(maxSpeed, glm::length(agent.velocity)) + fastestIn(frame, localFrame);
			const double braking = std::max(agent.maxAcceleration, kLeastBraking);
			const double reach = std::max(
			                         {lookahead * 2.0 * maxSpeed, lookahead * closing,
			                          closing * closing / (2.0 * braking)}) +
			                     agent.radius + widestIn(frame, localFrame) +
			                     std::max(clearance, separation);
			index->QuerySphere(agent.position, reach, near);
			for (const entt::entity entity : near)
			{
				const auto *body = registry.try_get<Physics::Body>(entity);
				if (entity == vehicle || !body || !goneRound(*body) ||
				    Physics::LocalFrameOf(registry, entity) != localFrame)
					continue;

				// What it would pass through is not in its way.
				if (!Physics::LayersMeet(layers, own.layer, body->layer) ||
				    (own.group && body->group == own.group))
					continue;
				if (destination.byShape)
				{
					const auto *rails = registry.try_get<Physics::OnRails>(entity);
					if (entity == destination.entity || (rails && rails->body == shapeRails))
						continue;
				}
				const auto *moving = registry.try_get<Physics::Velocity>(entity);
				const Obstacle obstacle{
				    registry.get<const Sim::Transform>(entity).position,
				    moving ? glm::dvec3{moving->linear} : glm::dvec3{0.0},
				    m_physics.ShapeRadius(body->shape)};
				obstacles.push_back(obstacle);
				if (body->kind == Physics::BodyKind::Dynamic)
					neighbours.push_back(obstacle);
			}
		}

		const bool onCourse = destination.next < destination.waypoints.size();

		// How where it is flying to moves, which its speed is taken against: a waypoint on the entity
		// moves with it, as the destination does.
		const glm::dvec3 goalVelocity =
		    !onCourse ? targetVelocity
		    : destination.waypointsOnEntity && destination.entity != entt::null
		        ? PlaceVelocity(
		              world, destination.entity, localFrame, destination.waypoints[destination.next])
		        : glm::dvec3{0.0};
		glm::dvec3 desired{0.0};
		if (onCourse)
		{
			desired = Seek(agent, waypoint(destination.next));

			// In a corridor, or among what it is kept clear of by its shape, no faster than it can
			// still stop in the whole way left, and come to the waypoint no faster than its turn
			// there allows: as fast as the way after it lets it go straight on, slowing as the turn
			// sharpens, to a stop for one that turns back. A course among a structure's boxes turns
			// close by them, where carrying on past the waypoint would take it into one.
			if (destination.corridor || destination.byShape)
			{
				const auto last = static_cast<std::uint32_t>(destination.waypoints.size() - 1);
				const glm::dvec3 corner = waypoint(destination.next);
				const glm::dvec3 after =
				    destination.next < last ? waypoint(destination.next + 1) : target;
				double beyond = glm::distance(corner, after);
				for (std::uint32_t index = destination.next + 1; index < last; ++index)
					beyond += glm::distance(waypoint(index), waypoint(index + 1));
				if (destination.next < last)
					beyond += glm::distance(waypoint(last), target);
				const glm::dvec3 in = corner - agent.position;
				const glm::dvec3 out = after - corner;
				const double turn =
				    glm::length(in) > 0.0 && glm::length(out) > 0.0
				        ? (1.0 + glm::dot(glm::normalize(in), glm::normalize(out))) * 0.5
				        : 1.0;
				const double atCorner =
				    std::min(agent.maxSpeed, ClosingSpeed(beyond, agent.maxAcceleration)) * turn;
				const double toCorner = glm::length(in);
				desired = Math::ClampLength(
				    desired, std::sqrt(atCorner * atCorner + 2.0 * agent.maxAcceleration * toCorner));
			}
			desired += goalVelocity;
		}
		else if ((destination.corridor || destination.byShape) && !destination.waypoints.empty())
			desired = ArriveAlong(
			    agent, waypoint(static_cast<std::uint32_t>(destination.waypoints.size() - 1)), target,
			    targetVelocity);
		else
			desired = Arrive(agent, target, targetVelocity);
		// Past its waypoints to a destination kept clear by its shape, landing on a berth, it is not
		// pushed apart from its neighbours, only braked for them: a vehicle landing on the next berth
		// is always nearer than the separation, and the push away from it pointed into the deck, where
		// the sweep turned it back hard, so that it struck its berth at 3 to 6 m/s (docs/ai.md).
		const glm::dvec3 apart = destination.byShape && !onCourse
		                             ? glm::dvec3{0.0}
		                             : Separate(agent, neighbours, separation);

		// Its speed is the destination's relative to where it is going, and only that place's motion
		// takes it past what its thrusters hold it to, which a still one cannot.
		glm::dvec3 velocity = Brake(
		    agent, Avoid(agent, desired, obstacles, lookahead, clearance) + apart, obstacles, clearance,
		    goalVelocity, Physics::Capability(handling.maxSpeed));
		if (destination.byShape)
			velocity = ShapeLimited(
			    frame, localFrame, vehicle, own, transform, agent, velocity,
			    onCourse ? waypoint(destination.next) : target, obstacles, clearance, goalVelocity,
			    Physics::Capability(handling.maxSpeed));

		if (!onCourse && !destination.arrived &&
		    glm::distance(agent.position, target) <= double{destination.arrivalRadius} &&
		    glm::distance(agent.velocity, targetVelocity) <= double{destination.arrivalSpeed})
		{
			destination.arrived = true;
			world.Events().Emit(Arrived{vehicle, destination.entity});
		}
		registry.replace<Physics::FlightControls>(
		    vehicle, Controls(
		                 transform.orientation, handling, velocity,
		                 destination.face && !onCourse ? &facing : nullptr));
	}
}
} // namespace Jettison::Ai
