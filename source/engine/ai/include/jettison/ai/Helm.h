#pragma once

#include <entt/entt.hpp>

#include <functional>

#include <jettison/sim/Controller.h>
#include <jettison/sim/Reason.h>

namespace Jettison::Sim
{
class SimWorld;
} // namespace Jettison::Sim

namespace Jettison::Ai
{
// The commands that take and leave a vehicle's helm (Sim::Helm), which a player flies it by: taken
// by one that commands it (Sim::MayCommand), a player or an AI, not no one in particular; refused,
// with a HelmRefused, for a vehicle another is at the helm of. Each is at one helm at a time, so
// taking one leaves the one the sender was at. Taking it takes away the destination the vehicle was
// being flown to (Steering.h), its controls let go, so it holds where it is until its pilot flies
// it; what the game's rules fly it by goes on (the docks' approach and lift, a transit, a portal),
// and what it asked for and did not let go of (a berth, a portal's clearance) goes on or lapses as
// it would for a vehicle that did not come. Left by the one at it, or by no one in particular, the
// game's rules, from whoever is. With behaviour trees attached (Behaviours), taking it also stands
// the vehicle's tree down, a task it was running halted (TaskHalt), and leaving it starts the tree
// again from the top. Registered with Reflect, every field Saved, by RegisterTypes.
struct TakeHelm
{
	Sim::Controller sender;
	entt::entity vehicle{entt::null};
};
struct LeaveHelm
{
	Sim::Controller sender;
	entt::entity vehicle{entt::null};
};

// Raised as a helm is taken and left, by whom, and as a TakeHelm or a LeaveHelm is refused, saying
// why. Registered with Reflect, every field Saved, by RegisterTypes.
struct HelmTaken
{
	Sim::Controller controller;
	entt::entity vehicle{entt::null};
};
struct HelmLeft
{
	Sim::Controller controller;
	entt::entity vehicle{entt::null};
};
struct HelmRefused
{
	Sim::Controller sender;
	entt::entity vehicle{entt::null};
	Sim::Reason reason;
};
} // namespace Jettison::Ai

namespace Jettison::Ai::Helm
{
// What a module that keeps more about a vehicle than the helm does as it is taken and left: called
// with the vehicle, `taken` once its helm is taken and the HelmTaken raised, `left` once the one
// at it has let go (Sim::Helm removed, the controls let go), before the HelmLeft, and for a helm
// left by taking another too. Either may be empty.
struct Hooks
{
	std::function<void(Sim::SimWorld &, entt::entity)> taken;
	std::function<void(Sim::SimWorld &, entt::entity)> left;
};

// Registers Sim::Helm, shown in snapshots (the flight panel's, and which vehicle a player's camera
// follows), and the TakeHelm and LeaveHelm commands, for a game that flies its vehicles by hand
// without behaviour trees; Behaviours::Attach does it itself. Throws std::logic_error as SimWorld's
// registrations do, for one already made.
void Attach(Sim::SimWorld &world, Hooks hooks = {});
} // namespace Jettison::Ai::Helm
