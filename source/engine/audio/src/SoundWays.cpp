#include <jettison/audio/Rooms.h>

#include <algorithm>
#include <cmath>
#include <functional>
#include <limits>
#include <utility>

#include <glm/glm.hpp>

// How a sound comes to the listener by the doors between them: Rooms::WayOf and what it is made of. No
// step is heard as either goes about, for each number here goes over into the next: a place is on one
// side of a door or the other by the door's middle, where the way by it is the straight line.
namespace Jettison::Audio
{
namespace
{
// How far past a door's box a place is still on one side of it or the other, whatever boxes it is in:
// as far as a room may begin from its door.
constexpr double kPastDoor = 0.5;

// The most doors a sound comes through, past which it has long been too faint.
constexpr std::size_t kMostDoors = 8;

// How many metres longer the way by one door may be than by another and still be heard, less and less:
// where the listener walks from the one's to the other's, some half a second of it. And how much of
// what the shortest is over the straight line that is at most, so that nothing else is heard in a
// doorway.
constexpr double kAlike = 1.5;
constexpr double kAlikeOverStraight = 2.0;

// How many metres a door that is all but shut puts on the way as it is held against others, by the
// logarithm of how far open it is: one half open, 2.8.
constexpr double kShutMetres = 4.0;

// How near a door that is partly shut it is half as shut, by that logarithm, being open to whoever is
// in it.
constexpr double kBesideDoor = 1.0;

// How far in from a door's frame what stands before it is looked for, so as not to meet the wall.
constexpr double kFromFrame = 0.15;

// Two places are one nearer than this, and have no way from the one to the other.
constexpr double kOnePlace = 1e-3;

// How often a way through several doors is pulled tight: to a five-hundredth of the shortest.
constexpr int kPulls = 3;


double Turn(const glm::dvec3 &from, const glm::dvec3 &to)
{
	return std::atan2(glm::length(glm::cross(from, to)), glm::dot(from, to));
}
} // namespace


glm::dvec3 Rooms::Opening::Within(const glm::dvec3 &place) const
{
	return (place - middle) * axes;
}


double Rooms::Opening::Distance(const glm::dvec3 &place) const
{
	const glm::dvec3 in = Within(place);
	const glm::dvec2 past = glm::max(glm::abs(glm::dvec2{in}) - glm::dvec2{half}, 0.0);
	return glm::length(glm::dvec3{past, in.z});
}


// The straight line's, where that goes through; or by the frame, where each way along it the shortest
// is in proportion to how far the two are from that line.
glm::dvec3 Rooms::Opening::Crossing(const glm::dvec3 &from, const glm::dvec3 &to) const
{
	const glm::dvec3 a = Within(from);
	const glm::dvec3 b = Within(to);
	const auto share = [](double before, double after)
	{ return before + after > 0.0 ? before / (before + after) : 0.5; };
	const glm::dvec2 straight =
	    glm::mix(glm::dvec2{a}, glm::dvec2{b}, share(std::abs(a.z), std::abs(b.z)));
	const glm::dvec2 most{half};
	glm::dvec2 at = glm::clamp(straight, -most, most);
	if (at != straight)
		for (const int axis : {0, 1})
		{
			const int other = 1 - axis;
			const double before = glm::length(glm::dvec2{a[other] - at[other], a.z});
			const double after = glm::length(glm::dvec2{b[other] - at[other], b.z});
			at[axis] =
			    std::clamp(std::lerp(a[axis], b[axis], share(before, after)), -most[axis], most[axis]);
		}
	return middle + axes * glm::dvec3{at, 0.0};
}


// The room with walls a place is in, or kOpen: by a door it is in or beside, by the side of its middle,
// or by the smallest box.
std::size_t Rooms::WalledRoomAt(const glm::dvec3 &place) const
{
	std::size_t room = kOpen;
	double nearest = std::numeric_limits<double>::infinity();
	for (const Door &door : m_doors)
	{
		if (!door.shape.Near(place, kPastDoor))
			continue;
		const glm::dvec3 in = door.opening.Within(place);
		const glm::dvec3 to = glm::abs(in);
		const glm::dvec3 &half = door.opening.half;
		if (to.x > half.x || to.y > half.y || to.z > half.z + kPastDoor || to.z >= nearest)
			continue;
		nearest = to.z;
		room = door.rooms[in.z > 0.0 ? 1 : 0];
	}
	if (std::isfinite(nearest))
		return room;
	nearest = kBesideBox;
	for (const Box &box : m_boxes)
	{
		if (!m_rooms[box.room].walled || !box.shape.Near(place, kBesideBox))
			continue;
		const double outside = glm::length(
		    glm::max(glm::abs((place - box.shape.middle) * box.shape.axes) - box.shape.half, 0.0));
		if (outside == 0.0)
			return box.room;
		if (outside < nearest)
		{
			nearest = outside;
			room = box.room;
		}
	}
	return room;
}


// The shortest ways from the listener to every door, from the nearest on, by the doors' middles: so
// which doors lie between two of them does not hang on where the listener stands. shortcut: each door
// is held against every other of its room, and the open air is one room: fine for a building, some
// microseconds, and for a street of hundreds of open doors a grid is wanted.
void Rooms::FindLegs()
{
	m_legsFound = true;
	m_legs.clear();
	m_legsTo.clear();
	m_ahead.clear();
	m_tryable.clear();
	std::array<std::size_t, kLegsADoor> none{};
	none.fill(kOpen);
	m_firsts.assign(m_doors.size(), none);
	const auto known = [this](const Leg &leg)
	{
		const auto &firsts = m_firsts[leg.door];
		return firsts.back() != kOpen || std::ranges::find(firsts, leg.first) != firsts.end();
	};
	const auto doorsOf = [this](std::size_t room)
	{
		return std::ranges::equal_range(
		    m_doorsOf, room, {}, &std::pair<std::size_t, std::size_t>::first);
	};
	const auto goBy = [&](Leg leg, std::size_t from)
	{
		const Door &door = m_doors[leg.door];
		leg.to = door.rooms[door.rooms[0] == from ? 1 : 0];

		// Nothing has a way back to where the listener is.
		if (leg.to == m_placeRoom)
			return;
		leg.length -= kShutMetres * door.opening.logOpen;
		++leg.doors;
		if (known(leg))
			return;
		m_ahead.emplace_back(leg.length, m_tryable.size());
		m_tryable.push_back(leg);
		std::ranges::push_heap(m_ahead, std::greater{});
	};
	for (const auto &[room, door] : doorsOf(m_placeRoom))
	{
		const double metres = m_doors[door].opening.Distance(m_place);
		goBy(
		    {.door = door,
		     .to = 0,
		     .first = door,
		     .before = kOpen,
		     .doors = 0,
		     .length = metres,
		     .least = metres},
		    m_placeRoom);
	}
	while (!m_ahead.empty())
	{
		std::ranges::pop_heap(m_ahead, std::greater{});
		const Leg leg = m_tryable[m_ahead.back().second];
		m_ahead.pop_back();
		if (known(leg))
			continue;
		*std::ranges::find(m_firsts[leg.door], kOpen) = leg.first;
		const std::size_t index = m_legs.size();
		m_legs.push_back(leg);
		m_legsTo.emplace_back(leg.to, index);
		if (leg.doors == kMostDoors)
			continue;
		const Opening &opening = m_doors[leg.door].opening;
		for (const auto &[room, door] : doorsOf(leg.to))
		{
			if (door == leg.door)
				continue;
			const Opening &next = m_doors[door].opening;
			const double metres = glm::distance(opening.middle, next.middle);
			goBy(
			    {.door = door,
			     .to = 0,
			     .first = leg.first,
			     .before = index,
			     .doors = leg.doors,
			     .length = leg.length + metres,
			     .least = leg.least + std::max(metres - opening.reach - next.reach, 0.0)},
			    leg.to);
		}
	}
	std::ranges::sort(m_legsTo);
}


// From the sound to the listener by a leg's doors, pulled tight.
Rooms::Tried Rooms::Try(const Leg &leg, const glm::dvec3 &sound) const
{
	std::array<const Opening *, kMostDoors> doors{};
	std::array<glm::dvec3, kMostDoors + 2> places{};
	const std::size_t count = leg.doors;
	places.front() = sound;
	places[count + 1] = m_place;
	const Leg *pLeg = &leg;
	for (std::size_t door = 0; door < count; ++door)
	{
		doors[door] = &m_doors[pLeg->door].opening;
		places[door + 1] = doors[door]->Crossing(sound, m_place);
		if (pLeg->before != kOpen)
			pLeg = &m_legs[pLeg->before];
	}
	for (int pull = 0; pull < kPulls && count > 1; ++pull)
		for (std::size_t step = 0; step < count; ++step)
		{
			const std::size_t door = pull % 2 == 0 ? step : count - 1 - step;
			places[door + 1] = doors[door]->Crossing(places[door], places[door + 2]);
		}

	Tried tried;
	SoundWay &way = tried.way;
	glm::dvec3 before{0.0};
	for (std::size_t place = 0; place <= count; ++place)
	{
		const glm::dvec3 on = places[place + 1] - places[place];
		const double metres = glm::length(on);
		way.metres += metres;
		if (metres < kOnePlace)
			continue;
		if (before != glm::dvec3{0.0})
			way.turn += Turn(before, on);
		before = on;
	}
	if (before != glm::dvec3{0.0})
		way.toward = -glm::normalize(before);

	double logOpen = 0.0;
	for (std::size_t door = 0; door < count; ++door)
	{
		double nearest = std::numeric_limits<double>::infinity();
		if (doors[door]->logOpen == 0.0)
			continue;
		if (door == 0)
			nearest = doors[door]->Distance(sound);
		if (door + 1 == count)
			nearest = std::min(nearest, doors[door]->Distance(m_place));
		logOpen +=
		    doors[door]->logOpen * (std::isfinite(nearest) ? nearest / (nearest + kBesideDoor) : 1.0);
	}
	way.open = std::exp(logOpen);
	tried.length = way.metres - kShutMetres * logOpen;

	const glm::dvec3 in = doors[count - 1]->middle - places[count];
	way.door = places[count] + in * std::min(kFromFrame / std::max(glm::length(in), kFromFrame), 1.0);
	return tried;
}


std::optional<SoundWay> Rooms::WayOf(const glm::dvec3 &sound)
{
	if (m_doors.empty() && !m_airless)
		return std::nullopt;
	const std::size_t room = WalledRoomAt(sound);
	if (m_airless && (room == kOpen || m_placeRoom == kOpen))
		return SoundWay{.door = {}, .carried = false};
	if (room == m_placeRoom)
		return std::nullopt;
	if (!m_legsFound)
		FindLegs();
	m_bounds.clear();
	for (const auto &[to, leg] :
	     std::ranges::equal_range(m_legsTo, room, {}, &std::pair<std::size_t, std::size_t>::first))
		m_bounds.emplace_back(
		    m_legs[leg].least + m_doors[m_legs[leg].door].opening.Distance(sound), leg);
	std::ranges::sort(m_bounds);
	m_tried.clear();
	const glm::dvec3 to = sound - m_place;
	const double straight = glm::length(to);
	double shortest = std::numeric_limits<double>::infinity();
	for (const auto &[least, leg] : m_bounds)
	{
		if (least >= shortest + std::min(kAlike, kAlikeOverStraight * (shortest - straight)))
			break;
		shortest = std::min(shortest, m_tried.emplace_back(Try(m_legs[leg], sound)).length);
	}

	if (m_tried.empty())
		return SoundWay{
		    .toward = straight > 0.0 ? to / straight : to,
		    .metres = straight,
		    .carried = !m_airless || m_rooms[room].structure == m_rooms[m_placeRoom].structure};
	const double alike = std::min(kAlike, kAlikeOverStraight * (shortest - straight));
	SoundWay way;
	double all = 0.0;
	double most = 0.0;
	for (const Tried &tried : m_tried)
	{
		const double longer = tried.length - shortest;
		if (longer > 0.0 && longer >= alike)
			continue;
		const double nearly = longer > 0.0 ? 1.0 - longer / alike : 1.0;
		const double weight = nearly * nearly;
		all += weight;
		way.toward += weight * tried.way.toward;
		way.metres += weight * tried.way.metres;
		way.turn += weight * tried.way.turn;
		way.open += weight * tried.way.open;
		if (weight > most)
		{
			most = weight;
			way.door = tried.way.door;
		}
	}
	way.toward /= all;
	way.metres /= all;
	way.turn /= all;
	way.open /= all;
	return way;
}
} // namespace Jettison::Audio
