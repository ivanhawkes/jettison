#pragma once

#include <entt/entt.hpp>
#include <glm/vec3.hpp>

#include <cstdint>
#include <map>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include <jettison/audio/AudioSystem.h>

namespace Jettison::Sim
{
class DefinitionRegistry;
}

namespace Jettison::Audio
{
// A RoomSound is a definition (Sim::DefinitionRegistry) under "defs/rooms", so a mod changes one as it
// does any.
//
//   version: 1
//   seconds: 2.2
//   bright: 0.45
//   low: 1.2
//   amount: 0.4
//   across: 5.3
inline constexpr std::string_view kRoomDirectory = "defs/rooms";
inline constexpr std::uint32_t kRoomVersion = 1;

// Registers RoomSound with Reflect. Safe to call again.
void RegisterRooms();

// The rooms the listener is in (docs/audio.md, "Rooms"): each Scene::RoomComponent's box, from its
// entity's world transform, so one in a vehicle goes with it.
class Rooms
{
  public:
	// Every RoomSound loaded in the registry. Throws std::runtime_error naming the definition for one
	// with a number no room can have.
	explicit Rooms(const Sim::DefinitionRegistry &definitions);

	// How much of each room is heard at a place in the frame, the most first, all together 1 at most,
	// boxes that name one sound being one room. The smallest box has the place first, and what it does
	// not take the next has, so a cabin in a hangar is a cabin; boxes of a size share it evenly. A box
	// has all of the place within it and less to none over its edge outside. A box naming no sound is
	// logged once, and is no room. Good until the next call.
	std::span<const HeardRoom> At(const entt::registry &scene, const glm::dvec3 &place);

  private:
	struct Box
	{
		double volume;
		double within;
		std::map<std::string, RoomSound, std::less<>>::const_iterator sound;
	};

	std::map<std::string, RoomSound, std::less<>> m_sounds;
	std::set<std::string, std::less<>> m_unknown;

	// Kept for their storage.
	std::vector<Box> m_boxes;
	std::vector<HeardRoom> m_heard;
};
} // namespace Jettison::Audio
