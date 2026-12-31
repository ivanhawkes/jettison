#include <jettison/ai/Walking.h>

#include <jettison/ai/Types.h>
#include <jettison/math/Vector.h>
#include <jettison/physics/Character.h>
#include <jettison/physics/Components.h>
#include <jettison/physics/Flight.h>
#include <jettison/physics/Keepers.h>
#include <jettison/physics/PhysicsWorld.h>
#include <jettison/profile/Profile.h>
#include <jettison/sim/Order.h>
#include <jettison/sim/SimWorld.h>
#include <jettison/sim/Snapshot.h>
#include <jettison/spatial/FrameIndices.h>

#include <glm/geometric.hpp>
#include <glm/gtc/constants.hpp>
#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <tuple>
#include <utility>

namespace Jettison::Ai
{
namespace
{
// How far off its mesh a walker still looks for it, and how far off a destination may be, in metres.
// Past kStrayed from it the walker goes straight back to it first.
constexpr double kOffMesh = 6.0;
constexpr double kDestinationReach = 2.0;
constexpr double kStrayed = 0.3;

// A walker has passed a corner within this share of its radius, or as far as it goes in this many
// steps.
constexpr double kPassShare = 0.5;
constexpr double kPassSteps = 1.5;

// To an end it walks no faster than so many times the distance left a second, which takes the last
// half metre gently.
constexpr double kSettle = 4.0;

// A walker is held up when it has not moved so far, in metres, in so many steps, and says so after as
// many as the third: three quarters of a second and five.
constexpr double kMovedOn = 0.25;
constexpr std::uint64_t kHeldUp = 45;
constexpr std::uint64_t kSilent = 300;

// One held up as near as this to its destination, in metres, by somebody who has arrived there has
// arrived too: a place with many sent to it fills.
constexpr double kTaken = 2.5;

// How far along the way of one held up others make way, in metres; what they leave between them and it;
// and for how many steps they stand aside once they are there.
constexpr double kWayCleared = 4.0;
constexpr double kClear = 0.15;
constexpr std::uint64_t kAside = 120;

// Two walkers go the same way where the cosine between their ways is over this.
constexpr double kSameWay = 0.5;

// Where one making way looks for a place: so far further along the other's way, in metres, and so many
// times what has to be between them to its right or left, or as near that as this.
constexpr std::array<double, 12> kFurther{0.0, 0.5, 1.0, 1.5,  2.0,  3.0,
                                          4.0, 6.0, 8.0, 11.0, 14.0, 18.0};
constexpr std::array<double, 7> kBeside{1.05, -1.05, 2.0, -2.0, 3.0, -3.0, 0.0};
constexpr double kNearIt = 0.25;

// How far a walker sees the others, in metres, how many seconds ahead it looks for one it would walk
// into, and how much it would leave between them.
constexpr double kSight = 4.0;
constexpr double kAhead = 2.5;
constexpr double kApart = 0.08;

// The velocities it tries: turned from its way by these, as their cosines and sines, to the right and
// to the left, at each of these shares of its speed.
constexpr std::array<std::pair<double, double>, 4> kTurns{{
    {0.9396926207859084, 0.3420201433256687}, // 20 degrees
    {0.766044443118978, 0.6427876096865393},  // 40
    {0.4226182617406994, 0.9063077870366499}, // 65
    {0.0, 1.0},
}};
constexpr std::array<double, 2> kShares{1.0, 0.5};

// What it holds against one: walking into somebody at once, against going its own way at nothing of its
// speed; and turning to the left, a little, so that two who meet both turn right.
constexpr double kCollision = 3.0;
constexpr double kLeftward = 0.12;

// How fast it turns, in radians a second, and the speed below which it keeps its facing.
constexpr double kTurning = 2.0 * glm::pi<double>();
constexpr double kFacing = 0.2;

constexpr glm::dvec3 kUp{0.0, 1.0, 0.0};


glm::dvec3 Across(const glm::dvec3 &vector)
{
	return {vector.x, 0.0, vector.z};
}


glm::dvec3 Direction(const glm::dvec3 &vector)
{
	const double length = glm::length(vector);
	return length > 0.0 ? vector / length : glm::dvec3{0.0};
}


double ToStretch(const glm::dvec3 &point, const glm::dvec3 &from, const glm::dvec3 &to)
{
	const glm::dvec3 along = Across(to - from);
	const double length = glm::dot(along, along);
	const double share =
	    length > 0.0 ? std::clamp(glm::dot(Across(point - from), along) / length, 0.0, 1.0) : 0.0;
	return glm::length(Across(point - from) - (along * share));
}


Sim::Reason NoSuchMesh(const std::string &mesh)
{
	return Sim::MakeReason(
	    Reason::NoSuchMesh, {Sim::ReasonArgument::Identifier(mesh, "Ai.NavigationDefinition")});
}


// Said once, until it moves on from where it is now.
void Block(
    Sim::SimWorld &world, entt::entity walker, const glm::dvec3 &feet, WalkTo &to, Sim::Reason reason)
{
	if (to.state != WalkState::Going)
		return;
	to.state = WalkState::Blocked;
	to.mark = feet;
	world.Events().Emit(WalkBlocked{walker, std::move(reason)});
}
} // namespace


std::vector<Blocker> BlockersOn(
    const entt::registry &world, const Physics::PhysicsWorld &physics, std::uint64_t frame,
    const Sim::Transform &on)
{
	const glm::dquat back = glm::conjugate(on.orientation);
	std::vector<Blocker> blockers;
	for (const entt::entity entity :
	     Sim::InEntityOrder<Blocks, Physics::Body, Sim::Transform, Sim::InFrame>(world))
	{
		if (world.get<const Sim::InFrame>(entity).frame != frame)
			continue;
		const auto [least, greatest] =
		    physics.ShapeBounds(world.get<const Physics::Body>(entity).shape);
		const auto &at = world.get<const Sim::Transform>(entity);
		if (std::optional<Blocker> blocker = BoxBlocker(
		        least, greatest, {back * (at.position - on.position), back * at.orientation}))
			blockers.push_back(std::move(*blocker));
	}
	return blockers;
}


// A character as the step begins, and what its walk becomes in it.
struct Walking::Person
{
	entt::entity entity{entt::null};
	std::uint64_t frame{0};

	// In its frame.
	Sim::Transform at;
	double lift{0.0};
	double radius{0.0};
	double height{0.0};

	// Over the ground, in its frame's axes.
	glm::dvec3 velocity{0.0};

	// What follows is a walker's: its mesh, null for any other character, and where that is; its feet
	// in the mesh's axes, and its walk, if it is on one.
	const Walker *pWalker{nullptr};
	const NavigationMesh *pMesh{nullptr};
	Sim::Transform on;
	glm::dvec3 feet{0.0};
	std::optional<WalkTo> to;

	// The one it makes way for.
	std::optional<std::size_t> asideFor;

	// Put by with its ground, where it waits.
	bool stopped{false};

	bool Walks() const
	{
		return pMesh != nullptr && to && !stopped &&
		       (to->state == WalkState::Going || to->state == WalkState::Blocked);
	}

	// Where it made way to.
	bool StandsAside() const
	{
		return to->end == WalkEnd::Aside && to->corners == 1 &&
		       glm::length(Across(to->corner - feet)) <= radius;
	}

	// Whose turn it is of two who are in each other's way: the first by entity, and whoever makes way
	// for one goes in its place.
	entt::entity Turn() const
	{
		return to->end == WalkEnd::Aside && to->asideFor != entt::null ? to->asideFor : entity;
	}

	glm::dvec3 InMesh(const glm::dvec3 &place) const
	{
		return glm::conjugate(on.orientation) * (place - on.position);
	}

	bool SameGround(const Person &other) const
	{
		return pMesh == other.pMesh && frame == other.frame && pWalker->on == other.pWalker->on;
	}

	double Reach(const Person &other) const
	{
		return radius + other.radius;
	}

	// How far across a place is from the way this one knows of, which it has.
	double FromWay(const glm::dvec3 &place) const
	{
		const double first = ToStretch(place, feet, to->corner);
		return to->corners < 2 ? first : std::min(first, ToStretch(place, to->corner, to->after));
	}

	// A place so far further along that way than another place is, and on in a straight line past its
	// end; and so far to its right.
	glm::dvec3 AlongWay(const glm::dvec3 &place, double further, double beside) const
	{
		glm::dvec3 from = feet;
		glm::dvec3 end = to->corner;
		glm::dvec3 way = Direction(Across(end - from));
		double along = glm::dot(Across(place - from), way) + further;
		const double length = glm::length(Across(end - from));
		if (to->corners > 1 && along > length)
		{
			from = end;
			end = to->after;
			along -= length;
			way = Direction(Across(end - from));
		}

		// Its height is no better known past the end.
		const double whole = glm::length(Across(end - from));
		const double share = whole > 0.0 ? std::min(along / whole, 1.0) : 1.0;
		glm::dvec3 found = from + (way * along) + (glm::cross(way, kUp) * beside);
		found.y = glm::mix(from.y, end.y, share);
		return found;
	}
};


Walking::Walking(
    const Physics::PhysicsWorld &physics, const Spatial::FrameIndices &indices, NavigationMeshes meshes)
    : m_physics{physics}, m_indices{indices}, m_meshes{std::move(meshes)}
{
}


Walking &Walking::Attach(
    Sim::SimWorld &world, const Physics::PhysicsWorld &physics, const Spatial::FrameIndices &indices,
    NavigationMeshes meshes)
{
	RegisterTypes();

	// Shared by the commands and the system, which the world keeps for as long as it lives.
	std::shared_ptr<Walking> walking{new Walking{physics, indices, std::move(meshes)}};
	world.RegisterComponent<Walker>();
	world.RegisterComponent<WalkTo>();
	world.RegisterComponent<Blocks>();
	world.RegisterCommand<SetWalk>(
	    [walking](Sim::SimWorld &target, const SetWalk &command)
	    {
		    entt::registry &registry = target.Registry();
		    if (!registry.valid(command.walker))
			    return;
		    const auto refuse = [&](Sim::Reason reason)
		    { target.Events().Emit(WalkRefused{command.sender, command.walker, std::move(reason)}); };
		    if (!Sim::MayCommand(registry, command.walker, command.sender))
			    return refuse(Sim::MakeReason(Reason::NotController));
		    const auto *pWalker = registry.try_get<Walker>(command.walker);
		    walking->Hold(registry);
		    const NavigationMesh *pMesh = pWalker == nullptr ? nullptr : walking->MeshOf(*pWalker);
		    if (pMesh == nullptr)
			    return refuse(NoSuchMesh(pWalker == nullptr ? std::string{} : pWalker->mesh));
		    if (!pMesh->Nearest(command.destination, kDestinationReach) &&
		        !walking->Beyond(
		            registry, *pWalker, Sim::FrameOf(registry, command.walker), command.destination))
			    return refuse(Sim::MakeReason(Reason::NotOnMesh));
		    WalkTo to;
		    to.destination = command.destination;
		    to.due = to.marked = target.Clock().Step();
		    registry.emplace_or_replace<WalkTo>(command.walker, to);
	    });
	world.RegisterCommand<ClearWalk>(
	    [](Sim::SimWorld &target, const ClearWalk &command)
	    {
		    entt::registry &registry = target.Registry();
		    if (!registry.valid(command.walker))
			    return;
		    if (!Sim::MayCommand(registry, command.walker, command.sender))
		    {
			    target.Events().Emit(
			        WalkRefused{
			            command.sender, command.walker, Sim::MakeReason(Reason::NotController)});
			    return;
		    }
		    if (registry.remove<WalkTo>(command.walker) != 0)
			    registry.emplace_or_replace<Physics::CharacterControls>(command.walker);
	    });
	Ecs::SystemDescription system{
	    std::string{kSystemName},
	    Ecs::TickPhase::Simulation,
	    Ecs::Access::Of<
	        Walker, Blocks, Physics::Body, Physics::CharacterState, Physics::Piece, Physics::Stopped,
	        Sim::InFrame>()
	        .Writing<WalkTo, Physics::CharacterControls, Sim::Transform, Sim::EventQueue>(),
	    {std::string{Spatial::FrameIndices::kSystemName}},
	    [walking, &world](entt::registry & /*registry*/, double /*fixedStep*/)
	    { walking->Step(world); }};
	system.before = {std::string{Physics::kFlightSystemName}};
	system.afterIfRegistered = {std::string{Physics::kKeepersSystemName}};
	world.RegisterSystem(
	    std::move(system), {.next = [](const Sim::SimWorld &target)
	                        {
		                        const auto walks = target.Registry().view<const Walker, const WalkTo>();
		                        return walks.begin() == walks.end()
		                                   ? std::numeric_limits<std::uint64_t>::max()
		                                   : target.Clock().Step();
	                        }});
	return *walking;
}


Walking &Walking::Attach(
    Sim::SimWorld &world, Physics::PhysicsWorld &physics, const Spatial::FrameIndices &indices,
    NavigationMeshes meshes, PiecedMeshes pieced)
{
	Walking &walking = Attach(world, std::as_const(physics), indices, std::move(meshes));
	if (pieced.empty())
		return walking;
	for (const auto &[name, mesh] : pieced)
		walking.m_held.emplace(name, Held{mesh, {}, nullptr});

	// A part a mesh, in the order of m_held.
	walking.m_companion = physics.ReadWithPieces(
	    [pieced = std::move(pieced)](const std::string &piece)
	    {
		    auto parts = std::make_shared<NavigationParts>();
		    for (const auto &[name, mesh] : pieced)
			    parts->push_back(mesh.read(piece));
		    return parts;
	    });
	return walking;
}


void Walking::Hold(const entt::registry &registry)
{
	if (m_held.empty())
		return;
	std::vector<std::pair<std::string_view, std::shared_ptr<const NavigationParts>>> here;
	for (const auto [entity, piece, body] :
	     registry.view<const Physics::Piece, const Physics::Body>().each())
		if (piece.held)
			here.emplace_back(
			    body.shape, std::static_pointer_cast<const NavigationParts>(
			                    m_physics.ReadWith(body.shape, m_companion)));
	std::ranges::sort(here);

	// One in two frames is one part.
	const auto again = std::ranges::unique(here);
	here.erase(again.begin(), again.end());
	std::size_t index = 0;
	for (auto &[name, held] : m_held)
	{
		NavigationParts parts;
		for (const auto &[piece, read] : here)
			if (read && (*read)[index])
				parts.push_back((*read)[index]);
		++index;
		if (held.pMesh && parts == held.parts)
			continue;
		std::vector<NavigationMesh::Beyond> beyond;
		for (const auto [entity, piece, body, at] :
		     registry.view<const Physics::Piece, const Physics::Body, const Sim::Transform>().each())
			if (!piece.held)
			{
				const auto [least, greatest] = m_physics.ShapeBounds(body.shape);
				beyond.emplace_back(
				    glm::dvec2{at.position.x + least.x, at.position.z + least.z},
				    glm::dvec2{at.position.x + greatest.x, at.position.z + greatest.z});
			}
		held.pMesh = std::make_shared<const NavigationMesh>(
		    name, held.mesh.walker, parts, held.mesh.links, beyond);
		held.parts = std::move(parts);
		std::erase_if(
		    m_shut, [&](const auto &shut) { return std::get<std::string>(shut.first) == name; });
	}
}


bool Walking::Beyond(
    const entt::registry &registry, const Walker &walker, std::uint64_t frame,
    const glm::dvec3 &place) const
{
	if (walker.on != entt::null || !m_held.contains(walker.mesh) || !Math::IsFinite(place))
		return false;
	for (const auto [entity, piece, body, at] :
	     registry.view<const Physics::Piece, const Physics::Body, const Sim::Transform>().each())
	{
		if (piece.held || Sim::FrameOf(registry, entity) != frame)
			continue;
		const auto [least, greatest] = m_physics.ShapeBounds(body.shape);
		const glm::dvec3 local = glm::conjugate(at.orientation) * (place - at.position);
		if (local.x >= least.x && local.x <= greatest.x && local.z >= least.z && local.z <= greatest.z)
			return true;
	}
	return false;
}


const NavigationMesh *Walking::MeshOf(const Walker &walker) const
{
	if (const auto found = m_meshes.find(walker.mesh); found != m_meshes.end())
		return found->second.get();
	const auto held = m_held.find(walker.mesh);
	return held == m_held.end() ? nullptr : held->second.pMesh.get();
}


void Walking::Step(Sim::SimWorld &world)
{
	ZoneScopedN("Ai::Walking::Step");
	entt::registry &registry = world.Registry();
	const auto walks = registry.view<const Walker, const WalkTo>();
	if (walks.begin() == walks.end())
		return;
	Hold(registry);
	std::vector<Person> people = People(registry);
	const std::uint64_t step = world.Clock().Step();
	for (Person &person : people)
	{
		if (!person.to || person.pWalker == nullptr)
			continue;
		WalkTo &to = *person.to;
		if (person.pMesh == nullptr)
		{
			Block(world, person.entity, person.feet, to, NoSuchMesh(person.pWalker->mesh));
			continue;
		}
		if (const entt::entity on = person.pWalker->on; on != entt::null)
		{
			const auto *pFrame = registry.valid(on) ? registry.try_get<Sim::InFrame>(on) : nullptr;
			const auto *pAt = registry.valid(on) ? registry.try_get<Sim::Transform>(on) : nullptr;
			if (pFrame == nullptr || pAt == nullptr || pFrame->frame != person.frame)
			{
				const bool gone = pFrame == nullptr || pAt == nullptr;
				Block(
				    world, person.entity, person.feet, to,
				    Sim::MakeReason(gone ? Reason::DestinationGone : Reason::DestinationOtherFrame));
				person.pMesh = nullptr;
				continue;
			}
			person.on = *pAt;
		}
		person.feet = person.InMesh(person.at.position - (person.at.orientation * (kUp * person.lift)));


		// Across, as one that falls gets no further.
		if (glm::length(Across(person.feet - to.mark)) >= kMovedOn || person.StandsAside() ||
		    person.stopped)
		{
			to.mark = person.feet;
			to.marked = step;
			if (to.state == WalkState::Blocked)
				to.state = WalkState::Going;
		}
		if (to.end == WalkEnd::Aside && !person.StandsAside())
			to.due = to.marked + kAside;
	}
	MakeWay(people, step);
	LookForWays(world, people);
	GetOn(world, people);
	Walk(world, people);
	for (const Person &person : people)
		if (person.to)
			registry.replace<WalkTo>(person.entity, *person.to);
}


std::vector<Walking::Person> Walking::People(const entt::registry &registry) const
{
	std::vector<Person> people;
	for (const entt::entity entity :
	     Sim::InEntityOrder<Physics::CharacterState, Physics::Body, Sim::Transform, Sim::InFrame>(
	         registry))
	{
		const auto [least, greatest] =
		    m_physics.ShapeBounds(registry.get<const Physics::Body>(entity).shape);
		Person &person = people.emplace_back();
		person.entity = entity;
		person.frame = registry.get<const Sim::InFrame>(entity).frame;
		person.at = registry.get<const Sim::Transform>(entity);
		person.lift = -double{least.y};
		person.radius = double{greatest.x - least.x} / 2.0;
		person.height = double{greatest.y - least.y};
		person.velocity = person.at.orientation *
		                  glm::dvec3{registry.get<const Physics::CharacterState>(entity).locomotion};
		person.pWalker = registry.try_get<const Walker>(entity);
		if (person.pWalker == nullptr)
			continue;
		person.pMesh = MeshOf(*person.pWalker);
		person.stopped = registry.all_of<Physics::Stopped>(entity);
		if (const auto *pTo = registry.try_get<const WalkTo>(entity))
			person.to = *pTo;
	}
	return people;
}


void Walking::MakeWay(std::vector<Person> &people, std::uint64_t step) const
{
	for (std::size_t first = 0; first < people.size(); ++first)
	{
		const Person &held = people[first];
		if (!held.Walks() || held.asideFor || held.to->corners == 0 || step - held.to->marked < kHeldUp)
			continue;
		const glm::dvec3 way = Direction(Across(held.to->corner - held.feet));
		for (std::size_t index = 0; index < people.size(); ++index)
		{
			Person &other = people[index];
			if (index == first || other.pMesh == nullptr || !other.to || other.stopped ||
			    other.asideFor || other.to->end == WalkEnd::Aside ||
			    other.to->state == WalkState::AtLink || !held.SameGround(other))
				continue;
			const glm::dvec3 off = other.feet - held.feet;
			const double reach = held.Reach(other) + kClear;
			if (std::abs(off.y) >= held.height || glm::length(Across(off)) > kWayCleared ||
			    glm::dot(Across(off), way) <= 0.0)
				continue;
			if (held.FromWay(other.feet) >= reach)
				continue;
			if (other.to->state == WalkState::Going)
			{
				const glm::dvec3 its = Direction(Across(other.to->corner - other.feet));
				if (other.Turn() <= held.Turn() ||
				    (other.to->corners > 0 && glm::dot(its, way) > kSameWay))
					continue;
			}

			// Whoever has arrived where it is going keeps the place (GetOn).
			else if (
			    other.to->state == WalkState::Arrived && held.to->end == WalkEnd::Destination &&
			    glm::length(Across(held.to->destination - other.feet)) <
			        reach + double{held.pWalker->arrival})
				continue;
			other.asideFor = first;
			other.to->due = step;
		}
	}
}


void Walking::LookForWays(Sim::SimWorld &world, std::vector<Person> &people)
{
	const std::uint64_t step = world.Clock().Step();
	std::vector<std::size_t> due;
	for (std::size_t index = 0; index < people.size(); ++index)
		if (people[index].pMesh != nullptr && people[index].to && people[index].to->due <= step &&
		    (people[index].Walks() || people[index].asideFor))
			due.push_back(index);
	std::ranges::stable_sort(due, {}, [&](std::size_t index) { return people[index].to->due; });
	due.resize(std::min(due.size(), kMostWays));
	if (due.empty())
		return;

	const entt::registry &registry = world.Registry();
	std::erase_if(
	    m_shut,
	    [&](const auto &shut)
	    {
		    const entt::entity on = std::get<entt::entity>(shut.first);
		    return on != entt::null && !registry.valid(on);
	    });
	std::vector<const Shut *> shuts;
	std::map<std::tuple<std::string_view, entt::entity, std::uint64_t>, const Shut *> looked;
	for (const std::size_t index : due)
	{
		const Person &person = people[index];
		const Shut *&pShut = looked[{person.pWalker->mesh, person.pWalker->on, person.frame}];
		if (pShut == nullptr)
		{
			Shut &shut = m_shut[{person.pWalker->mesh, person.pWalker->on, person.frame}];
			std::vector<Blocker> blockers = BlockersOn(registry, m_physics, person.frame, person.on);
			if (blockers != shut.blockers)
			{
				shut.cuts = NavigationCuts{*person.pMesh, blockers};
				shut.blockers = std::move(blockers);
			}
			pShut = &shut;
		}
		shuts.push_back(pShut);
	}

	struct Found
	{
		// None for one off the mesh, and for one with nowhere to make way to.
		std::optional<Way> way;

		// Where one that has strayed gets back onto the mesh.
		std::optional<glm::dvec3> onto;
	};
	const auto look = [&](std::size_t item) -> Found
	{
		const Person &person = people[due[item]];
		const NavigationMesh &mesh = *person.pMesh;
		const NavigationCuts &cuts = shuts[item]->cuts;
		if (!person.asideFor)
		{
			const std::optional<NavigationPlace> from = mesh.Nearest(person.feet, kOffMesh, cuts);
			if (!from)
				return {};
			const glm::dvec3 &destination = person.to->destination;

			// Asked first, or the edge of what is held would do for a place just past it.
			const std::optional<NavigationPlace> to =
			    Beyond(registry, *person.pWalker, person.frame, destination)
			        ? NavigationPlace{NavigationMesh::kNoPolygon, destination}
			        : mesh.Nearest(destination, kOffMesh, cuts);
			Found found;
			if (to)
				found.way = mesh.FindWay(*from, *to, cuts);
			else
				found.way = Way{{from->point}, 0.0, false, {}};

			// Where something stands on it, beside that is not there.
			if (to && to->polygon != NavigationMesh::kNoPolygon && !cuts.Empty())
				if (const std::optional<NavigationPlace> bare = mesh.Nearest(destination, kOffMesh);
				    bare &&
				    glm::length(Across(to->point - bare->point)) > double{person.pWalker->arrival})
					found.way->whole = false;
			if (glm::length(Across(from->point - person.feet)) > kStrayed)
				found.onto = from->point;
			return found;
		}

		// Round the one it makes way for, to the nearest place clear of that one's way and of
		// everybody.
		const Person &held = people[*person.asideFor];
		std::vector<Blocker> blockers = shuts[item]->blockers;
		const auto wide = static_cast<float>(held.radius);
		if (std::optional<Blocker> body = BoxBlocker(
		        {-wide, 0.0f, -wide}, {wide, static_cast<float>(held.height), wide}, {held.feet}))
			blockers.push_back(std::move(*body));
		const NavigationCuts round{mesh, blockers};
		const std::optional<NavigationPlace> from = mesh.Nearest(person.feet, kOffMesh, round);
		if (!from)
			return {};
		const auto clear = [&](const glm::dvec3 &place)
		{
			return held.FromWay(place) >= person.Reach(held) + kClear &&
			       std::ranges::none_of(
			           people,
			           [&](const Person &other)
			           {
				           return &other != &person && other.pMesh != nullptr &&
				                  person.SameGround(other) &&
				                  std::abs(other.feet.y - place.y) < person.height &&
				                  glm::length(Across(other.feet - place)) < person.Reach(other);
			           });
		};
		Found found;
		for (const double further : kFurther)
		{
			// Nothing further is nearer.
			if (found.way && found.way->cost <= further)
				break;
			for (const double beside : kBeside)
			{
				const std::optional<NavigationPlace> to = mesh.Nearest(
				    held.AlongWay(person.feet, further, beside * (person.Reach(held) + kClear)),
				    kNearIt, round);
				if (!to || !clear(to->point))
					continue;
				Way way = mesh.FindWay(*from, *to, round);
				if (way.whole && !way.link && (!found.way || way.cost < found.way->cost))
					found.way = std::move(way);
			}
		}
		return found;
	};
	const auto take = [&](std::size_t item, const Found &found)
	{
		Person &person = people[due[item]];
		WalkTo &to = *person.to;
		to.due = step + kLookAgain;
		if (!found.way)
		{
			// One with nowhere to make way to goes on as it was.
			if (!person.asideFor)
			{
				to.corners = 0;
				Block(world, person.entity, person.feet, to, Sim::MakeReason(Reason::OffMesh));
			}
			return;
		}
		const Way &way = *found.way;
		std::vector<glm::dvec3> corners;
		if (found.onto)
			corners.push_back(*found.onto);
		const std::size_t known = way.link ? way.link->corner + 1 : way.corners.size();
		corners.insert(
		    corners.end(), way.corners.begin(),
		    way.corners.begin() + static_cast<std::ptrdiff_t>(known));
		to.corners = static_cast<std::uint8_t>(std::min<std::size_t>(corners.size(), 2));
		to.corner = corners.front();
		to.after = corners[to.corners - std::size_t{1}];
		if (person.asideFor)
		{
			to.end = WalkEnd::Aside;
			to.asideFor = people[*person.asideFor].Turn();
			to.state = WalkState::Going;
			to.marked = step;
			to.due = step + kAside;
			return;
		}
		if (corners.size() > to.corners)
			to.end = WalkEnd::Turn;
		else if (way.link)
		{
			to.end = WalkEnd::Link;
			to.link = way.link->link;
			to.back = way.link->back;
		}
		else
			to.end = way.whole ? WalkEnd::Destination : WalkEnd::Short;
	};
	world.ComputeThenApply(due.size(), 1, look, take);
}


void Walking::GetOn(Sim::SimWorld &world, std::vector<Person> &people) const
{
	const std::uint64_t step = world.Clock().Step();
	for (Person &person : people)
	{
		if (!person.Walks() || person.to->corners == 0)
			continue;
		WalkTo &to = *person.to;
		const double pass = std::max(
		    person.radius * kPassShare, double{person.pWalker->speed} * world.FixedStep() * kPassSteps);
		if (to.corners == 2 && glm::length(Across(to.corner - person.feet)) <= pass)
		{
			to.corner = to.after;
			to.corners = 1;
			if (to.end == WalkEnd::Turn)
				to.due = std::min(to.due, step + 1);
		}
		const double left = glm::length(Across(to.corner - person.feet));
		if (to.corners == 1 && to.end == WalkEnd::Destination)
		{
			const bool taken = step - to.marked >= kHeldUp && left <= kTaken &&
			                   std::ranges::any_of(
			                       people,
			                       [&](const Person &other)
			                       {
				                       return &other != &person && other.pMesh != nullptr && other.to &&
				                              other.to->state == WalkState::Arrived &&
				                              person.SameGround(other) &&
				                              glm::distance(other.feet, person.feet) <
				                                  person.Reach(other) + (2.0 * kClear);
			                       });
			if (left <= double{person.pWalker->arrival} || taken)
			{
				to.state = WalkState::Arrived;
				world.Events().Emit(WalkArrived{person.entity});
				continue;
			}
		}
		if (to.corners == 1 && to.end == WalkEnd::Link && left <= pass)
		{
			// Content may have lost it since the walker was saved.
			const std::vector<NavigationLink> &links = person.pMesh->Links();
			if (to.link >= links.size())
			{
				to.due = step;
				continue;
			}
			const NavigationLink &link = links[to.link];
			to.state = WalkState::AtLink;
			world.Events().Emit(WalkerAtLink{person.entity, link.kind, to.back ? link.from : link.to});
			continue;
		}
		if (to.corners == 1 && to.end == WalkEnd::Short && left <= 2.0 * pass)
			Block(world, person.entity, person.feet, to, Sim::MakeReason(Reason::NoWay));
		else if (step - to.marked >= kSilent)
			Block(world, person.entity, person.feet, to, Sim::MakeReason(Reason::InTheWay));
	}
}


void Walking::Walk(Sim::SimWorld &world, std::vector<Person> &people) const
{
	const double fixedStep = world.FixedStep();

	// The velocity each walks at, in its mesh's axes.
	const auto velocityOf = [&](std::size_t index) -> glm::dvec3
	{
		const Person &person = people[index];
		if (!person.Walks() || person.to->corners == 0)
			return glm::dvec3{0.0};
		const WalkTo &to = *person.to;
		const glm::dvec3 left = Across(to.corner - person.feet);
		const double distance = glm::length(left);
		const double most = person.pWalker->speed;
		const double speed =
		    to.corners == 1 && to.end != WalkEnd::Turn ? std::min(most, distance * kSettle) : most;
		if (!(speed > 0.0) || distance <= 0.0)
			return glm::dvec3{0.0};
		const glm::dvec3 ahead = left / distance;
		const glm::dvec3 right = glm::cross(ahead, kUp);

		struct Near
		{
			glm::dvec3 offset{0.0};
			glm::dvec3 velocity{0.0};
			double reach{0.0};
			bool turns{false};
		};
		std::vector<Near> near;
		glm::dvec3 push{0.0};
		if (const Spatial::Octree *pIndex = m_indices.Find(person.frame))
			for (const entt::entity entity : pIndex->QuerySphere(person.at.position, kSight))
			{
				const auto found = std::ranges::lower_bound(people, entity, {}, &Person::entity);
				if (found == people.end() || found->entity != entity || entity == person.entity)
					continue;
				const glm::dvec3 offset =
				    person.InMesh(found->at.position - (found->at.orientation * (kUp * found->lift))) -
				    person.feet;
				if (std::abs(offset.y) >= person.height)
					continue;
				near.push_back(
				    {Across(offset), Across(glm::conjugate(person.on.orientation) * found->velocity),
				     person.Reach(*found) + kApart, found->Walks()});
				const double off = glm::length(near.back().offset);
				if (off < near.back().reach && off > 0.0)
					push -= near.back().offset / off;
			}
		if (near.empty())
			return ahead * speed;

		// How soon the velocity walks into any of them, from 0 for not in the seconds it looks ahead to
		// 1 for now. One who turns aside too is taken to do half of it (van den Berg's reciprocal
		// velocity obstacles).
		const glm::dvec3 going = Across(glm::conjugate(person.on.orientation) * person.velocity);
		const auto collision = [&](const glm::dvec3 &velocity)
		{
			double worst = 0.0;
			for (const Near &other : near)
			{
				const glm::dvec3 closing =
				    other.turns ? (velocity * 2.0) - going - other.velocity : velocity - other.velocity;
				const double along = glm::dot(closing, other.offset);
				if (along <= 0.0)
					continue;
				const double gap = glm::dot(other.offset, other.offset) - (other.reach * other.reach);
				if (gap <= 0.0)
				{
					worst = 1.0;
					continue;
				}
				const double squared = glm::dot(closing, closing);
				const double root = (along * along) - (squared * gap);
				if (root > 0.0)
					worst = std::max(worst, 1.0 - ((along - std::sqrt(root)) / squared / kAhead));
			}
			return worst;
		};
		const glm::dvec3 desired = ahead * speed;
		glm::dvec3 best = desired;
		double least = std::numeric_limits<double>::infinity();
		const auto consider = [&](const glm::dvec3 &velocity, double against)
		{
			const double cost = (glm::distance(velocity, desired) / speed) + against +
			                    (kCollision * collision(velocity));
			if (cost < least)
			{
				least = cost;
				best = velocity;
			}
		};
		for (const double share : kShares)
		{
			consider(desired * share, 0.0);
			for (const auto &[cosine, sine] : kTurns)
				for (const double side : {1.0, -1.0})
					consider(
					    ((ahead * cosine) + (right * (sine * side))) * (speed * share),
					    side > 0.0 ? 0.0 : kLeftward);
		}
		consider(glm::dvec3{0.0}, 0.0);
		if (glm::dot(push, push) > 0.0)
			consider(Direction(push) * (speed * kShares.back()), 0.0);
		return best;
	};
	entt::registry &registry = world.Registry();
	const auto walk = [&](std::size_t index, const glm::dvec3 &velocity)
	{
		const Person &person = people[index];
		if (!person.to || person.pWalker == nullptr)
			return;
		glm::dquat orientation = person.at.orientation;
		const glm::dvec3 over = person.on.orientation * velocity;
		if (glm::dot(over, over) > kFacing * kFacing)
		{
			const glm::dvec3 up = orientation * kUp;
			const glm::dvec3 facing = orientation * glm::dvec3{0.0, 0.0, -1.0};
			const double turn =
			    std::atan2(glm::dot(glm::cross(facing, over), up), glm::dot(facing, over));
			const double most = kTurning * fixedStep;
			orientation =
			    glm::normalize(glm::angleAxis(std::clamp(turn, -most, most), up) * orientation);
			registry.get<Sim::Transform>(person.entity).orientation = orientation;
		}

		// Never upward, which would be a jump.
		const glm::dvec3 own = Across(glm::conjugate(orientation) * over);
		registry.emplace_or_replace<Physics::CharacterControls>(
		    person.entity, Physics::CharacterControls{glm::vec3{own}});
	};
	constexpr std::size_t kGrain = 8;
	world.ComputeThenApply(people.size(), kGrain, velocityOf, walk);
}
} // namespace Jettison::Ai
