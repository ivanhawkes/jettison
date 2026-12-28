#pragma once

#include <entt/entt.hpp>

#include <string_view>

#include <jettison/physics/Components.h>

namespace Jettison::Physics
{
// The ground held by keepers (docs/streaming-a-world.md, "What the simulation needs"): of a world of
// pieces (PhysicsWorld::DefinePiece), those near a keeper have bodies and the rest none, and what would
// go where none is held is put by until one is. All of it is a function of the world's state, so a run
// whose files are slow is the run whose files are fast.
//
// The system "keepers", before the flight model and all that goes after that, in each frame:
//   1. A piece is held once a keeper is within Keeper::near of its box, by the keeper's body and one
//      step's travel, and let go once none is within Keeper::far. With no keeper, none is held.
//   2. A dynamic body or a character that a step on may meet the box of a piece not held is put by
//      (Stopped), and with it all that touches it or is joined to it: a truck, the crate in its bed and
//      its trailer. A keeper is not, nor what is on rails or in a local frame.
//   3. What was put by together goes again together, a step after every piece it may meet is held.
inline constexpr std::string_view kKeepersSystemName = "keepers";

// On an entity near which the world is kept: a player's character or vehicle, or whatever is to move
// with no player by. It holds in its own frame, about its Sim::Transform, so one in a vehicle's cabin
// holds the ground the vehicle is over. In metres, far no less than near. Registered with Reflect,
// every field Saved, by RegisterTypes.
struct Keeper
{
	double near{0.0};
	double far{0.0};

	bool operator==(const Keeper &) const = default;
};

// On a dynamic body or a character that is put by: physics has it as a static body where it is, with no
// Velocity. Kept by the system "keepers"; a game that puts such a body elsewhere takes this from it.
// Registered with Reflect, every field Saved, by RegisterTypes.
struct Stopped
{
	// What it goes again at, unless the game has written it a Velocity meanwhile.
	Velocity velocity;

	// It slept, and goes again asleep.
	bool asleep{false};

	// The first of those put by with it, whether or not that is still in the world.
	entt::entity with{entt::null};

	// The next step of physics makes it what its Body says, and takes this from it.
	bool going{false};

	bool operator==(const Stopped &) const = default;
};
} // namespace Jettison::Physics
