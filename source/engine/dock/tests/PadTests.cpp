#include "Fixture.h"

#include <jettison/reflect/Reflect.h>
#include <jettison/serialise/Archive.h>
#include <jettison/serialise/Binary.h>

#include <doctest/doctest.h>

#include <glm/gtc/quaternion.hpp>

#include <format>
#include <string>
#include <utility>
#include <vector>

using namespace Jettison;
using DockTests::Fixture;

namespace
{
// A yard of every kind of berth on one deck 400 m square, on the ferry's rails: 1 frigate, 2 corvette,
// 3 destroyer, 4 a corvette for display, 5 frigate. A reservation is held two seconds.
Dock::PlatformLayout YardLayout()
{
	Dock::PlatformLayout yard;
	yard.displayName = "Yard";
	yard.reservationSeconds = 2.0f;
	yard.decks = {{{0.0, 0.0, 0.0}, {400.0, 20.0, 400.0}}};
	yard.berths = {
	    {"frigate", {-100.0, 10.0, -100.0}},
	    {"corvette", {100.0, 10.0, -100.0}},
	    {"destroyer", {0.0, 10.0, 100.0}, {0.0, 1.0, 0.0}, {1.0, 0.0, 0.0}},
	    {"corvette", {100.0, 10.0, 0.0}, {0.0, 1.0, 0.0}, {0.0, 0.0, -1.0}, true},
	    {"frigate", {-100.0, 10.0, 0.0}},
	};
	return yard;
}

struct Yard : Fixture
{
	entt::entity platform{entt::null};

	// Vehicles wait 2 km above the yard, apart, where nothing flies them.
	int vehicles{0};


	Yard() : Fixture{false}
	{
		for (const auto &[name, berthClass] : DockTests::SampleClasses())
			docks.DefineBerthClass(name, berthClass);
		docks.DefineVehicle("skiff", {"Skiff", 9.8f, 6.4f, 1.8f, "skiff", {}});
		docks.DefineVehicle("frigate", {"Frigate", 50.0f, 25.0f, 12.0f, "frigate", {}});
		docks.DefineVehicle("destroyer", {"Destroyer", 130.0f, 45.0f, 25.0f, "destroyer", {}});
		docks.DefineVehicle("cruiser", {"Cruiser", 280.0f, 70.0f, 50.0f, "cruiser", {}});
		docks.DefineLayout("yard", YardLayout());
		platform = docks.MakePlatform(world, DockTests::kHarbour, DockTests::kFerry, "yard");
	}


	entt::entity Waiting(std::string_view vehicle)
	{
		return Vehicle(platform, vehicle, {300.0 * vehicles++, 2000.0, 0.0});
	}


	void Ask(entt::entity vehicle, Sim::Controller sender = {})
	{
		world.Commands().Push(Dock::RequestBerth{sender, vehicle, platform, false});
	}


	// The berths given, in the order they were, as vehicle and number.
	std::vector<std::pair<entt::entity, std::uint32_t>> Given() const
	{
		std::vector<std::pair<entt::entity, std::uint32_t>> given;
		for (const Dock::BerthGiven &event : Events<Dock::BerthGiven>())
			given.emplace_back(event.vehicle, event.number);
		return given;
	}


	std::vector<std::string> Refusals() const
	{
		std::vector<std::string> reasons;
		for (const Dock::BerthRefused &event : Events<Dock::BerthRefused>())
			reasons.push_back(Sim::Describe(event.reason));
		return reasons;
	}


	// The vehicle put where its vehicle rests on the berth, turned to it, at rest.
	void PutOn(entt::entity vehicle, std::uint32_t number, double height)
	{
		entt::registry &registry = world.Registry();
		const Sim::Transform &berth = registry.get<Sim::Transform>(BerthNumbered(platform, number));
		registry.replace<Sim::Transform>(
		    vehicle, Sim::Transform{
		                 berth.position + berth.orientation * glm::dvec3{0.0, height * 0.5, 0.0},
		                 berth.orientation});
		registry.replace<Physics::Velocity>(vehicle);
	}
};
} // namespace


TEST_CASE("Docks: two ships asking in one step are given pads in command order, the same every run")
{
	const auto ask = [](bool reversed)
	{
		Yard yard;
		const entt::entity first = yard.Waiting("skiff");
		const entt::entity second = yard.Waiting("skiff");
		yard.Ask(reversed ? second : first);
		yard.Ask(reversed ? first : second);
		yard.Step();
		return std::pair{yard.Given(), std::pair{first, second}};
	};

	// The lowest-ranked free berth a skiff fits is berth 2, the corvette; then the frigate berths,
	// lowest numbered first.
	const auto [given, vehicles] = ask(false);
	CHECK(
	    given ==
	    std::vector<std::pair<entt::entity, std::uint32_t>>{{vehicles.first, 2}, {vehicles.second, 1}});
	CHECK(ask(false).first == given);
	const auto [reversed, same] = ask(true);
	CHECK(
	    reversed ==
	    std::vector<std::pair<entt::entity, std::uint32_t>>{{same.second, 2}, {same.first, 1}});
}


TEST_CASE(
    "Docks: the pad chosen for a definition before its ship exists is the one its arrival is given")
{
	Yard yard;
	const entt::registry &registry = yard.world.Registry();
	const Dock::VehicleDefinition &skiff = *yard.docks.FindVehicle("skiff");
	const auto chosen = [&]
	{ return yard.docks.FreeBerth(registry, registry.get<Dock::Platform>(yard.platform), skiff); };

	// Berth 2, the corvette, is the lowest-ranked; with it taken, the display corvette is passed over
	// for the frigates, the lower numbered first.
	CHECK(chosen() == yard.BerthNumbered(yard.platform, 2));
	const entt::entity first = yard.Waiting("skiff");
	yard.Ask(first);
	yard.Step();
	CHECK(yard.Given() == std::vector<std::pair<entt::entity, std::uint32_t>>{{first, 2}});
	CHECK(chosen() == yard.BerthNumbered(yard.platform, 1));
	const entt::entity second = yard.Waiting("skiff");
	yard.Ask(second);
	yard.Step();
	CHECK(yard.Given().back() == std::pair{second, std::uint32_t{1}});
	CHECK(chosen() == yard.BerthNumbered(yard.platform, 5));
}


TEST_CASE(
    "Docks: a hull that fits only a destroyer pad is never given a frigate one, and waits for the "
    "destroyer")
{
	Yard yard;
	const entt::entity destroyer = yard.Waiting("destroyer");
	const entt::entity second = yard.Waiting("destroyer");
	yard.Ask(destroyer);
	yard.Ask(second);
	yard.Step();
	CHECK(yard.Given() == std::vector<std::pair<entt::entity, std::uint32_t>>{{destroyer, 3}});
	const std::vector<Dock::BerthQueued> queued = yard.Events<Dock::BerthQueued>();
	REQUIRE(queued.size() == 1);
	CHECK(queued[0].vehicle == second);
	CHECK(queued[0].place == 1);

	// Both frigate berths are still free.
	CHECK(yard.BerthOf(yard.BerthNumbered(yard.platform, 1)).state == Dock::BerthState::Free);
	CHECK(yard.BerthOf(yard.BerthNumbered(yard.platform, 5)).state == Dock::BerthState::Free);
}


TEST_CASE("Docks: a game's own pad classes, a compact berth below a bay, are given by their ranks")
{
	DockTests::Fixture fixture{false};
	Dock::Docks &docks = fixture.docks;
	docks.DefineBerthClass("berth", {0, {6.0f, 4.0f, 3.0f}, {8.0f, 10.0f}});
	docks.DefineBerthClass("bay", {1, {25.0f, 20.0f, 8.0f}, {35.0f, 40.0f}});
	CHECK_THROWS_AS(
	    docks.DefineBerthClass("bay", {0, {6.0f, 4.0f, 3.0f}, {8.0f, 10.0f}}), std::invalid_argument);
	docks.DefineVehicle("pod", {"Pod", 5.0f, 3.0f, 2.0f, "berth", {}});
	docks.DefineVehicle("tug", {"Tug", 18.0f, 12.0f, 5.0f, "bay", {}});
	CHECK(docks.Fits(*docks.FindVehicle("pod"), "bay"));
	CHECK_FALSE(docks.Fits(*docks.FindVehicle("tug"), "berth"));
	CHECK_FALSE(docks.Fits(*docks.FindVehicle("pod"), "hangar"));

	// Berth 1 a bay and berth 2 a berth; a pod takes the berth, the smaller, and a second tug waits for
	// the bay rather than take it.
	Dock::PlatformLayout dock;
	dock.displayName = "Dock";
	dock.decks = {{{0.0, 0.0, 0.0}, {100.0, 20.0, 100.0}}};
	dock.berths = {{"bay", {-20.0, 10.0, 0.0}}, {"berth", {20.0, 10.0, 0.0}}};
	docks.DefineLayout("dock", dock);
	const entt::entity platform =
	    docks.MakePlatform(fixture.world, DockTests::kHarbour, DockTests::kFerry, "dock");
	const entt::entity pod = fixture.Vehicle(platform, "pod", {0.0, 2000.0, 0.0});
	const entt::entity tug = fixture.Vehicle(platform, "tug", {300.0, 2000.0, 0.0});
	const entt::entity second = fixture.Vehicle(platform, "tug", {600.0, 2000.0, 0.0});
	for (const entt::entity vehicle : {pod, tug, second})
		fixture.world.Commands().Push(Dock::RequestBerth{{}, vehicle, platform, false});
	fixture.Step();
	CHECK(fixture.NumberOf(pod) == 2);
	CHECK(fixture.NumberOf(tug) == 1);
	CHECK(fixture.NumberOf(second) == 0);
	CHECK(fixture.Events<Dock::BerthQueued>().size() == 1);
}


TEST_CASE("Docks: a class ranked above or level with a larger one is not given its hulls")
{
	DockTests::Fixture fixture{false};
	Dock::Docks &docks = fixture.docks;

	// Each is a class by itself; the ranks are the game's, and these do not follow the sizes.
	docks.DefineBerthClass("long", {0, {140.0f, 50.0f, 30.0f}, {80.0f, 180.0f}});
	docks.DefineBerthClass("short", {1, {25.0f, 20.0f, 8.0f}, {35.0f, 40.0f}});
	docks.DefineBerthClass("level", {0, {25.0f, 20.0f, 8.0f}, {35.0f, 40.0f}});
	docks.DefineVehicle("destroyer", {"Destroyer", 130.0f, 45.0f, 25.0f, "long", {}});
	docks.DefineVehicle("pod", {"Pod", 18.0f, 12.0f, 5.0f, "level", {}});
	CHECK_FALSE(docks.Fits(*docks.FindVehicle("destroyer"), "short"));
	CHECK_FALSE(docks.Fits(*docks.FindVehicle("destroyer"), "level"));
	CHECK(docks.Fits(*docks.FindVehicle("destroyer"), "long"));

	// Level in rank and within its largest vehicle: a pod lands on a long berth, and on a short one.
	CHECK(docks.Fits(*docks.FindVehicle("pod"), "long"));
	CHECK(docks.Fits(*docks.FindVehicle("pod"), "short"));

	Dock::PlatformLayout dock;
	dock.displayName = "Dock";
	dock.decks = {{{0.0, 0.0, 0.0}, {400.0, 20.0, 400.0}}};
	dock.berths = {{"short", {0.0, 10.0, 0.0}}};
	docks.DefineLayout("dock", dock);
	const entt::entity platform =
	    docks.MakePlatform(fixture.world, DockTests::kHarbour, DockTests::kFerry, "dock");
	const entt::entity destroyer = fixture.Vehicle(platform, "destroyer", {0.0, 2000.0, 0.0});
	fixture.world.Commands().Push(Dock::RequestBerth{{}, destroyer, platform, false});
	fixture.Step();
	CHECK(fixture.NumberOf(destroyer) == 0);
	REQUIRE(fixture.Events<Dock::BerthRefused>().size() == 1);
	CHECK(fixture.Events<Dock::BerthRefused>()[0].reason.key == "reason.dock.no_berth_fits");
}


TEST_CASE("Docks: a ship asking for a feature is given only a pad that offers it, and queues for one")
{
	DockTests::Fixture fixture{false};
	Dock::Docks &docks = fixture.docks;
	for (const auto &[name, berthClass] : DockTests::SampleClasses())
		docks.DefineBerthClass(name, berthClass);
	docks.DefineVehicle("skiff", {"Skiff", 9.8f, 6.4f, 1.8f, "skiff", {}});

	// Berth 1 a plain corvette's, berth 2 a frigate's that offers a dry dock, berth 3 one for display
	// that says it does, which no vehicle is given.
	Dock::PlatformLayout yard;
	yard.displayName = "Yard";
	yard.decks = {{{0.0, 0.0, 0.0}, {400.0, 20.0, 400.0}}};
	yard.berths = {
	    {"corvette", {-100.0, 10.0, 0.0}},
	    {"frigate", {0.0, 10.0, 0.0}, {0.0, 1.0, 0.0}, {0.0, 0.0, -1.0}, false, {}, {"dry-dock"}},
	    {"corvette", {100.0, 10.0, 0.0}, {0.0, 1.0, 0.0}, {0.0, 0.0, -1.0}, true, {}, {"dry-dock"}},
	};
	docks.DefineLayout("yard", yard);
	const entt::entity platform =
	    docks.MakePlatform(fixture.world, DockTests::kHarbour, DockTests::kFerry, "yard");
	const entt::registry &registry = fixture.world.Registry();
	CHECK_FALSE(docks.Offers(registry, fixture.BerthNumbered(platform, 1), "dry-dock"));
	CHECK(docks.Offers(registry, fixture.BerthNumbered(platform, 2), "dry-dock"));
	CHECK_FALSE(docks.Offers(registry, fixture.BerthNumbered(platform, 2), "paint"));
	CHECK_FALSE(docks.Offers(registry, platform, "dry-dock"));

	// The first is given the dry dock over the smaller free berth, which the second, asking for none,
	// takes; the third waits for the dry dock; the fourth asks for what no berth offers.
	const entt::entity first = fixture.Vehicle(platform, "skiff", {0.0, 2000.0, 0.0});
	const entt::entity second = fixture.Vehicle(platform, "skiff", {300.0, 2000.0, 0.0});
	const entt::entity third = fixture.Vehicle(platform, "skiff", {600.0, 2000.0, 0.0});
	const entt::entity fourth = fixture.Vehicle(platform, "skiff", {900.0, 2000.0, 0.0});
	fixture.world.Commands().Push(Dock::RequestBerth{{}, first, platform, false, "dry-dock"});
	fixture.world.Commands().Push(Dock::RequestBerth{{}, second, platform, false});
	fixture.world.Commands().Push(Dock::RequestBerth{{}, third, platform, false, "dry-dock"});
	fixture.world.Commands().Push(Dock::RequestBerth{{}, fourth, platform, false, "paint"});
	fixture.Step();
	CHECK(fixture.NumberOf(first) == 2);
	CHECK(fixture.NumberOf(second) == 1);
	CHECK(fixture.NumberOf(third) == 0);
	CHECK(registry.get<Dock::Docking>(third).stage == Dock::Stage::Queued);
	CHECK_FALSE(registry.all_of<Dock::Docking>(fourth));
	REQUIRE(fixture.Events<Dock::BerthRefused>().size() == 1);
	CHECK(fixture.Events<Dock::BerthRefused>()[0].vehicle == fourth);
	CHECK(fixture.Events<Dock::BerthRefused>()[0].reason.key == "reason.dock.no_berth_offers");

	// The plain berth coming free is not the third's; the dry dock is.
	fixture.world.Commands().Push(Dock::ReleaseBerth{{}, second});
	fixture.Step();
	CHECK(fixture.NumberOf(third) == 0);
	fixture.world.Commands().Push(Dock::ReleaseBerth{{}, first});
	fixture.Step();
	CHECK(fixture.NumberOf(third) == 2);

	CHECK(registry.get<Dock::Docking>(third).feature == "dry-dock");
}


TEST_CASE("Dock definitions: a layout's pad keeps its features through its file")
{
	Dock::RegisterTypes();
	Dock::PlatformLayout layout;
	layout.decks = {{{0.0, 0.0, 0.0}, {200.0, 20.0, 200.0}}};
	layout.berths = {
	    {"frigate",
	     {0.0, 10.0, 0.0},
	     {0.0, 1.0, 0.0},
	     {0.0, 0.0, -1.0},
	     false,
	     {},
	     {"dry-dock", "fuel"}},
	    {"frigate", {0.0, 10.0, 90.0}}};
	const auto read = Serialise::YamlArchive::Read<Dock::PlatformLayout>(
	    Serialise::YamlArchive::Write(layout, {Dock::kPlatformVersion}), Dock::PlatformMigrations());
	REQUIRE(read.berths.size() == 2);
	CHECK(read.berths[0].features == std::vector<std::string>{"dry-dock", "fuel"});
	CHECK(read.berths[1].features.empty());

	// A file that leaves the field out, as every one written before it does, reads as offering none.
	const auto bare = Serialise::YamlArchive::Read<Dock::PlatformLayout>(
	    "version: 2\nberths:\n  - {class: frigate, position: [0, 10, 0]}\n",
	    Dock::PlatformMigrations());
	REQUIRE(bare.berths.size() == 1);
	CHECK(bare.berths[0].features.empty());
}


TEST_CASE("Docks: a full station's queue is served in order as pads come free")
{
	Yard yard;
	const entt::entity first = yard.Waiting("frigate");
	const entt::entity second = yard.Waiting("frigate");
	const entt::entity destroyer = yard.Waiting("destroyer");
	const entt::entity waiting = yard.Waiting("frigate");
	const entt::entity skiff = yard.Waiting("skiff");
	const entt::entity small = yard.Waiting("skiff");
	const entt::entity last = yard.Waiting("frigate");
	for (const entt::entity vehicle : {first, second, destroyer, waiting, skiff, small, last})
		yard.Ask(vehicle);
	yard.Step();

	// The skiff behind the waiting frigate takes the corvette berth, which the frigate does not fit;
	// the next skiff finds nothing, the display berth being no one's.
	CHECK(
	    yard.Given() == std::vector<std::pair<entt::entity, std::uint32_t>>{
	                        {first, 1}, {second, 5}, {destroyer, 3}, {skiff, 2}});
	REQUIRE(
	    yard.world.Registry().get<Dock::Platform>(yard.platform).queue ==
	    std::vector<entt::entity>{waiting, small, last});

	// Berths come free one at a time, and each goes to the first in the queue it fits.
	yard.events.clear();
	yard.world.Commands().Push(Dock::ReleaseBerth{{}, destroyer});
	yard.Step();
	CHECK(yard.Given() == std::vector<std::pair<entt::entity, std::uint32_t>>{{waiting, 3}});
	yard.events.clear();
	yard.world.Commands().Push(Dock::ReleaseBerth{{}, skiff});
	yard.world.Commands().Push(Dock::ReleaseBerth{{}, second});
	yard.Step();
	CHECK(yard.Given() == std::vector<std::pair<entt::entity, std::uint32_t>>{{small, 2}, {last, 5}});
	CHECK(yard.world.Registry().get<Dock::Platform>(yard.platform).queue.empty());
	CHECK(yard.Events<Dock::BerthReleased>().size() == 2);
}


namespace
{
// A game's mark on a vehicle its rules serve first.
struct Favoured
{
};
} // namespace


TEST_CASE("Docks: a game's rules refuse a vehicle with its own reason and move another up the queue")
{
	Yard yard;
	const entt::entity rival = yard.Waiting("frigate");
	const entt::entity docked = yard.Waiting("destroyer");
	const entt::entity early = yard.Waiting("destroyer");
	const entt::entity late = yard.Waiting("destroyer");
	const entt::entity favoured = yard.Waiting("destroyer");
	yard.world.Registry().emplace<Favoured>(favoured);
	yard.docks.SetControl(
	    {.admit = [rival](const Sim::SimWorld &, const Dock::RequestBerth &request)
	         -> std::optional<Sim::Reason>
	     {
		     if (request.vehicle == rival)
			     return Sim::Reason{
			         "reason.test.rival", {Sim::ReasonArgument::Entity(request.platform)}};
		     return std::nullopt;
	     },
	     .rank = [](const Sim::SimWorld &world, entt::entity, entt::entity vehicle) -> std::int64_t
	     { return world.Registry().all_of<Favoured>(vehicle) ? 1 : 0; }});

	// A destroyer fits only berth 3, so every destroyer after the first waits for it.
	for (const entt::entity vehicle : {rival, docked, early, late, favoured})
		yard.Ask(vehicle);
	yard.Step();
	const std::vector<Dock::BerthRefused> refused = yard.Events<Dock::BerthRefused>();
	REQUIRE(refused.size() == 1);
	CHECK(refused[0].vehicle == rival);
	CHECK(refused[0].reason.key == "reason.test.rival");
	CHECK(yard.Given() == std::vector<std::pair<entt::entity, std::uint32_t>>{{docked, 3}});
	std::vector<std::pair<entt::entity, std::uint32_t>> places;
	for (const Dock::BerthQueued &queued : yard.Events<Dock::BerthQueued>())
		places.emplace_back(queued.vehicle, queued.place);
	CHECK(
	    places ==
	    std::vector<std::pair<entt::entity, std::uint32_t>>{{early, 1}, {late, 2}, {favoured, 1}});

	// The queue saved keeps the order they asked in: the rank is the rule's, asked as it is served.
	CHECK(
	    yard.world.Registry().get<Dock::Platform>(yard.platform).queue ==
	    std::vector<entt::entity>{early, late, favoured});

	// The favoured destroyer asked last and is served first; the others in the order they asked.
	for (const entt::entity next : {favoured, early, late})
	{
		const entt::entity holder =
		    yard.world.Registry().get<Dock::Berth>(yard.BerthNumbered(yard.platform, 3)).vehicle;
		yard.events.clear();
		yard.world.Commands().Push(Dock::ReleaseBerth{{}, holder});
		yard.Step();
		CHECK(yard.Given() == std::vector<std::pair<entt::entity, std::uint32_t>>{{next, 3}});
	}
}


TEST_CASE(
    "Docks: a ship a game's rule will not have clamped keeps its pad, and is clamped once it may be")
{
	Yard yard;
	bool ready = false;
	const entt::entity ship = yard.Waiting("destroyer");
	yard.docks.SetControl(
	    {.admit = {},
	     .rank = {},
	     .clamp = [&ready, ship](const Sim::SimWorld &, entt::entity vehicle)
	     { return vehicle != ship || ready; }});
	yard.Ask(ship);
	yard.Step();
	const auto stage = [&] { return yard.world.Registry().get<Dock::Docking>(ship).stage; };
	const auto &berth = yard.world.Registry().get<Dock::Berth>(yard.BerthNumbered(yard.platform, 3));

	yard.PutOn(ship, 3, 25.0);
	yard.Step();
	CHECK(stage() == Dock::Stage::Inbound);
	CHECK(berth.vehicle == ship);
	CHECK(yard.Events<Dock::Landed>().empty());

	ready = true;
	yard.PutOn(ship, 3, 25.0);
	yard.Step();
	CHECK(stage() == Dock::Stage::Docked);
	CHECK(yard.Events<Dock::Landed>().size() == 1);
}


TEST_CASE("Docks: a queue no pad is free for is not ranked again each step")
{
	Yard yard;
	int asked = 0;
	yard.docks.SetControl(
	    {.admit = {},
	     .rank = [&asked](const Sim::SimWorld &, entt::entity, entt::entity) -> std::int64_t
	     { return ++asked; }});
	const entt::entity holder = yard.Waiting("destroyer");
	yard.docks.Park(yard.world, holder, yard.BerthNumbered(yard.platform, 3));
	for (int waiting = 0; waiting < 3; ++waiting)
		yard.Ask(yard.Waiting("destroyer"));
	yard.Step();
	asked = 0;
	yard.Run(1.0);
	CHECK(asked == 0);
	yard.world.Commands().Push(Dock::ReleaseBerth{{}, holder, false});
	for (int step = 0; step < 60 * 30 && yard.Given().empty(); ++step)
		yard.Step();
	CHECK(yard.Given().size() == 1);
	CHECK(asked > 0);
}


TEST_CASE("Docks: a reservation not landed on in time lapses, and the pad goes to the next in line")
{
	Yard yard;

	// The frigate and destroyer berths held by vehicles parked on them, which hold them for good.
	for (const auto &[vehicle, number] : std::vector<std::pair<std::string, std::uint32_t>>{
	         {"frigate", 1}, {"frigate", 5}, {"destroyer", 3}})
		yard.docks.Park(yard.world, yard.Waiting(vehicle), yard.BerthNumbered(yard.platform, number));
	const entt::entity late = yard.Waiting("skiff");
	const entt::entity next = yard.Waiting("skiff");
	yard.Ask(late);
	yard.Ask(next);
	yard.Step();
	CHECK(yard.Given() == std::vector<std::pair<entt::entity, std::uint32_t>>{{late, 2}});

	// Two seconds, 120 steps from the one it was given in.
	yard.Run(2.0 - DockTests::kStep * 1.5);
	CHECK(yard.Events<Dock::BerthLapsed>().empty());
	yard.Run(DockTests::kStep * 2.0);
	const std::vector<Dock::BerthLapsed> lapsed = yard.Events<Dock::BerthLapsed>();
	REQUIRE(lapsed.size() == 1);
	CHECK(lapsed[0].vehicle == late);
	CHECK(lapsed[0].number == 2);
	CHECK_FALSE(yard.world.Registry().all_of<Dock::Docking>(late));
	CHECK(yard.Given().back() == std::pair{next, std::uint32_t{2}});
}


TEST_CASE("Docks: a reservation held two seconds is kept by a ship flown in for longer, coming nearer")
{
	// A skiff flown in from 2 km over the yard, which takes far longer than the reservation's two
	// seconds: it is put off while the skiff comes nearer, so the skiff lands.
	Yard yard;
	const entt::entity skiff = yard.Waiting("skiff");
	yard.world.Commands().Push(Dock::RequestBerth{{}, skiff, yard.platform, true});
	const auto docked = [&]
	{
		const auto *docking = yard.world.Registry().try_get<Dock::Docking>(skiff);
		return docking && docking->stage == Dock::Stage::Docked;
	};
	for (int step = 0; step < 60 * 120 && !docked(); ++step)
		yard.Step();
	CHECK(docked());
	CHECK(yard.Events<Dock::BerthLapsed>().empty());
}


TEST_CASE("Docks: a display pad is never given, and a ship parked holds its pad")
{
	Yard yard;
	for (const auto &[vehicle, number] : std::vector<std::pair<std::string, std::uint32_t>>{
	         {"frigate", 1}, {"skiff", 2}, {"destroyer", 3}, {"frigate", 5}})
		yard.docks.Park(yard.world, yard.Waiting(vehicle), yard.BerthNumbered(yard.platform, number));
	CHECK_THROWS_AS(
	    yard.docks.Park(yard.world, yard.Waiting("skiff"), yard.BerthNumbered(yard.platform, 4)),
	    std::invalid_argument);
	const entt::entity skiff = yard.Waiting("skiff");
	yard.Ask(skiff);
	yard.Run(1.0);
	CHECK(yard.Given().empty());
	CHECK(yard.Events<Dock::BerthQueued>().size() == 1);
	CHECK(yard.BerthOf(yard.BerthNumbered(yard.platform, 4)).state == Dock::BerthState::Free);

	// The parked vehicles are clamped where they rest, out of flight.
	const entt::entity parked = yard.BerthOf(yard.BerthNumbered(yard.platform, 2)).vehicle;
	CHECK(Dock::IsDocked(yard.world.Registry(), parked, yard.platform));
	CHECK(yard.world.Registry().get<Physics::Body>(parked).kind == Physics::BodyKind::Kinematic);
}


TEST_CASE("Docks: a ship that could not be kept on its pad or flown off it is not parked")
{
	Yard yard;
	entt::registry &registry = yard.world.Registry();
	const entt::entity berth = yard.BerthNumbered(yard.platform, 2);
	const entt::entity skiff = yard.Waiting("skiff");
	registry.emplace<Dock::LetGo>(skiff, Dock::LetGo{yard.platform});
	SUBCASE("in another local frame")
	{
		registry.remove<Physics::LocalFrame>(skiff);
	}
	SUBCASE("with no handling")
	{
		registry.remove<Physics::Handling>(skiff);
	}
	SUBCASE("with no controls")
	{
		registry.remove<Physics::FlightControls>(skiff);
	}
	CHECK_THROWS_AS(yard.docks.Park(yard.world, skiff, berth), std::invalid_argument);
	CHECK(yard.BerthOf(berth).state == Dock::BerthState::Free);
	CHECK_FALSE(registry.all_of<Dock::Docking>(skiff));
	CHECK(registry.all_of<Dock::LetGo>(skiff));
}


TEST_CASE(
    "Docks: a request is refused, saying why, for a ship its sender does not control or cannot dock")
{
	Yard yard;
	entt::registry &registry = yard.world.Registry();
	const entt::entity vehicle = yard.Waiting("skiff");
	const Sim::Controller one{Sim::ControllerKind::Player, 1};
	const Sim::Controller two{Sim::ControllerKind::Player, 2};
	registry.emplace<Sim::ControlledBy>(vehicle, one);
	yard.Ask(vehicle, two);
	yard.world.Commands().Push(Dock::ReleaseBerth{{}, vehicle});
	yard.Ask(vehicle, one);
	yard.Ask(vehicle, one);
	yard.world.Commands().Push(Dock::RequestBerth{{}, vehicle, vehicle, false});
	yard.Ask(yard.Waiting("cruiser"));
	const entt::entity away = yard.Waiting("skiff");
	registry.replace<Sim::InFrame>(away, Sim::FrameId("Vesper"));
	registry.remove<Physics::LocalFrame>(away);
	yard.Ask(away);
	yard.world.Commands().Push(Dock::ReleaseBerth{two, vehicle});
	yard.Step();
	const auto platform = std::format("entity {:#x}", entt::to_integral(yard.platform));
	CHECK(
	    yard.Refusals() ==
	    std::vector<std::string>{
	        "reason.dock.not_controller()", "reason.dock.holds_nothing()",
	        std::format("reason.dock.already_holds_berth(2, {})", platform),
	        "reason.dock.not_a_platform()", std::format("reason.dock.no_berth_fits({})", platform),
	        std::format("reason.dock.other_frame({})", platform), "reason.dock.not_controller()"});
	CHECK(yard.Given() == std::vector<std::pair<entt::entity, std::uint32_t>>{{vehicle, 2}});
}


TEST_CASE(
    "Docks: who flies a ship is set while it waits, and refused for a ship that is not its sender's")
{
	Yard yard;
	entt::registry &registry = yard.world.Registry();
	const entt::entity first = yard.Waiting("destroyer");
	const entt::entity second = yard.Waiting("destroyer");
	const entt::entity idle = yard.Waiting("skiff");
	const Sim::Controller one{Sim::ControllerKind::Player, 1};
	const Sim::Controller two{Sim::ControllerKind::Player, 2};
	registry.emplace<Sim::ControlledBy>(second, one);
	yard.Ask(first);
	yard.Ask(second, one);
	yard.Step();
	REQUIRE(registry.get<Dock::Docking>(second).stage == Dock::Stage::Queued);
	yard.events.clear();

	yard.world.Commands().Push(Dock::FlyApproach{two, second, true});
	yard.world.Commands().Push(Dock::FlyApproach{{}, idle, true});
	yard.world.Commands().Push(Dock::FlyApproach{{}, entt::null, true});
	yard.world.Commands().Push(Dock::FlyApproach{one, second, true});
	yard.world.Commands().Push(Dock::FlyApproach{one, second, true});
	yard.Step();
	CHECK(
	    yard.Refusals() == std::vector<std::string>{
	                           "reason.dock.not_controller()", "reason.dock.holds_nothing()",
	                           "reason.dock.holds_nothing()"});
	REQUIRE(registry.get<Dock::Docking>(second).fly);
	CHECK(registry.get<Dock::Docking>(second).stage == Dock::Stage::Queued);
	CHECK_FALSE(registry.get<Dock::Docking>(first).fly);

	// Given the berth when the one ahead gives it up, it is flown in.
	yard.world.Commands().Push(Dock::ReleaseBerth{{}, first});
	yard.Step();
	REQUIRE(yard.NumberOf(second) == 3);
	REQUIRE(registry.all_of<Ai::Destination>(second));
	CHECK(registry.get<Ai::Destination>(second).entity == yard.BerthNumbered(yard.platform, 3));
}


TEST_CASE("Docks: a pad clamps only the ship it was given to")
{
	Yard yard;
	const entt::entity given = yard.Waiting("skiff");
	const entt::entity other = yard.Waiting("skiff");
	yard.Ask(given);
	yard.Ask(other);
	yard.Step();
	REQUIRE(yard.NumberOf(given) == 2);
	REQUIRE(yard.NumberOf(other) == 1);

	// The other vehicle set down on the given one's berth, at rest, turned to it: not clamped.
	yard.PutOn(other, 2, 1.8);
	yard.Run(0.5);
	CHECK(yard.Events<Dock::Landed>().empty());
	CHECK(yard.world.Registry().get<Physics::Body>(other).kind == Physics::BodyKind::Dynamic);

	// Its own vehicle is.
	yard.PutOn(other, 1, 1.8);
	yard.PutOn(given, 2, 1.8);
	yard.Step();
	const std::vector<Dock::Landed> landed = yard.Events<Dock::Landed>();
	REQUIRE(landed.size() == 2);
	CHECK(landed[0].vehicle == given);
	CHECK(landed[0].number == 2);
	CHECK(Dock::IsDocked(yard.world.Registry(), given, yard.platform));
	CHECK(yard.BerthOf(yard.BerthNumbered(yard.platform, 2)).state == Dock::BerthState::Holding);
}


TEST_CASE("Docks: a platform gone is given up by a release or by the step, and its pads go with it")
{
	for (const bool release : {true, false})
	{
		CAPTURE(release);
		Yard yard;
		entt::registry &registry = yard.world.Registry();
		const entt::entity skiff = yard.Waiting("skiff");
		yard.Ask(skiff);
		yard.Step();
		REQUIRE(yard.NumberOf(skiff) == 2);
		const std::vector<entt::entity> berths = registry.get<Dock::Platform>(yard.platform).berths;
		registry.destroy(yard.platform);
		if (release)
			yard.world.Commands().Push(Dock::ReleaseBerth{{}, skiff, false});
		yard.Step();
		CHECK_FALSE(registry.all_of<Dock::Docking>(skiff));
		CHECK(yard.Events<Dock::BerthReleased>().size() == 1);
		CHECK(yard.Refusals().empty());
		for (const entt::entity berth : berths)
			CHECK_FALSE(registry.valid(berth));
	}
}


TEST_CASE("Docks: a pad given up is not given to a ship in the queue that has left the station")
{
	Yard yard;
	entt::registry &registry = yard.world.Registry();
	const entt::entity holder = yard.Waiting("destroyer");
	const entt::entity gone = yard.Waiting("destroyer");
	const entt::entity next = yard.Waiting("destroyer");
	for (const entt::entity vehicle : {holder, gone, next})
		yard.Ask(vehicle);
	yard.Step();
	REQUIRE(yard.NumberOf(holder) == 3);

	// Gone into transit, out of every frame, and then the berth given up in the same step.
	registry.replace<Sim::InFrame>(gone, Sim::kNoFrame);
	yard.events.clear();
	yard.world.Commands().Push(Dock::ReleaseBerth{{}, holder});
	yard.Step();
	CHECK(yard.Given() == std::vector<std::pair<entt::entity, std::uint32_t>>{{next, 3}});
	CHECK_FALSE(registry.all_of<Dock::Docking>(gone));
	CHECK(registry.get<Dock::Platform>(yard.platform).queue.empty());
}


TEST_CASE("Docks: a ship flown off its pad by another destination holds the pad until it is clear")
{
	// Flown out by the docks or lifted by its thrusters; and its pilot's point by the deck, or by the
	// berth itself, as the docks' own way out is.
	bool fly = false;
	bool byBerth = false;
	SUBCASE("flown out, by the deck")
	{
		fly = true;
	}
	SUBCASE("flown out, by the berth")
	{
		fly = true;
		byBerth = true;
	}
	SUBCASE("lifted, by the deck")
	{
	}
	SUBCASE("lifted, by the berth")
	{
		byBerth = true;
	}
	Yard yard;
	entt::registry &registry = yard.world.Registry();
	const entt::entity skiff = yard.Waiting("skiff");
	yard.docks.Park(yard.world, skiff, yard.BerthNumbered(yard.platform, 2));
	registry.emplace<Ai::Steered>(skiff);
	yard.world.Commands().Push(Dock::ReleaseBerth{{}, skiff, fly});
	yard.Step();
	REQUIRE(registry.get<Dock::Docking>(skiff).stage == Dock::Stage::Leaving);

	// Its pilot's point a little over where it lay, which it has reached at once: not the docks' way
	// out, so the berth is not given up there.
	Ai::Destination over;
	over.entity = byBerth ? yard.BerthNumbered(yard.platform, 2) : yard.platform;
	const glm::dvec3 lay = Sim::ToLocal(
	    registry.get<Sim::Transform>(over.entity), registry.get<Sim::Transform>(skiff).position);
	over.byShape = true;
	over.offset = lay + glm::dvec3{0.0, 2.0, 0.0};
	yard.world.Commands().Push(Ai::SetDestination{{}, skiff, over});
	yard.Run(3.0);
	REQUIRE(registry.all_of<Dock::Docking>(skiff));
	CHECK(registry.get<Dock::Docking>(skiff).stage == Dock::Stage::Leaving);
	CHECK(yard.BerthOf(yard.BerthNumbered(yard.platform, 2)).state == Dock::BerthState::Holding);
	CHECK(yard.Events<Dock::BerthReleased>().empty());

	// Flown clear, it gives the berth up, and keeps its pilot's destination.
	Ai::Destination away = over;
	away.offset = lay + glm::dvec3{0.0, 100.0, 0.0};
	yard.world.Commands().Push(Ai::SetDestination{{}, skiff, away});
	for (int step = 0; step < 60 * 60 && registry.all_of<Dock::Docking>(skiff); ++step)
		yard.Step();
	CHECK_FALSE(registry.all_of<Dock::Docking>(skiff));
	CHECK(yard.BerthOf(yard.BerthNumbered(yard.platform, 2)).state == Dock::BerthState::Free);
	REQUIRE(registry.all_of<Ai::Destination>(skiff));
	CHECK(registry.get<Ai::Destination>(skiff).offset == away.offset);
}


TEST_CASE("Docks: a ship that gives up its place in the queue keeps the destination it had")
{
	Yard yard;
	entt::registry &registry = yard.world.Registry();
	yard.docks.Park(yard.world, yard.Waiting("destroyer"), yard.BerthNumbered(yard.platform, 3));
	const entt::entity waiting = yard.Waiting("destroyer");
	registry.emplace<Ai::Steered>(waiting);
	Ai::Destination holding;
	holding.offset = registry.get<Sim::Transform>(waiting).position -
	                 registry.get<Sim::Transform>(yard.platform).position;
	yard.world.Commands().Push(Ai::SetDestination{{}, waiting, holding});
	yard.world.Commands().Push(Dock::RequestBerth{{}, waiting, yard.platform, true});
	yard.world.Commands().Push(Dock::ReleaseBerth{{}, waiting});
	yard.Step();
	CHECK_FALSE(registry.all_of<Dock::Docking>(waiting));
	REQUIRE(registry.all_of<Ai::Destination>(waiting));
	CHECK(registry.get<Ai::Destination>(waiting).offset == holding.offset);
}


TEST_CASE("Docks: a departure that comes no nearer its way out for half a minute lets the ship go")
{
	Yard yard;
	entt::registry &registry = yard.world.Registry();
	const entt::entity skiff = yard.Waiting("skiff");
	const entt::entity berth = yard.BerthNumbered(yard.platform, 2);

	// Parking clears a let-go left from before, as a request for a berth does below.
	registry.emplace<Dock::LetGo>(skiff, Dock::LetGo{yard.platform});
	yard.docks.Park(yard.world, skiff, berth);
	CHECK_FALSE(registry.all_of<Dock::LetGo>(skiff));

	// A hoist on the yard's rails, a frigate's hull 20 m over the pad, in the way of the lift.
	const entt::entity hoist = registry.create();
	Physics::OnRails rails = registry.get<Physics::OnRails>(berth);
	rails.offset += rails.turn * glm::dvec3{0.0, 20.0, 0.0};
	registry.emplace<Sim::Transform>(
	    hoist, yard.physics.RailsPlace(DockTests::kHarbour, rails, yard.world.Clock().Now()));
	registry.emplace<Sim::InFrame>(hoist, DockTests::kHarbour);
	registry.emplace<Physics::LocalFrame>(hoist, registry.get<Physics::LocalFrame>(yard.platform));
	registry.emplace<Physics::Body>(
	    hoist, Physics::Body{Physics::BodyKind::Kinematic, Dock::Docks::VehicleShape("frigate")});
	registry.emplace<Physics::OnRails>(hoist, rails);
	registry.emplace<Physics::Velocity>(hoist);

	// Lifted into it by its pilot, it holds the pad while the lift may yet get somewhere.
	yard.world.Commands().Push(Dock::ReleaseBerth{{}, skiff, false});
	yard.Run(25.0);
	REQUIRE(registry.all_of<Dock::Docking>(skiff));
	CHECK(registry.get<Dock::Docking>(skiff).stage == Dock::Stage::Leaving);
	CHECK(yard.BerthOf(berth).state == Dock::BerthState::Holding);
	CHECK(yard.Events<Dock::DepartureStalled>().empty());

	// Half a minute without coming a metre nearer the point it is lifted to: let go, and said so.
	yard.Run(Dock::kStallSeconds);
	CHECK_FALSE(registry.all_of<Dock::Docking>(skiff));
	CHECK(yard.BerthOf(berth).state == Dock::BerthState::Free);
	const std::vector<Dock::DepartureStalled> stalled = yard.Events<Dock::DepartureStalled>();
	REQUIRE(stalled.size() == 1);
	CHECK(stalled[0].vehicle == skiff);
	CHECK(stalled[0].platform == yard.platform);
	CHECK(stalled[0].number == 2);
	CHECK(yard.Events<Dock::BerthReleased>().empty());
	CHECK(yard.collisions.size() >= 1);

	// The simulation keeps that it was let go, for the game to read; a new request for a berth clears
	// it.
	REQUIRE(registry.all_of<Dock::LetGo>(skiff));
	CHECK(registry.get<Dock::LetGo>(skiff).platform == yard.platform);
	yard.world.Commands().Push(Dock::RequestBerth{{}, skiff, yard.platform, false});
	yard.Run(0.5);
	CHECK(registry.all_of<Dock::Docking>(skiff));
	CHECK_FALSE(registry.all_of<Dock::LetGo>(skiff));
}


TEST_CASE("Docks: a let-go stays on a ship whose request for a berth is refused, until one is admitted")
{
	Yard yard;
	entt::registry &registry = yard.world.Registry();
	const entt::entity skiff = yard.Waiting("skiff");
	registry.emplace<Dock::LetGo>(skiff, Dock::LetGo{yard.platform});

	// The game's rules refuse it first, then let it in.
	bool open = false;
	yard.docks.SetControl(
	    {.admit = [&open](const Sim::SimWorld &, const Dock::RequestBerth &request)
	         -> std::optional<Sim::Reason>
	     {
		     if (open)
			     return std::nullopt;
		     return Sim::Reason{"reason.test.closed", {Sim::ReasonArgument::Entity(request.platform)}};
	     },
	     .rank = {}});
	yard.Ask(skiff);
	yard.Step();
	REQUIRE(yard.Events<Dock::BerthRefused>().size() == 1);
	CHECK_FALSE(registry.all_of<Dock::Docking>(skiff));
	REQUIRE(registry.all_of<Dock::LetGo>(skiff));
	CHECK(registry.get<Dock::LetGo>(skiff).platform == yard.platform);

	// A request refused for its own faults is no different: a platform that is not one.
	yard.world.Commands().Push(Dock::RequestBerth{{}, skiff, skiff, false});
	yard.Step();
	CHECK_FALSE(registry.all_of<Dock::Docking>(skiff));
	CHECK(registry.all_of<Dock::LetGo>(skiff));

	open = true;
	yard.Ask(skiff);
	yard.Step();
	CHECK(registry.all_of<Dock::Docking>(skiff));
	CHECK_FALSE(registry.all_of<Dock::LetGo>(skiff));
}


TEST_CASE("Docks: a let-go is saved with the world and loaded back naming its platform")
{
	Yard yard;
	const entt::entity skiff = yard.Waiting("skiff");
	yard.world.Registry().emplace<Dock::LetGo>(skiff, Dock::LetGo{yard.platform});
	const std::vector<std::byte> saved = yard.world.Save();
	const std::uint64_t hash = yard.world.StateHash();

	Yard loaded;
	loaded.world.Load(saved);
	REQUIRE(loaded.world.Registry().all_of<Dock::LetGo>(skiff));
	CHECK(loaded.world.Registry().get<Dock::LetGo>(skiff).platform == yard.platform);
	CHECK(loaded.world.StateHash() == hash);
}
