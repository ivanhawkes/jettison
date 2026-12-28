#include <jettison/physics/Keepers.h>

#include <glm/common.hpp>
#include <glm/geometric.hpp>
#include <glm/gtc/quaternion.hpp>
#include <glm/vector_relational.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <format>
#include <limits>
#include <map>
#include <stdexcept>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

#include <jettison/math/Vector.h>
#include <jettison/physics/Character.h>
#include <jettison/physics/Flight.h>
#include <jettison/physics/PhysicsWorld.h>
#include <jettison/profile/Profile.h>
#include <jettison/sim/Order.h>
#include <jettison/sim/Snapshot.h>

namespace Jettison::Physics
{
namespace
{
// How much farther than its shape and its travel a body may meet a piece, in metres: a vehicle's wheels
// reach out of its shape, and gravity adds to its travel.
constexpr double kStopMargin = 1.0;

using Pairs = std::vector<std::pair<entt::entity, entt::entity>>;


struct Place
{
	entt::entity entity{entt::null};
	std::uint64_t frame{0};
	Sim::Transform at;
	glm::dvec3 least{0.0};
	glm::dvec3 greatest{0.0};

	// The frame's box round it, by whose least X they are sorted.
	glm::dvec3 from{0.0};
	glm::dvec3 to{0.0};

	// Held as the step began, and from now on.
	bool was{false};
	bool held{false};


	double DistanceTo(const glm::dvec3 &point) const
	{
		const glm::dvec3 local = glm::inverse(at.orientation) * (point - at.position);
		return glm::length(glm::max(glm::max(least - local, local - greatest), glm::dvec3{0.0}));
	}
};


// The pieces, sorted so that a step asks only a few of them about each keeper and each body.
class Places
{
  public:
	Places(const entt::registry &registry, const PhysicsWorld &physics)
	{
		for (const auto [entity, piece, body, transform] :
		     registry.view<const Piece, const Body, const Sim::Transform>().each())
		{
			const std::uint64_t frame = Sim::FrameOf(registry, entity);
			if (frame == Sim::kNoFrame)
				continue;
			const auto [least, greatest] = physics.ShapeBounds(body.shape);
			const glm::dvec3 half = glm::dvec3{greatest - least} * 0.5;
			const glm::dmat3 turn = glm::mat3_cast(transform.orientation);
			const glm::dvec3 middle = transform.position + turn * (glm::dvec3{least} + half);
			const glm::dvec3 reach =
			    glm::abs(turn[0]) * half.x + glm::abs(turn[1]) * half.y + glm::abs(turn[2]) * half.z;
			m_places.push_back(
			    {entity, frame, transform, glm::dvec3{least}, glm::dvec3{greatest}, middle - reach,
			     middle + reach, piece.held, false});
			m_widest = std::max(m_widest, 2.0 * reach.x);
		}
		std::ranges::sort(
		    m_places, {},
		    [](const Place &place) { return std::tuple{place.frame, place.from.x, place.entity}; });
	}


	template <typename Visit>
	void Near(std::uint64_t frame, const glm::dvec3 &point, double distance, Visit visit)
	{
		auto place = std::ranges::lower_bound(
		    m_places, std::pair{frame, point.x - distance - m_widest}, {},
		    [](const Place &each) { return std::pair{each.frame, each.from.x}; });
		for (; place != m_places.end() && place->frame == frame && place->from.x <= point.x + distance;
		     ++place)
			if (glm::all(glm::lessThanEqual(place->from, point + distance)) &&
			    glm::all(glm::greaterThanEqual(place->to, point - distance)))
				if (const double away = place->DistanceTo(point); away <= distance)
					visit(*place, away);
	}


	const std::vector<Place> &All() const
	{
		return m_places;
	}

  private:
	std::vector<Place> m_places;
	double m_widest{0.0};
};


// The bodies' radii by shape, found once for a run of bodies of one shape.
class Radii
{
  public:
	explicit Radii(const PhysicsWorld &physics) : m_physics{physics}
	{
	}


	double Of(const Body &body)
	{
		if (m_name != body.shape)
		{
			// Physics refuses a shape that is not defined, and says of what.
			m_radius = m_physics.HasShape(body.shape) ? m_physics.ShapeRadius(body.shape) : 0.0;
			m_name = body.shape;
		}
		return m_radius;
	}

  private:
	const PhysicsWorld &m_physics;
	std::string m_name;
	double m_radius{0.0};
};


double Travel(const Velocity &velocity, double fixedStep)
{
	return double{glm::length(velocity.linear)} * fixedStep;
}


void Hold(entt::registry &registry, Places &places, Radii &radii, double fixedStep)
{
	for (const auto [entity, keeper, transform] :
	     registry.view<const Keeper, const Sim::Transform>().each())
	{
		if (!(keeper.near >= 0.0 && keeper.far >= keeper.near) || !std::isfinite(keeper.far) ||
		    !Math::IsFinite(transform.position))
			throw std::invalid_argument{std::format(
			    "Physics: {} cannot keep what is from {} to {} m of it", Sim::Describe(entity),
			    keeper.near, keeper.far)};
		const auto *body = registry.try_get<Body>(entity);
		const auto *velocity = registry.try_get<Velocity>(entity);
		const double reach =
		    (body ? radii.Of(*body) : 0.0) + (velocity ? Travel(*velocity, fixedStep) : 0.0);
		places.Near(
		    Sim::FrameOf(registry, entity), transform.position, keeper.far + reach,
		    [&](Place &place, double away)
		    { place.held = place.held || place.was || away <= keeper.near + reach; });
	}
	for (const Place &place : places.All())
		if (place.held != place.was)
			registry.get<Piece>(place.entity).held = place.held;
}


// Whether the entity is one that is put by where no piece is held.
bool Moves(const entt::registry &registry, entt::entity entity)
{
	const auto *body = registry.valid(entity) ? registry.try_get<Body>(entity) : nullptr;
	return body != nullptr && (body->kind == BodyKind::Dynamic || body->kind == BodyKind::Character) &&
	       registry.all_of<Sim::Transform>(entity) &&
	       !registry.any_of<Keeper, LocalFrame, OnRails>(entity) &&
	       Sim::FrameOf(registry, entity) != Sim::kNoFrame;
}


// Has those put by together go again, all of them once none waits for a piece.
void Release(
    entt::registry &registry, Places &places, Radii &radii, const Pairs &meetings, double fixedStep)
{
	struct Group
	{
		std::vector<entt::entity> members;
		bool waits{false};
		bool met{false};
	};
	std::map<entt::entity, Group> groups;
	for (const entt::entity entity : Sim::InEntityOrder<Stopped>(registry))
	{
		const auto *body = registry.try_get<Body>(entity);
		if (body == nullptr || (body->kind != BodyKind::Dynamic && body->kind != BodyKind::Character))
		{
			registry.remove<Stopped>(entity);
			continue;
		}
		const Stopped &stopped = registry.get<Stopped>(entity);
		Group &group = groups[stopped.with];
		group.members.push_back(entity);
		if (!group.waits && Moves(registry, entity))
			places.Near(
			    Sim::FrameOf(registry, entity), registry.get<Sim::Transform>(entity).position,
			    radii.Of(*body) + Travel(stopped.velocity, fixedStep) + kStopMargin,
			    [&](const Place &place, double /*away*/)
			    { group.waits = group.waits || !place.was || !place.held; });
	}

	// What has come to stand against them meanwhile, or been joined to them, they would strike at once
	// at the speed they had.
	const auto stoppedOf = [&](entt::entity entity)
	{ return registry.valid(entity) ? registry.try_get<Stopped>(entity) : nullptr; };
	const auto isDynamic = [&](entt::entity entity)
	{
		const auto *body = registry.valid(entity) ? registry.try_get<Body>(entity) : nullptr;
		return body != nullptr && body->kind != BodyKind::Static && body->kind != BodyKind::Kinematic;
	};
	for (const auto &[first, second] : meetings)
	{
		const Stopped *one = stoppedOf(first);
		const Stopped *other = stoppedOf(second);
		if (!isDynamic(first) || !isDynamic(second) || (one && other && one->with == other->with))
			continue;
		for (const Stopped *stopped : {one, other})
			if (stopped != nullptr)
				groups.at(stopped->with).met = true;
	}
	for (const auto &[with, group] : groups)
		if (!group.waits)
			for (const entt::entity entity : group.members)
			{
				auto &stopped = registry.get<Stopped>(entity);
				stopped.going = true;
				if (group.met)
					stopped.velocity = {};
			}
}


// Puts by what may meet a piece that is not held, and all that goes with it.
void Stop(
    entt::registry &registry, Places &places, Radii &radii, const PhysicsWorld &physics, Pairs meetings,
    double fixedStep)
{
	std::vector<entt::entity> stopping;
	for (const auto [entity, body, transform] :
	     registry.view<const Body, const Sim::Transform>().each())
	{
		if (!Moves(registry, entity) || registry.all_of<Stopped>(entity) ||
		    !Math::IsFinite(transform.position))
			continue;
		const auto *velocity = registry.try_get<Velocity>(entity);
		bool meets = false;
		places.Near(
		    Sim::FrameOf(registry, entity), transform.position,
		    radii.Of(body) + (velocity ? Travel(*velocity, fixedStep) : 0.0) + kStopMargin,
		    [&](const Place &place, double /*away*/) { meets = meets || !place.held; });
		if (meets)
			stopping.push_back(entity);
	}
	if (stopping.empty())
		return;

	const std::size_t pairs = meetings.size();
	for (std::size_t pair = 0; pair < pairs; ++pair)
		meetings.emplace_back(meetings[pair].second, meetings[pair].first);
	std::ranges::sort(meetings);
	std::ranges::sort(stopping);
	for (const entt::entity seed : stopping)
	{
		if (registry.all_of<Stopped>(seed))
			continue;
		std::vector<entt::entity> group{seed};
		registry.emplace<Stopped>(seed);
		for (std::size_t next = 0; next < group.size(); ++next)
			for (const auto &[from, to] :
			     std::ranges::equal_range(meetings, group[next], {}, &Pairs::value_type::first))
				if (Moves(registry, to) && !registry.all_of<Stopped>(to))
				{
					registry.emplace<Stopped>(to);
					group.push_back(to);
				}
		const entt::entity with = std::ranges::min(group);
		for (const entt::entity entity : group)
		{
			auto &velocity = registry.get_or_emplace<Velocity>(entity);
			registry.get<Stopped>(entity) = {velocity, physics.Asleep(entity), with, false};
			velocity = {};
			if (auto *walking = registry.try_get<CharacterState>(entity))
				walking->locomotion = glm::vec3{0.0f};
		}
	}
}
} // namespace


void PhysicsWorld::AttachKeepers(Sim::SimWorld &world)
{
	world.RegisterComponent<Keeper>();
	world.RegisterComponent<Stopped>();
	Ecs::SystemDescription step{
	    std::string{kKeepersSystemName},
	    Ecs::TickPhase::Simulation,
	    Ecs::Access::Of<Keeper, Body, Sim::Transform, Sim::InFrame, LocalFrame, OnRails>()
	        .Writing<Piece, Stopped, Velocity, CharacterState>(),
	    {},
	    [this](entt::registry &registry, double fixedStep)
	    {
		    ZoneScopedN("Physics::Keepers");
		    Places places{registry, *this};
		    Radii radii{*this};
		    Hold(registry, places, radii, fixedStep);
		    const Pairs meetings = Meetings();
		    Release(registry, places, radii, meetings, fixedStep);
		    Stop(registry, places, radii, *this, meetings, fixedStep);
	    }};
	step.before = {std::string{kFlightSystemName}};
	world.RegisterSystem(
	    std::move(step), {.next = [](const Sim::SimWorld &target)
	                      {
		                      return target.Registry().view<const Piece>().empty()
		                                 ? std::numeric_limits<std::uint64_t>::max()
		                                 : target.Clock().Step();
	                      }});
}
} // namespace Jettison::Physics
