#pragma once

#include <entt/entt.hpp>
#include <glm/glm.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <limits>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <jettison/audio/AudioSystem.h>
#include <jettison/audio/Structures.h>

namespace Jettison::Sim
{
class DefinitionRegistry;
}

namespace Jettison::Resource
{
class ResourceManager;
}

namespace Jettison::Scene
{
struct RoomComponent;
}

namespace Jettison::Audio
{
// How a room sounds: a definition (Sim::DefinitionRegistry) under "defs/rooms", so a mod changes one as
// it does any. Each number of a RoomSound's that it leaves out is worked out for each room of its name,
// from the room's boxes and what they are lined with.
//
//   version: 1
//   walls: concrete
//   floor: tarmac
//   amount: 0.4
//   seconds: 2.2
struct RoomDefinition
{
	std::optional<float> seconds;
	std::optional<float> bright;
	std::optional<float> low;
	std::optional<float> across;
	float amount{RoomSound{}.amount};

	// Surfaces, by the names of their definitions (SurfaceSounds.h). Walls of none are an ordinary
	// room's, and a floor or a ceiling of none is what the walls are.
	std::string walls;
	std::string floor;
	std::string ceiling;

	bool operator==(const RoomDefinition &) const = default;
};
inline constexpr std::string_view kRoomDirectory = "defs/rooms";
inline constexpr std::uint32_t kRoomVersion = 1;

// Registers RoomDefinition with Reflect. Safe to call again.
void RegisterRooms();

// A box of a room or a door as it is placed: a scene's component's, or one a model has
// (Animation::Rig::rooms and doors).
struct RoomBox
{
	// The room's definition, or the door's name, empty for a component's.
	std::string_view name;

	// From -1 to 1 on each axis to the frame.
	glm::dmat4 world{1.0};

	// Tells it from every other.
	std::uint64_t id{0};

	// For a room, what the scene says of it, null for a model's; for a door, how far it is open.
	const Scene::RoomComponent *pRoom{nullptr};
	float open{1.0f};

	// The one it is, or its model's.
	entt::entity entity{entt::null};
};

struct RoomBoxes
{
	std::vector<RoomBox> rooms;
	std::vector<RoomBox> doors;
};

// Every room's and door's box in the scene, into boxes; the models' too, with the manager their rigs
// are loaded by. Good while the scene and the rigs are as they are.
void FindRoomBoxes(
    const entt::registry &scene, const Resource::ResourceManager *pResources, RoomBoxes &boxes);

// The rooms heard from where the listener is, and which of them a sound rings in (docs/audio.md,
// "Rooms"). Each box is where its entity is, so one in a vehicle goes with it. The main thread's.
//
// Where a scene has a structure and no air, what is out of doors is a vacuum: no sound goes through a
// door to it or is heard over a room's edge, nor from the rooms of one structure to those of another
// but by open doors.
class Rooms
{
  public:
	// Every RoomDefinition loaded in the registry, lined with the SurfaceSounds loaded there, and the
	// StructureSounds. Throws
	// std::runtime_error naming the definition for one with a number no room can have, or a surface
	// there is not. The manager must outlive the rooms.
	explicit Rooms(
	    const Sim::DefinitionRegistry &definitions,
	    const Resource::ResourceManager *pResources = nullptr);

	// The kRoomsHeard rooms loudest at a place in the frame, the loudest first; one heard before is
	// kept until another is 3 dB louder. Boxes that name one sound and meet are one room. The smallest
	// box has the place first, and what it does not take the next has, so a cabin in a hangar is a
	// cabin; boxes of a size share it evenly. A box has all of the place within it and less to none
	// over its edge outside. A room the place is not in is heard through its doors and mouths that lead
	// to where it is, by how large they are, how far open and how far off. One the place is in has its
	// walls about it, if it has a door and so walls at all. A box naming no sound is
	// logged once, and is no room; so is a door a game opens that its entity has not. Good until the
	// next call.
	std::span<const HeardRoom> At(const entt::registry &scene, const glm::dvec3 &place);

	// How a sound at a place gets into one of those last heard (RoomWays): the one it is loudest by,
	// a door letting in what it lets out.
	std::optional<RoomWay> WayFrom(const glm::dvec3 &sound, std::uint64_t before);

	// How a sound at a place comes to where the listener last was (SoundWays), by the shortest way
	// through the doors between, or two much alike. None for one in the same room, or both out of
	// doors, and of a room with no door, which has no walls to be behind. Each number goes over into
	// the next with no step as either goes from place to place or a door moves.
	std::optional<SoundWay> WayOf(const glm::dvec3 &sound);

	// The structure the listener was in as At was last called: that of the rooms about them, or most of
	// them; none for rooms at or under no entity with a Scene::StructureComponent. One that names no
	// sound there is, is logged once and is none.
	std::optional<HeardStructure> Structure() const;

	// The definition of that name as it stands, or null; good until the next Define.
	const RoomDefinition *Definition(std::string_view name) const;

	// Puts a definition in the place of the one of that name, or beside the rest, from the next At: for
	// a tool that tunes a room as it is heard. Throws std::invalid_argument, changing nothing, for one
	// the constructor would refuse.
	void Define(std::string_view name, const RoomDefinition &definition);

	// Define for a structure.
	void DefineStructure(std::string_view name, const StructureSound &structure);

	// What all of a room's numbers but its amount would be were none of them written, for the first of
	// that name as the last At had them; none where there is none.
	std::optional<RoomSound> WorkedOut(std::string_view name) const;

  private:
	using Sound = std::map<std::string, RoomDefinition, std::less<>>::const_iterator;

	// A box by its middle, its axes and how far it goes along each, and the sphere round it.
	struct Cuboid
	{
		glm::dvec3 middle{0.0};
		glm::dmat3 axes{1.0};
		glm::dvec3 half{0.0};
		double reach{0.0};

		glm::dvec3 Nearest(const glm::dvec3 &place) const;
		bool Holds(const glm::dvec3 &place) const;

		// Whether the sphere is within so many metres of a place, as the box can only then be.
		bool Near(const glm::dvec3 &place, double metres) const;
	};

	struct Box
	{
		Cuboid shape;
		double volume;
		double edge;
		std::uint64_t id;
		Sound sound;

		// Its room's place in m_rooms.
		std::size_t room;

		// Null for a model's.
		const Scene::RoomComponent *pRoom;

		// The structure it is in, null for none.
		entt::entity structure;
	};

	struct Room
	{
		std::uint64_t id;
		Sound sound;
		entt::entity structure;

		// Whether it has a door, open or shut, and so walls; or holds the only air there is.
		bool walled;

		// Its boxes' together.
		double volume{0.0};
		RoomSound rings{};
	};

	// What was worked out for a room, and what it was of then.
	struct Kept
	{
		Sound sound;
		double volume{0.0};
		RoomSound rings{};
	};

	// The hole a door or a mouth is, flat, in its middle.
	struct Opening
	{
		glm::dvec3 middle{0.0};

		// Along it, up it and out by it, from the first room to the second; and how far its box goes
		// each way.
		glm::dmat3 axes{1.0};
		glm::dvec3 half{0.0};

		// From its middle to a corner.
		double reach{0.0};

		// The natural logarithm of how far open it is.
		double logOpen{0.0};

		glm::dvec3 Within(const glm::dvec3 &place) const;

		// Where in it the shortest way from the one place to the other goes by.
		glm::dvec3 Crossing(const glm::dvec3 &from, const glm::dvec3 &to) const;

		double Distance(const glm::dvec3 &place) const;
	};

	// The rooms it leads between, by their places in m_rooms, or kOpen.
	struct Door
	{
		Cuboid shape;
		double area;

		// How many metres off it can be heard through.
		double farthest;
		std::array<std::size_t, 2> rooms;
		Opening opening;
	};
	static constexpr std::size_t kOpen = std::numeric_limits<std::size_t>::max();

	// How far out of every box a place is still in the nearest: between two of one room that meet, and
	// where one stops a little short of the wall.
	static constexpr double kBesideBox = 0.25;

	// What of a room is had at a place: how much of it the place is in, and what comes through a door.
	struct Hold
	{
		double share{0.0};
		double through{0.0};
		const Door *pDoor{nullptr};

		float Gain() const;
	};

	// The ways kept by each door, each with another first door: where two or three are as short, one
	// gives over to the next.
	static constexpr std::size_t kLegsADoor = 3;

	// A way from the listener through some doors, the last of which leads into the room it is to.
	struct Leg
	{
		std::size_t door;
		std::size_t to;

		// The first door of the way, and the leg before this one, kOpen for none.
		std::size_t first;
		std::size_t before;
		std::size_t doors;

		// How long the way is by the doors' middles, a door that is partly shut counting for more; and
		// what it is at least, however it goes through them.
		double length;
		double least;
	};

	// A sound's way by a leg: SoundWay's numbers, and its length with what its doors' being partly shut
	// counts for.
	struct Tried
	{
		SoundWay way;
		double length{0.0};
	};

	// What is wrong with a definition, as its refusal says it, or nothing.
	std::string ProblemWith(const RoomDefinition &definition) const;

	static Cuboid CuboidOf(const glm::dmat4 &world);
	static bool Meet(const Cuboid &a, const Cuboid &b);
	void LookForModels(const entt::registry &scene);
	void WarnOfDoors(const entt::registry &scene);
	void LayBoxes(const entt::registry &scene);
	void JoinRooms();
	void FindSounds();

	// A room's walls, floor, ceiling and openings, in that order, of no area yet; and which of them a
	// side of a box is.
	using Linings = std::array<Acoustics::Lining, 4>;
	Linings LiningsOf(const RoomDefinition &definition) const;
	static std::size_t LiningOf(const Box &box, int axis, double way);
	bool InAnother(const Box &box, std::size_t boxes, const glm::dvec3 &place) const;
	RoomSound LinedSound(std::size_t room) const;
	RoomWalls WallsAt(std::size_t room, const glm::dvec3 &place) const;
	void HangDoors();
	void HangDoor(const Cuboid &shape, int through, double way, double open, std::size_t from);
	std::size_t RoomBeyond(const Cuboid &door, const glm::dvec3 &out) const;
	void HoldAt(const glm::dvec3 &place);
	void FindStructure(const entt::registry &scene);
	glm::dvec3 NearestIn(std::size_t room, const glm::dvec3 &place) const;
	std::size_t WalledRoomAt(const glm::dvec3 &place) const;
	void FindLegs();
	Tried Try(const Leg &leg, const glm::dvec3 &sound) const;

	std::map<std::string, RoomDefinition, std::less<>> m_sounds;
	std::map<std::string, SurfaceSound, std::less<>> m_surfaces;
	StructureSounds m_structures;
	std::set<std::string, std::less<>> m_unknown;
	std::set<std::string, std::less<>> m_unknownStructures;
	std::set<std::string, std::less<>> m_unknownDoors;
	const Resource::ResourceManager *m_pResources;

	// The entities whose models have rooms or doors, as far as they are found, and the next to look at.
	std::set<entt::entity> m_models;
	std::size_t m_nextModel{0};

	// By a room's id, for those whose definition leaves a number out.
	std::map<std::uint64_t, Kept> m_workedOut;

	// As the last call to At had them, for WayFrom: the boxes, the smallest first, the rooms they are,
	// the doors between, and what is heard, now and the call before.
	RoomBoxes m_found;
	std::vector<Box> m_boxes;
	std::vector<Room> m_rooms;
	std::vector<Door> m_doors;
	std::vector<HeardRoom> m_heard;
	std::vector<HeardRoom> m_before;
	std::optional<HeardStructure> m_structure;

	// Whether what is out of doors is a vacuum.
	bool m_airless{false};

	// By heard room: its place in m_rooms, and where in it the listener is or is nearest to.
	struct Listened
	{
		std::size_t room;
		glm::dvec3 place;
	};
	std::vector<Listened> m_listened;

	// Where the listener is, and the ways from there, by the room each is to, worked out as the first
	// sound of the frame asks.
	glm::dvec3 m_place{0.0};
	std::size_t m_placeRoom{kOpen};
	bool m_legsFound{false};
	std::vector<Leg> m_legs;
	std::vector<std::pair<std::size_t, std::size_t>> m_legsTo;

	// Every open door by each room it is of; and, for their storage, the ways still to be gone, the
	// first doors of those there are by each door, and the legs to a sound's room, each with the least
	// it can be.
	std::vector<std::pair<std::size_t, std::size_t>> m_doorsOf;
	std::vector<Leg> m_tryable;
	std::vector<std::pair<double, std::size_t>> m_ahead;
	std::vector<std::array<std::size_t, kLegsADoor>> m_firsts;
	std::vector<std::pair<double, std::size_t>> m_bounds;
	std::vector<Tried> m_tried;

	// By room, of the place last asked of. The rest are kept for their storage.
	std::vector<Hold> m_holds;
	std::vector<std::pair<const Box *, double>> m_near;
	std::vector<std::size_t> m_reached;
};
} // namespace Jettison::Audio
