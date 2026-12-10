#include "HelmAttach.h"

#include <jettison/ai/Helm.h>
#include <jettison/ai/Steering.h>
#include <jettison/ai/Types.h>

#include <jettison/sim/Controller.h>
#include <jettison/sim/Order.h>
#include <jettison/sim/SimWorld.h>

#include <utility>
#include <vector>

namespace Jettison::Ai::Helm
{
namespace
{
void Leave(Sim::SimWorld &world, entt::entity vehicle, const Hooks &hooks)
{
	entt::registry &registry = world.Registry();
	const Sim::Controller controller = registry.get<Sim::Helm>(vehicle).controller;
	registry.remove<Sim::Helm>(vehicle);
	LetGo(registry, vehicle);
	if (hooks.left)
		hooks.left(world, vehicle);
	world.Events().Emit(HelmLeft{controller, vehicle});
}


// Whether the helm was taken.
bool Take(Sim::SimWorld &world, const TakeHelm &command, const Hooks &hooks)
{
	entt::registry &registry = world.Registry();
	const auto refuse = [&](Reason reason)
	{
		world.Events().Emit(HelmRefused{command.sender, command.vehicle, Sim::MakeReason(reason)});
		return false;
	};
	if (!registry.valid(command.vehicle))
		return refuse(Reason::NoSuchEntity);
	if (command.sender.kind == Sim::ControllerKind::None)
		return refuse(Reason::NoPilot);
	if (!Sim::MayCommand(registry, command.vehicle, command.sender))
		return refuse(Reason::NotController);
	if (const auto *helm = registry.try_get<Sim::Helm>(command.vehicle);
	    helm && helm->controller != command.sender)
		return refuse(Reason::HelmHeld);

	// The helm it was at, in entity order, should a save hold more than one.
	std::vector<entt::entity> held;
	for (const auto [vehicle, helm] : registry.view<const Sim::Helm>().each())
		if (vehicle != command.vehicle && helm.controller == command.sender)
			held.push_back(vehicle);
	Sim::SortByEntity(held);
	for (const entt::entity vehicle : held)
		Leave(world, vehicle, hooks);
	registry.emplace_or_replace<Sim::Helm>(command.vehicle, command.sender);
	StopSteering(registry, command.vehicle);
	world.Events().Emit(HelmTaken{command.sender, command.vehicle});
	return true;
}


void Leave(Sim::SimWorld &world, const LeaveHelm &command, const Hooks &hooks)
{
	const entt::registry &registry = world.Registry();
	if (!registry.valid(command.vehicle))
		return world.Events().Emit(
		    HelmRefused{command.sender, command.vehicle, Sim::MakeReason(Reason::NoSuchEntity)});
	const auto *helm = registry.try_get<Sim::Helm>(command.vehicle);
	if (!helm ||
	    (command.sender.kind != Sim::ControllerKind::None && helm->controller != command.sender))
		return world.Events().Emit(
		    HelmRefused{command.sender, command.vehicle, Sim::MakeReason(Reason::NotAtHelm)});
	Leave(world, command.vehicle, hooks);
}
} // namespace


void Attach(Sim::SimWorld &world)
{
	Attach(world, Hooks{});
}


void Attach(Sim::SimWorld &world, Hooks hooks)
{
	RegisterTypes();
	world.RegisterComponent<Sim::Helm>();
	world.ShowInSnapshots<Sim::Helm>();
	world.RegisterCommand<TakeHelm>(
	    [hooks](Sim::SimWorld &target, const TakeHelm &command)
	    {
		    if (Take(target, command, hooks) && hooks.taken)
			    hooks.taken(target, command.vehicle);
	    });
	world.RegisterCommand<LeaveHelm>(
	    [hooks = std::move(hooks)](Sim::SimWorld &target, const LeaveHelm &command)
	    { Leave(target, command, hooks); });
}
} // namespace Jettison::Ai::Helm
