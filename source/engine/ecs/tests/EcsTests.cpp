#include <jettison/ecs/Scheduler.h>
#include <jettison/jobs/WorkerPool.h>

#include <doctest/doctest.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <mutex>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

using namespace Jettison::Ecs;

namespace
{
struct Position
{
};
struct Velocity
{
};
struct Health
{
};


// A system that records its name when it runs, so a test can read the order back.
SystemDescription Recording(
    std::vector<std::string> &log, std::string name, TickPhase phase = TickPhase::Simulation,
    std::vector<std::string> after = {}, Access access = {})
{
	return {
	    name, phase, std::move(access), std::move(after),
	    [&log, name](entt::registry &, double) { log.push_back(name); }};
}
} // namespace


TEST_CASE("Ecs: a phase runs its own systems, in registration order when nothing constrains them")
{
	std::vector<std::string> log;
	Scheduler scheduler;
	scheduler.Register(Recording(log, "economy"));
	scheduler.Register(Recording(log, "camera", TickPhase::Presentation));
	scheduler.Register(Recording(log, "orbits"));
	scheduler.Register(Recording(log, "ai"));

	entt::registry registry;
	scheduler.Run(TickPhase::Simulation, registry, 0.05);
	CHECK(log == std::vector<std::string>{"economy", "orbits", "ai"});
	CHECK(scheduler.Order(TickPhase::Presentation) == std::vector<std::string>{"camera"});
	CHECK(scheduler.Order(TickPhase::Render).empty());
}


TEST_CASE("Ecs: after constraints order a phase, naming systems registered before or after")
{
	std::vector<std::string> log;
	Scheduler scheduler;
	scheduler.Register(Recording(log, "trade", TickPhase::Simulation, {"ai", "economy"}));
	scheduler.Register(Recording(log, "economy"));
	scheduler.Register(Recording(log, "ai", TickPhase::Simulation, {"orbits"}));
	scheduler.Register(Recording(log, "orbits"));
	scheduler.Register(Recording(log, "audit"));
	scheduler.Validate();

	CHECK(
	    scheduler.Order(TickPhase::Simulation) ==
	    std::vector<std::string>{"economy", "orbits", "ai", "trade", "audit"});
	entt::registry registry;
	scheduler.Run(TickPhase::Simulation, registry, 0.05);
	CHECK(log == scheduler.Order(TickPhase::Simulation));
}


TEST_CASE("Ecs: before constraints put a system ahead of one that does not name it")
{
	std::vector<std::string> log;
	Scheduler scheduler;
	const auto make = [&log](
	                      std::string name, std::vector<std::string> after,
	                      std::vector<std::string> before, TickPhase phase = TickPhase::Simulation)
	{
		SystemDescription system = Recording(log, std::move(name), phase, std::move(after));
		system.before = std::move(before);
		return system;
	};

	// flight and physics are another module's, which knows nothing of steering; index names a
	// system registered after it.
	scheduler.Register(Recording(log, "flight"));
	scheduler.Register(Recording(log, "physics", TickPhase::Simulation, {"flight"}));
	scheduler.Register(make("index", {}, {"steering"}));
	scheduler.Register(make("steering", {}, {"flight"}));
	scheduler.Validate();
	CHECK(
	    scheduler.Order(TickPhase::Simulation) ==
	    std::vector<std::string>{"index", "steering", "flight", "physics"});

	// A before orders as an after does: nothing here is ambiguous.
	CHECK(scheduler.Ambiguities(TickPhase::Simulation).empty());

	// late closes physics -> late -> index -> steering -> flight -> physics.
	CHECK_THROWS_WITH_AS(
	    scheduler.Register(make("late", {"physics"}, {"index"})),
	    "Scheduler: the order constraints form a cycle: 'flight' runs after 'steering', which runs "
	    "after 'index', which runs after 'late', which runs after 'physics', which runs after 'flight'",
	    std::logic_error);
	CHECK_THROWS_WITH_AS(
	    scheduler.Register(make("present", {}, {"flight"}, TickPhase::Presentation)),
	    doctest::Contains("'present' runs before 'flight', which is in another phase"),
	    std::logic_error);
	scheduler.Register(make("audit", {}, {"missing"}));
	CHECK_THROWS_WITH_AS(
	    scheduler.Validate(),
	    "Scheduler: system 'audit' runs before 'missing', which is not registered", std::logic_error);
}


TEST_CASE("Ecs: the delta time and the registry reach every system")
{
	Scheduler scheduler;
	double seen = 0.0;
	scheduler.Register(
	    {"spawn",
	     TickPhase::Simulation,
	     {},
	     {},
	     [](entt::registry &registry, double) { (void)registry.create(); }});
	scheduler.Register(
	    {"count",
	     TickPhase::Simulation,
	     {},
	     {"spawn"},
	     [&seen](entt::registry &registry, double delta)
	     { seen = delta * static_cast<double>(registry.view<entt::entity>().size()); }});
	entt::registry registry;
	scheduler.Run(TickPhase::Simulation, registry, 0.25);
	CHECK(seen == 0.25);
}


TEST_CASE("Ecs: registration errors are found at registration, and the scheduler stays usable")
{
	std::vector<std::string> log;
	Scheduler scheduler;
	CHECK_THROWS_WITH_AS(
	    scheduler.Register({"", TickPhase::Input, {}, {}, [](entt::registry &, double) {}}),
	    "Scheduler: a system needs a name", std::logic_error);
	CHECK_THROWS_WITH_AS(
	    scheduler.Register({"empty", TickPhase::Input, {}, {}, {}}),
	    doctest::Contains("has nothing to run"), std::logic_error);

	scheduler.Register(Recording(log, "a", TickPhase::Simulation, {"c"}));
	scheduler.Register(Recording(log, "b", TickPhase::Simulation, {"a"}));
	CHECK_THROWS_WITH_AS(
	    scheduler.Register(Recording(log, "a")), doctest::Contains("already registered"),
	    std::logic_error);

	// c closes a -> c -> b -> a.
	CHECK_THROWS_WITH_AS(
	    scheduler.Register(Recording(log, "c", TickPhase::Simulation, {"b"})),
	    "Scheduler: the order constraints form a cycle: 'a' runs after 'c', which runs after 'b', "
	    "which runs after 'a'",
	    std::logic_error);
	CHECK(scheduler.Order(TickPhase::Simulation).size() == 2);

	CHECK_THROWS_WITH_AS(
	    scheduler.Register(Recording(log, "late", TickPhase::Render, {"a"})),
	    doctest::Contains("'late' runs after 'a', which is in another phase"), std::logic_error);

	// The other direction: a waits for a c that turns up in another phase.
	CHECK_THROWS_WITH_AS(
	    scheduler.Register(Recording(log, "c", TickPhase::Render)),
	    doctest::Contains("'a' runs after 'c', which is in another phase"), std::logic_error);

	// a still names a c that never came.
	CHECK_THROWS_WITH_AS(
	    scheduler.Validate(), "Scheduler: system 'a' runs after 'c', which is not registered",
	    std::logic_error);
	entt::registry registry;
	CHECK_THROWS_AS(scheduler.Run(TickPhase::Simulation, registry, 0.0), std::logic_error);

	scheduler.Register(Recording(log, "c"));
	scheduler.Run(TickPhase::Simulation, registry, 0.0);
	CHECK(log == std::vector<std::string>{"c", "a", "b"});
}


TEST_CASE("Ecs: a cycle is named alone, not with the systems it holds up")
{
	std::vector<std::string> log;
	Scheduler scheduler;
	scheduler.Register(Recording(log, "market", TickPhase::Simulation, {"audit"}));
	scheduler.Register(Recording(log, "travel", TickPhase::Simulation, {"market"}));
	scheduler.Register(Recording(log, "berths", TickPhase::Simulation, {"travel"}));
	scheduler.Register(Recording(log, "seizure", TickPhase::Simulation, {"berths"}));
	CHECK_THROWS_WITH_AS(
	    scheduler.Register(Recording(log, "audit", TickPhase::Simulation, {"market"})),
	    "Scheduler: the order constraints form a cycle: 'market' runs after 'audit', which runs after "
	    "'market'",
	    std::logic_error);
}


TEST_CASE("Ecs: access conflicts that no constraint orders are reported, in run order")
{
	std::vector<std::string> log;
	Scheduler scheduler;
	scheduler.Register(Recording(
	    log, "integrate", TickPhase::Simulation, {}, Access::Of<Velocity>().Writing<Position>()));
	scheduler.Register(
	    Recording(log, "damage", TickPhase::Simulation, {}, Access::Of<Position>().Writing<Health>()));
	scheduler.Register(
	    Recording(log, "steer", TickPhase::Simulation, {}, Access::Of<Position>().Writing<Velocity>()));
	scheduler.Register(
	    Recording(log, "report", TickPhase::Simulation, {"damage"}, Access::Of<Health>()));
	scheduler.Register(
	    Recording(log, "census", TickPhase::Simulation, {}, Access::Of<Position, Health>()));

	CHECK(Access::Of<Position>().ConflictsWith(Access::Of<Velocity>().Writing<Position>()));
	CHECK_FALSE(Access::Of<Position>().ConflictsWith(Access::Of<Position>()));
	CHECK(Access::Of<>().Writing<Health>().ConflictsWith(Access::Of<>().Writing<Health>()));

	// damage -> report is ordered; census reads what damage writes but nothing orders them.
	const std::vector<std::pair<std::string, std::string>> expected{
	    {"integrate", "damage"}, {"integrate", "steer"}, {"integrate", "census"}, {"damage", "census"}};
	CHECK(scheduler.Ambiguities(TickPhase::Simulation) == expected);
}


TEST_CASE("Ecs: a const component is the component it is in a view, read or written")
{
	struct Position
	{
	};
	const auto nothing = [](entt::registry &, double) {};
	for (const bool readerFirst : {false, true})
	{
		CAPTURE(readerFirst);
		Scheduler scheduler;
		SystemDescription reader{
		    "reader", TickPhase::Simulation, Access::Of<const Position>(), {}, nothing};
		SystemDescription writer{
		    "writer", TickPhase::Simulation, Access::Of<>().Writing<Position>(), {}, nothing};
		scheduler.Register(readerFirst ? reader : writer);
		scheduler.Register(readerFirst ? writer : reader);
		CHECK(scheduler.Ambiguities(TickPhase::Simulation).size() == 1);
	}
	CHECK_FALSE(Access::Of<const Position>().ConflictsWith(Access::Of<Position>()));
}


TEST_CASE("Ecs: a system that declares no access conflicts with every system, one that touches nothing")
{
	std::vector<std::string> log;
	Scheduler scheduler;
	scheduler.Register(
	    Recording(log, "write", TickPhase::Simulation, {}, Access::Of<>().Writing<Position>()));
	scheduler.Register(Recording(log, "undeclared"));
	scheduler.Register(Recording(log, "nothing", TickPhase::Simulation, {}, Access::Of<>()));

	CHECK(Access{}.ConflictsWith(Access::Of<>()));
	CHECK(Access::Of<>().ConflictsWith(Access{}));
	CHECK_FALSE(Access::Of<>().ConflictsWith(Access::Of<>().Writing<Position>()));
	const std::vector<std::pair<std::string, std::string>> expected{
	    {"write", "undeclared"}, {"undeclared", "nothing"}};
	CHECK(scheduler.Ambiguities(TickPhase::Simulation) == expected);
}


TEST_CASE("Ecs: an ordering chain resolves an ambiguity even through a system that touches nothing")
{
	std::vector<std::string> log;
	Scheduler scheduler;
	scheduler.Register(
	    Recording(log, "write", TickPhase::Simulation, {}, Access::Of<>().Writing<Position>()));
	scheduler.Register(Recording(log, "barrier", TickPhase::Simulation, {"write"}));
	scheduler.Register(
	    Recording(log, "read", TickPhase::Simulation, {"barrier"}, Access::Of<Position>()));
	CHECK(scheduler.Ambiguities(TickPhase::Simulation).empty());
}


TEST_CASE("Ecs: afterIfRegistered orders a system after one that is registered, before or after it")
{
	std::vector<std::string> log;
	SystemDescription follower =
	    Recording(log, "follower", TickPhase::Simulation, {}, Access::Of<Position>());
	follower.afterIfRegistered = {"leader"};

	// Alone, it is ordered against nothing and Validate does not ask for the leader.
	Scheduler alone;
	alone.Register(follower);
	CHECK_NOTHROW(alone.Validate());

	// Registered after it, as before it: the leader runs first, and their conflict is ordered.
	for (const bool leaderFirst : {true, false})
	{
		Scheduler scheduler;
		const SystemDescription leader =
		    Recording(log, "leader", TickPhase::Simulation, {}, Access::Of<>().Writing<Position>());
		scheduler.Register(leaderFirst ? leader : follower);
		scheduler.Register(leaderFirst ? follower : leader);
		CHECK(scheduler.Order(TickPhase::Simulation) == std::vector<std::string>{"leader", "follower"});
		CHECK(scheduler.Ambiguities(TickPhase::Simulation).empty());
	}

	// And in another phase it is refused, as after's is.
	Scheduler crossed;
	crossed.Register(Recording(log, "leader", TickPhase::Presentation));
	CHECK_THROWS_WITH_AS(
	    crossed.Register(follower),
	    doctest::Contains("'follower' runs after 'leader', which is in another phase"),
	    std::logic_error);
}


TEST_CASE("Ecs: a system registered after a validation is validated again before the next run")
{
	std::vector<std::string> log;
	Scheduler scheduler;
	scheduler.Register(Recording(log, "first"));
	scheduler.Validate();
	scheduler.Register(Recording(log, "late", TickPhase::Simulation, {"missing"}));
	entt::registry registry;
	CHECK_THROWS_WITH_AS(
	    scheduler.Run(TickPhase::Simulation, registry, 0.0),
	    "Scheduler: system 'late' runs after 'missing', which is not registered", std::logic_error);
	CHECK(log.empty());
}


TEST_CASE("Ecs: an exception from a system stops its phase there")
{
	std::vector<std::string> log;
	Scheduler scheduler;
	scheduler.Register(Recording(log, "first"));
	scheduler.Register(
	    {"fails",
	     TickPhase::Simulation,
	     {},
	     {},
	     [](entt::registry &, double) { throw std::runtime_error{"bad step"}; }});
	scheduler.Register(Recording(log, "last"));
	entt::registry registry;
	CHECK_THROWS_WITH_AS(
	    scheduler.Run(TickPhase::Simulation, registry, 0.0), "bad step", std::runtime_error);
	CHECK(log == std::vector<std::string>{"first"});
}


TEST_CASE("Ecs: on workers, systems whose access does not conflict run at the same time")
{
	// Each waits for the other to start: run one after the other, neither sees both.
	std::atomic<int> started{0};
	std::atomic<int> metOther{0};
	const auto meeting = [&](entt::registry &, double)
	{
		++started;
		const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds{10};
		while (started.load() < 2 && std::chrono::steady_clock::now() < deadline)
			std::this_thread::yield();
		metOther += started.load() == 2 ? 1 : 0;
	};
	Scheduler scheduler;
	scheduler.Register(
	    {"steer", TickPhase::Simulation, Access::Of<Position>().Writing<Velocity>(), {}, meeting});
	scheduler.Register({"heal", TickPhase::Simulation, Access::Of<>().Writing<Health>(), {}, meeting});
	Jettison::Jobs::WorkerPool workers{2};
	entt::registry registry;
	scheduler.Run(TickPhase::Simulation, registry, 0.0, workers);
	CHECK(metOther.load() == 2);
}


TEST_CASE("Ecs: on workers, conflicting and constrained systems keep their order, on any threads")
{
	for (const std::size_t threads : {std::size_t{0}, std::size_t{1}, std::size_t{5}})
	{
		std::mutex mutex;
		std::vector<std::string> log;
		const auto entry = [&](std::string name, Access access, std::vector<std::string> after = {})
		{
			return SystemDescription{
			    name, TickPhase::Simulation, std::move(access), std::move(after),
			    [&, name](entt::registry &, double)
			    {
				    const std::scoped_lock lock{mutex};
				    log.push_back(name);
			    }};
		};
		Scheduler scheduler;
		scheduler.Register(entry("move", Access::Of<Velocity>().Writing<Position>()));
		scheduler.Register(entry("heal", Access::Of<>().Writing<Health>()));
		scheduler.Register(entry("steer", Access::Of<Position>().Writing<Velocity>()));
		scheduler.Register(entry("report", Access::Of<>(), {"heal"}));
		scheduler.Register(entry("anything", {}));
		scheduler.Register(entry("regen", Access::Of<>().Writing<Health>()));
		Jettison::Jobs::WorkerPool workers{threads};
		entt::registry registry;
		scheduler.Run(TickPhase::Simulation, registry, 0.0, workers);
		REQUIRE(log.size() == 6);
		const auto at = [&](std::string_view name)
		{ return std::ranges::find(log, name) - log.begin(); };
		CHECK(at("move") < at("steer"));
		CHECK(at("heal") < at("report"));
		CHECK(at("anything") == 4);
		CHECK(at("regen") == 5);
		CHECK(std::as_const(registry).storage<Health>() != nullptr);
	}
}


TEST_CASE(
    "Ecs: on workers, the first exception in run order of a batch is rethrown, and no later batch runs")
{
	std::atomic<bool> later{false};
	Scheduler scheduler;
	scheduler.Register(
	    {"first",
	     TickPhase::Simulation,
	     Access::Of<>().Writing<Position>(),
	     {},
	     [](entt::registry &, double)
	     {
		     std::this_thread::sleep_for(std::chrono::milliseconds{20});
		     throw std::runtime_error{"first"};
	     }});
	scheduler.Register(
	    {"second",
	     TickPhase::Simulation,
	     Access::Of<>().Writing<Velocity>(),
	     {},
	     [](entt::registry &, double) { throw std::runtime_error{"second"}; }});
	scheduler.Register(
	    {"later", TickPhase::Simulation, {}, {}, [&](entt::registry &, double) { later = true; }});
	Jettison::Jobs::WorkerPool workers{2};
	entt::registry registry;
	CHECK_THROWS_WITH_AS(
	    scheduler.Run(TickPhase::Simulation, registry, 0.0, workers), "first", std::runtime_error);
	CHECK_FALSE(later.load());
}
