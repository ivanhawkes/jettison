#include "Plan.h"

#include <glm/gtc/constants.hpp>

#include <algorithm>
#include <cmath>
#include <iterator>
#include <utility>

namespace Jettison::SoundLab
{
namespace
{
constexpr double kNorth = 0.0;
constexpr double kSouth = glm::pi<double>();
constexpr double kEast = -glm::half_pi<double>();
constexpr double kWest = glm::half_pi<double>();

// The yard: how far it goes from the tunnel's mouth, and to each side; how high the wall round it is,
// and the two buildings that answer a clap; and how thick what is out of doors is.
constexpr double kYardWest = 54.3;
constexpr double kYardEast = 134.3;
constexpr double kYardSide = 45.0;
constexpr double kYardWall = 3.0;
constexpr double kBuilding = 9.0;
constexpr double kYardThick = 0.3;
constexpr std::string_view kYardGround = "gravel";
constexpr std::string_view kYardStone = "concrete";

// Metres past a wall's plane within which a door is in that wall.
constexpr double kInWall = 2.0 * kShell;


Slab Between(
    std::size_t place, Side side, const glm::dvec3 &least, const glm::dvec3 &greatest,
    std::string_view surface = {})
{
	return {place, side, (least + greatest) / 2.0, glm::vec3{(greatest - least) / 2.0}, surface};
}


// One wall of a room, along X or Z, with its doorways left out: what is beside each and over it.
void AddWall(std::vector<Slab> &slabs, std::size_t index, int across, double way)
{
	const Place &place = Places()[index];
	const std::string_view axis = across == 0 ? "x" : "z";
	if (!place.mouth.empty() && place.mouth.substr(1) == axis && (place.mouth[0] == '+') == (way > 0.0))
		return;
	const int along = across == 0 ? 2 : 0;
	const double plane = way > 0.0 ? place.greatest[across] : place.least[across];

	// The walls along X have the corners.
	const double corner = along == 0 ? kShell : 0.0;
	glm::dvec3 least{0.0};
	glm::dvec3 greatest{0.0};
	least[across] = std::min(plane, plane + way * kShell);
	greatest[across] = std::max(plane, plane + way * kShell);
	const auto add = [&](double from, double to, double foot)
	{
		if (to <= from || foot >= place.greatest.y)
			return;
		least[along] = from;
		greatest[along] = to;
		least.y = foot;
		greatest.y = place.greatest.y;
		slabs.push_back(Between(index, Side::Walls, least, greatest));
	};
	std::vector<const DoorPlan *> doors;
	for (const DoorPlan &door : Doors())
		if (door.alongX == (across == 0) && std::abs(door.sill[across] - plane) < kInWall &&
		    door.sill[along] > place.least[along] && door.sill[along] < place.greatest[along])
			doors.push_back(&door);
	std::ranges::sort(doors, {}, [along](const DoorPlan *pDoor) { return pDoor->sill[along]; });
	double from = place.least[along] - corner;
	for (const DoorPlan *pDoor : doors)
	{
		const double start = pDoor->sill[along] - pDoor->width / 2.0;
		add(from, start, place.least.y);
		from = start + pDoor->width;
		add(start, from, place.least.y + pDoor->height);
	}
	add(from, place.greatest[along] + corner, place.least.y);
}


std::vector<Slab> LaySlabs()
{
	std::vector<Slab> slabs;
	std::size_t outside = 0;
	for (std::size_t index = 0; index < Places().size(); ++index)
	{
		const Place &place = Places()[index];
		if (place.room.empty())
		{
			outside = index;
			continue;
		}
		const glm::dvec3 rim{kShell, 0.0, kShell};
		const glm::dvec3 thick{0.0, kShell, 0.0};
		const glm::dvec3 top{0.0, place.greatest.y - place.least.y, 0.0};
		glm::dvec3 least = place.least - rim;
		glm::dvec3 greatest{place.greatest + rim - top};

		// Nothing stands past an open side for it to carry.
		if (place.mouth == "+x")
			greatest.x -= kShell;
		slabs.push_back(Between(index, Side::Floor, least - thick, greatest));
		slabs.push_back(Between(index, Side::Ceiling, least + top, greatest + top + thick));
		for (const int across : {0, 2})
			for (const double way : {-1.0, 1.0})
				AddWall(slabs, index, across, way);
	}

	const Place &tunnel = Places()[PlaceNamed("tunnel")];
	const auto add =
	    [&](Side side, const glm::dvec3 &least, const glm::dvec3 &greatest, std::string_view surface)
	{ slabs.push_back(Between(outside, side, least, greatest, surface)); };
	const double far = kYardEast + kYardThick;
	const double side = kYardSide + kYardThick;
	add(Side::Floor, {kYardWest, -kYardThick, -side}, {far, 0.0, side}, kYardGround);
	add(Side::Walls, {kYardWest, 0.0, -side}, {far, kBuilding, -kYardSide}, kYardStone);
	add(Side::Walls, {kYardWest, 0.0, kYardSide}, {far, kYardWall, side}, kYardStone);
	add(Side::Walls, {kYardEast, 0.0, -kYardSide}, {far, kBuilding, kYardSide}, kYardStone);

	// The tunnel's own shell stands between the two, and its wall over its mouth is of them too.
	const double jamb = tunnel.greatest.z + kShell;
	add(Side::Walls, {kYardWest - kYardThick, 0.0, -side}, {kYardWest, kBuilding, -jamb}, kYardStone);
	add(Side::Walls, {kYardWest - kYardThick, 0.0, jamb}, {kYardWest, kBuilding, side}, kYardStone);
	add(Side::Walls, {kYardWest - kYardThick, tunnel.greatest.y + kShell, -jamb},
	    {kYardWest, kBuilding, jamb}, kYardStone);
	return slabs;
}
} // namespace


const std::vector<Place> &Places()
{
	static const std::vector<Place> places{
	    {"corridor",
	     "Corridor",
	     {0.0, 0.0, -1.2},
	     {24.0, 2.6, 1.2},
	     "",
	     {1.0, 0.0, 0.0},
	     kEast,
	     {7.6, 0.0, -0.9},
	     kSouth},
	    {"hall",
	     "Hall",
	     {2.0, 0.0, -13.5},
	     {18.0, 7.0, -1.5},
	     "",
	     {10.0, 0.0, -2.6},
	     kNorth,
	     {11.7, 0.0, -5.4},
	     kSouth},
	    {"lounge",
	     "Lounge",
	     {2.0, 0.0, 1.5},
	     {8.0, 2.8, 6.5},
	     "",
	     {5.0, 0.0, 2.2},
	     kSouth,
	     {6.6, 0.0, 2.6},
	     kNorth},
	    {"washroom",
	     "Washroom",
	     {10.0, 0.0, 1.5},
	     {13.0, 2.4, 4.0},
	     "",
	     {11.5, 0.0, 1.9},
	     kSouth,
	     {12.35, 0.0, 3.3},
	     kNorth},
	    {"store",
	     "Clothes store",
	     {15.0, 0.0, 1.5},
	     {17.5, 2.4, 4.1},
	     "",
	     {16.2, 0.0, 1.9},
	     kSouth,
	     {16.85, 0.0, 3.4},
	     kNorth},
	    {"tunnel",
	     "Tunnel",
	     {24.3, 0.0, -2.5},
	     {54.3, 4.5, 2.5},
	     "+x",
	     {25.4, 0.0, 0.0},
	     kEast,
	     {28.4, 0.0, -1.9},
	     kWest},
	    {"",
	     "Yard",
	     {54.3, 0.0, -45.0},
	     {134.3, 100.0, 45.0},
	     "",
	     {62.0, 0.0, 0.0},
	     kEast,
	     {65.0, 0.0, -1.6},
	     kWest},
	    {kCabin,
	     "Cabin",
	     {70.0, 0.15, 6.0},
	     {75.0, 2.55, 10.0},
	     "",
	     {70.9, 0.15, 8.0},
	     kEast,
	     {73.6, 0.15, 7.2},
	     kWest},
	};
	return places;
}


std::size_t PlaceAt(const glm::dvec3 &point)
{
	const std::vector<Place> &places = Places();
	const auto within = std::ranges::find_if(
	    places,
	    [&](const Place &place)
	    {
		    return !place.room.empty() &&
		           glm::all(glm::greaterThanEqual(point, place.least - kShell)) &&
		           glm::all(glm::lessThanEqual(point, place.greatest + kShell));
	    });
	return within != places.end() ? static_cast<std::size_t>(within - places.begin()) : PlaceNamed("");
}


std::size_t PlaceNamed(std::string_view room)
{
	return static_cast<std::size_t>(std::ranges::find(Places(), room, &Place::room) - Places().begin());
}


const std::vector<DoorPlan> &Doors()
{
	static const std::vector<DoorPlan> doors{
	    {"hall-door", {10.0, 0.0, -1.35}, false, 1.8, 2.3, 1.0},
	    {"lounge-door", {5.0, 0.0, 1.35}, false, 1.0, 2.1, 1.0},
	    {"washroom-door", {11.5, 0.0, 1.35}, false, 0.9, 2.1, 0.0},
	    {"store-door", {16.2, 0.0, 1.35}, false, 0.9, 2.1, 0.0},
	    {"tunnel-door", {24.15, 0.0, 0.0}, true, 1.2, 2.1, 0.0},
	    {"cabin-door", {69.925, 0.15, 8.0}, true, 1.0, 2.1, 1.0},
	};
	return doors;
}


glm::dvec3 SlideOf(const DoorPlan &door)
{
	return door.alongX ? glm::dvec3{0.0, 0.0, 1.0} : glm::dvec3{1.0, 0.0, 0.0};
}


glm::vec3 LeafOf(const DoorPlan &door)
{
	const auto half = static_cast<float>(door.width / 2.0);
	const auto high = static_cast<float>(door.height / 2.0);
	return door.alongX ? glm::vec3{kLeafThickness / 2.0f, high, half}
	                   : glm::vec3{half, high, kLeafThickness / 2.0f};
}


std::optional<std::size_t> Beyond(const DoorPlan &door, std::size_t place)
{
	glm::dvec3 through{0.0};
	through[door.alongX ? 0 : 2] = 2.0 * kShell;
	const glm::dvec3 middle = door.sill + glm::dvec3{0.0, door.height / 2.0, 0.0};
	const std::size_t before = PlaceAt(middle - through);
	const std::size_t after = PlaceAt(middle + through);
	if (place != before && place != after)
		return std::nullopt;
	return place == before ? after : before;
}


const std::vector<Slab> &Slabs()
{
	static const std::vector<Slab> slabs = LaySlabs();
	return slabs;
}


const std::vector<Speaker> &Speakers()
{
	static const std::vector<Speaker> speakers{
	    {{20.5, 0.0, -0.8}, kSouth, 1, false}, {{10.0, 0.0, -11.5}, kSouth, 1, true},
	    {{4.0, 0.0, -8.0}, kEast, 2, false},   {{3.0, 0.0, 5.6}, kNorth, 2, true},
	    {{10.5, 0.0, 3.5}, kNorth, 3, false},  {{15.5, 0.0, 3.6}, kNorth, 0, false},
	    {{44.0, 0.0, 1.8}, kNorth, 2, false},  {{84.0, 0.0, -8.0}, kWest, 3, false},
	    {{74.3, 0.15, 9.3}, kNorth, 0, false}, {{75.6, 0.0, 8.0}, kEast, 1, true, true},
	};
	return speakers;
}
} // namespace Jettison::SoundLab
