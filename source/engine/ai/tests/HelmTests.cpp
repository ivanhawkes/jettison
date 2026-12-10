#include <jettison/ai/Helm.h>
#include <jettison/ai/Steering.h>

#include <jettison/physics/Flight.h>
#include <jettison/sim/Controller.h>
#include <jettison/sim/SimWorld.h>

#include <doctest/doctest.h>

#include <format>
#include <string>
#include <vector>

using namespace Jettison;

namespace
{
constexpr double kStep = 1.0 / 60.0;
} // namespace


TEST_CASE("Helm: a helm is taken and left with no behaviour trees attached")
{
	const Sim::Controller one{Sim::ControllerKind::Player, 1};
	const Sim::Controller two{Sim::ControllerKind::Player, 2};
	Sim::SimWorld world{kStep, 3};
	Ai::Helm::Attach(world);
	world.RegisterComponent<Sim::ControlledBy>();
	entt::registry &registry = world.Registry();
	const entt::entity ship = registry.create();
	const entt::entity other = registry.create();
	registry.emplace<Sim::ControlledBy>(ship, one);
	registry.emplace<Ai::Destination>(ship).offset = {0.0, 0.0, -500.0};
	registry.emplace<Physics::FlightControls>(
	    ship, Physics::FlightControls{{0.0f, 0.0f, -1.0f}, {}, true, entt::null});
	const auto said = [&]
	{
		std::vector<std::string> events;
		for (const Sim::SimEvent &event : world.Events().Take())
			if (const auto *taken = event.event.try_cast<Ai::HelmTaken>())
				events.push_back(std::format("taken {}", taken->controller.slot));
			else if (const auto *left = event.event.try_cast<Ai::HelmLeft>())
				events.push_back(std::format("left {}", left->controller.slot));
			else if (const auto *refused = event.event.try_cast<Ai::HelmRefused>())
				events.push_back(std::format("refused {}", refused->reason.key));
		return events;
	};

	// Taken: its destination is taken away and its controls let go.
	world.Commands().Push(Ai::TakeHelm{one, ship});
	world.Step();
	CHECK(registry.get<Sim::Helm>(ship).controller == one);
	CHECK_FALSE(registry.all_of<Ai::Destination>(ship));
	CHECK(registry.get<Physics::FlightControls>(ship) == Physics::FlightControls{});
	CHECK(said() == std::vector<std::string>{"taken 1"});

	// Refused: for a player who does not command the ship, and from a player not at its helm.
	world.Commands().Push(Ai::TakeHelm{two, ship});
	world.Commands().Push(Ai::LeaveHelm{two, ship});
	world.Commands().Push(Ai::LeaveHelm{one, other});
	world.Step();
	CHECK(
	    said() == std::vector<std::string>{
	                  "refused reason.ai.not_controller", "refused reason.ai.not_at_helm",
	                  "refused reason.ai.not_at_helm"});
	CHECK(registry.get<Sim::Helm>(ship).controller == one);

	// Left by its player.
	world.Commands().Push(Ai::LeaveHelm{one, ship});
	world.Step();
	CHECK_FALSE(registry.all_of<Sim::Helm>(ship));
	CHECK(said() == std::vector<std::string>{"left 1"});
}
