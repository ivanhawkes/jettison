#include <jettison/transit/Passage.h>

#include <jettison/ai/Steering.h>
#include <jettison/physics/Flight.h>
#include <jettison/physics/PhysicsWorld.h>
#include <jettison/sim/Order.h>
#include <jettison/sim/SimWorld.h>
#include <jettison/time/FixedStep.h>
#include <jettison/transit/Path.h>
#include <jettison/transit/Portal.h>
#include <jettison/transit/Types.h>

#include <glm/geometric.hpp>
#include <glm/gtc/constants.hpp>

#include <algorithm>
#include <cmath>
#include <format>
#include <limits>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>

namespace Jettison::Transit
{
void GiveUpDestination(entt::registry &registry, entt::entity entity)
{
	if (registry.all_of<Ai::Destination>(entity))
		Ai::StopSteering(registry, entity);
}


Physics::Body TakeOut(entt::registry &registry, entt::entity entity)
{
	Physics::Body body = registry.get<const Physics::Body>(entity);
	registry.remove<Physics::Body, Physics::Velocity, Physics::LocalFrame>(entity);
	GiveUpDestination(registry, entity);
	return body;
}


std::uint64_t DepartureStep(const Sim::SimWorld &world, const Physics::PhysicsWorld &physics)
{
	const double now = world.Clock().Now();
	return world.Clock().Step() + (physics.PlacedAt().value_or(now) > now ? 1 : 0);
}


void BringOut(
    entt::registry &registry, entt::entity entity, const Sim::Transform &place,
    const Physics::Body &body, std::string frame)
{
	registry.emplace_or_replace<Sim::Transform>(entity, place);
	registry.emplace_or_replace<Physics::Body>(entity, body);
	registry.emplace_or_replace<Physics::LocalFrame>(entity, std::move(frame));
	registry.emplace_or_replace<Physics::Velocity>(entity);
	if (auto *controls = registry.try_get<Physics::FlightControls>(entity))
		controls->reference = entt::null;
}


std::vector<Occupant> Occupants(
    const entt::registry &registry, const Physics::PhysicsWorld &physics,
    std::span<const std::uint64_t> frames)
{
	std::vector<Occupant> occupants;
	for (const auto [entity, body, inFrame, transform] :
	     registry.view<const Physics::Body, const Sim::InFrame, const Sim::Transform>().each())
		if (!body.sensor && std::ranges::find(frames, inFrame.frame) != frames.end())
			occupants.push_back({inFrame.frame, transform.position, physics.ShapeRadius(body.shape)});
	return occupants;
}


void Admit(std::vector<Occupant> &occupants, const Physics::Body &body, const Occupant &arrival)
{
	if (!body.sensor)
		occupants.push_back(arrival);
}


glm::dvec3 ClearPlace(
    std::span<const Occupant> occupants, std::uint64_t frame, const Sim::Transform &place,
    double radius, double clearance)
{
	const auto clear = [&](const glm::dvec3 &at)
	{
		return std::ranges::none_of(
		    occupants,
		    [&](const Occupant &occupant)
		    {
			    return occupant.frame == frame &&
			           glm::distance(occupant.position, at) < occupant.radius + radius + clearance;
		    });
	};
	if (clear(place.position))
		return place.position;

	// Six places on the first ring, twelve on the second and so on.
	constexpr std::int64_t kRingPlaces = 6;
	const double spacing = 2.0 * radius + clearance;
	const glm::dvec3 right = place.orientation * glm::dvec3{1.0, 0.0, 0.0};
	const glm::dvec3 up = place.orientation * glm::dvec3{0.0, 1.0, 0.0};
	const glm::dvec3 ahead = place.orientation * glm::dvec3{0.0, 0.0, 1.0};

	// An occupant takes a disc of the rings' plane, and every ring nearer the place than the disc's
	// edge is inside it, so the search starts at the last ring whose radius is within the edge: those
	// before it are a whole ring inside, which no rounding of a place on them could make clear.
	std::int64_t first = 1;
	for (const Occupant &occupant : occupants)
	{
		const glm::dvec3 offset = occupant.position - place.position;
		const double along = glm::dot(offset, ahead);
		const double reach = occupant.radius + radius + clearance;
		if (occupant.frame != frame || std::abs(along) >= reach || spacing <= 0.0)
			continue;
		const double edge =
		    std::sqrt(reach * reach - along * along) - glm::length(offset - ahead * along);
		first = std::max(first, static_cast<std::int64_t>(std::floor(edge / spacing)));
	}
	for (std::int64_t ring = first;; ++ring)
		for (std::int64_t slot = 0; slot < kRingPlaces * ring; ++slot)
		{
			const double angle = glm::two_pi<double>() * static_cast<double>(slot) /
			                     static_cast<double>(kRingPlaces * ring);
			const glm::dvec3 at = place.position + (right * std::cos(angle) + up * std::sin(angle)) *
			                                           (spacing * static_cast<double>(ring));
			if (clear(at))
				return at;
		}
}


Passages &Passages::Attach(Sim::SimWorld &world, const Physics::PhysicsWorld &physics, Locate locate)
{
	RegisterTypes();

	// Shared by the system and its quiet, which the world keeps for as long as it lives.
	std::shared_ptr<Passages> passages{new Passages{physics, std::move(locate)}};
	world.RegisterComponent<Passage>();
	world.ShowInSnapshots<Passage>();
	world.RegisterSystem(
	    {std::string{kSystemName},
	     Ecs::TickPhase::Simulation,
	     Ecs::Access::Of<Sim::InFrame>()
	         .Writing<
	             Passage, Sim::Transform, Physics::Body, Physics::LocalFrame, Physics::Velocity,
	             Physics::FlightControls, Sim::EventQueue>(),
	     {std::string{Physics::PhysicsWorld::kSystemName}},
	     [passages, &world](entt::registry & /*registry*/, double /*fixedStep*/)
	     { passages->Place(world); }},
	    // Until the step that places an arrival, each entity is where its way has it.
	    {.next = NextArrival<Passage>,
	     .skip = [passages](Sim::SimWorld &target, std::uint64_t /*passed*/, double /*lastBegan*/)
	     { passages->Skip(target); }});
	world.AddLoadCheck(
	    [passages](const entt::registry &loaded, double simSeconds) -> std::optional<std::string>
	    {
		    for (const entt::entity entity : Sim::InEntityOrder<Passage>(loaded))
		    {
			    const Passage &passage = loaded.get<const Passage>(entity);
			    if (std::optional<std::string> missing = passages->Missing(
			            entity, loaded.get<const Sim::InFrame>(entity).frame, passage, simSeconds))
				    return missing;
			    // Physics holds no body for it to check until it arrives, and needs its shape then.
			    if (!passages->m_physics.HasShape(passage.body.shape))
				    return std::format(
				        "Transit: {} is on a passage in a body of shape '{}', which physics does not "
				        "have",
				        Sim::Describe(entity), passage.body.shape);
		    }
		    return std::nullopt;
	    });
	return *passages;
}


void Passages::Begin(Sim::SimWorld &world, entt::entity entity, Passage passage, double seconds) const
{
	entt::registry &registry = world.Registry();
	if (!registry.valid(entity) ||
	    !registry.all_of<Physics::Body, Sim::Transform, Sim::InFrame>(entity) ||
	    registry.get<const Sim::InFrame>(entity).frame == Sim::kNoFrame ||
	    registry.any_of<Passage, Physics::OnRails>(entity) || passage.path.empty())
		throw std::invalid_argument{std::format(
		    "Transit: {} cannot set out: it needs a body, a place and a frame, no rails and no "
		    "passage already, and a way with a point",
		    Sim::Describe(entity))};
	const std::optional<std::uint64_t> steps =
	    Time::StepsFor(seconds, world.FixedStep(), Time::StepRounding::Up, 1);
	if (!steps)
		throw std::invalid_argument{std::format(
		    "Transit: {} cannot set out on a passage of {} s, not a count of steps a run has",
		    Sim::Describe(entity), seconds)};
	const std::uint64_t departure = DepartureStep(world, m_physics);
	if (std::optional<std::string> missing = Missing(
	        entity, registry.get<const Sim::InFrame>(entity).frame, passage,
	        world.Clock().TimeAt(departure)))
		throw std::invalid_argument{*missing};
	passage.departureStep = departure;
	passage.arrivalStep = passage.departureStep + *steps;
	passage.body = TakeOut(registry, entity);
	registry.emplace<Passage>(entity, std::move(passage));
}


glm::dvec3 Passages::Origin(std::uint64_t frame, const Passage &passage, double time) const
{
	// Begin and a load found the carrier (Missing), and Locate places it for as long as it carries.
	return passage.carrier.empty() ? glm::dvec3{0.0} : m_locate(frame, passage.carrier, time);
}


std::optional<std::string> Passages::Missing(
    entt::entity entity, std::uint64_t frame, const Passage &passage, double time) const
{
	// Physics makes its body there in the step after it arrives, when nothing can be undone.
	try
	{
		(void)m_physics.FrameOrigin(frame, passage.frame, time);
	}
	catch (const std::invalid_argument &problem)
	{
		return std::format(
		    "Transit: {} cannot arrive on its passage: {}", Sim::Describe(entity), problem.what());
	}
	if (passage.carrier.empty())
		return std::nullopt;
	if (!m_locate)
		return std::format(
		    "Transit: {} is carried by '{}', and no carrier is placed", Sim::Describe(entity),
		    passage.carrier);
	try
	{
		m_locate(frame, passage.carrier, time);
		return std::nullopt;
	}
	catch (const std::invalid_argument &problem)
	{
		return std::format(
		    "Transit: {} is carried by '{}' in frame {}, which the game does not have: {}",
		    Sim::Describe(entity), passage.carrier, frame, problem.what());
	}
}


void Passages::Skip(Sim::SimWorld &world) const
{
	entt::registry &registry = world.Registry();

	// As the last step passed over placed them: it ended at the clock's count and time.
	const std::uint64_t ending = world.Clock().Step();
	const double endsAt = world.Clock().Now();
	for (const auto [entity, passage, inFrame] :
	     registry.view<const Passage, const Sim::InFrame>().each())
		registry.emplace_or_replace<Sim::Transform>(
		    entity, Underway(
		                passage.path, passage.departureStep, passage.arrivalStep, passage.profile,
		                Origin(inFrame.frame, passage, endsAt), ending));
}


void Passages::Place(Sim::SimWorld &world) const
{
	entt::registry &registry = world.Registry();
	const std::vector<entt::entity> entities = Sim::InEntityOrder<Passage>(registry);
	if (entities.empty())
		return;

	// The step being run ends at the next count, and at this time.
	const std::uint64_t ending = world.Clock().Step() + 1;
	const double endsAt = world.Clock().TimeAt(world.Clock().Step() + 1);

	// What each arrival comes out clear of, gathered at the first.
	std::optional<std::vector<Occupant>> occupants;
	for (const entt::entity entity : entities)
	{
		const Passage &passage = registry.get<const Passage>(entity);
		const std::uint64_t frame = registry.get<const Sim::InFrame>(entity).frame;
		const glm::dvec3 origin = Origin(frame, passage, endsAt);
		if (ending < passage.arrivalStep)
		{
			registry.emplace_or_replace<Sim::Transform>(
			    entity, Underway(
			                passage.path, passage.departureStep, passage.arrivalStep, passage.profile,
			                origin, ending));
			continue;
		}

		if (!occupants)
		{
			std::vector<std::uint64_t> frames;
			frames.reserve(entities.size());
			for (const entt::entity other : entities)
				frames.push_back(registry.get<const Sim::InFrame>(other).frame);
			occupants = Occupants(registry, m_physics, frames);
		}
		Sim::Transform place{origin + passage.path.back(), Facing(Along(passage.path, 1.0).second)};
		const double radius = m_physics.ShapeRadius(passage.body.shape);
		place.position = ClearPlace(*occupants, frame, place, radius, kArrivalClearance);
		Admit(*occupants, passage.body, {frame, place.position, radius});
		BringOut(registry, entity, place, passage.body, passage.frame);
		registry.remove<Passage>(entity);
		world.Events().Emit(PassageEnded{entity});
	}
}
} // namespace Jettison::Transit
