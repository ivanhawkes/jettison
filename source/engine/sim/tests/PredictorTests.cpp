#include <jettison/sim/Predictor.h>

#include <doctest/doctest.h>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <stdexcept>
#include <vector>

#include <jettison/reflect/Reflect.h>
#include <jettison/sim/Events.h>
#include <jettison/sim/SimWorld.h>

using namespace Jettison;

namespace
{
// One mover: a step moves it by its speed and a roll of the world's generator, so a replay has to
// rewind the generator too, and each mark is written into its trail, so a mark replayed out of order
// leaves another trail.
struct Mover
{
	std::int64_t position{0};
	std::int64_t speed{0};
	std::int64_t trail{0};
};
struct Throttle
{
	std::int64_t speed{0};
};
struct Mark
{
	std::int64_t digit{0};
};
struct Late
{
};
struct Bumped
{
	std::int64_t by{0};
};

constexpr double kStep = 1.0 / 60.0;


struct World
{
	Sim::SimWorld world{kStep, 3};
	entt::entity mover{entt::null};

	World()
	{
		static const bool registered = []
		{
			using Reflect::Attribute;
			Reflect::RegisterType<Mover>("PredictorTests.Mover")
			    .Field<&Mover::position>("position", Attribute::Saved)
			    .Field<&Mover::speed>("speed", Attribute::Saved)
			    .Field<&Mover::trail>("trail", Attribute::Saved);
			Reflect::RegisterType<Throttle>("PredictorTests.Throttle")
			    .Field<&Throttle::speed>("speed", Attribute::Saved);
			Reflect::RegisterType<Mark>("PredictorTests.Mark")
			    .Field<&Mark::digit>("digit", Attribute::Saved);
			Reflect::RegisterType<Late>("PredictorTests.Late");
			return true;
		}();
		(void)registered;
		world.RegisterComponent<Mover>();
		world.RegisterCommand<Throttle>(
		    [](Sim::SimWorld &target, const Throttle &command)
		    {
			    for (auto [entity, moving] : target.Registry().view<Mover>().each())
				    moving.speed = command.speed;
		    });
		world.RegisterCommand<Mark>(
		    [](Sim::SimWorld &target, const Mark &command)
		    {
			    for (auto [entity, moving] : target.Registry().view<Mover>().each())
				    moving.trail = moving.trail * 10 + command.digit;
		    });
		world.RegisterSystem(
		    {"move",
		     Ecs::TickPhase::Simulation,
		     {},
		     {},
		     [this](entt::registry &registry, double)
		     {
			     for (auto [entity, moving] : registry.view<Mover>().each())
				     moving.position += moving.speed + world.Random().Range(0, 1);
		     }});
		mover = world.Registry().create();
		world.Registry().emplace<Mover>(mover);
	}

	// The commands the player sends at a step: a throttle every fifth, and two marks every seventh, in
	// an order that matters.
	void Send(std::uint64_t step)
	{
		if (step % 5 == 0)
			world.Commands().Push(Throttle{static_cast<std::int64_t>(step % 3)});
		if (step % 7 == 0)
		{
			world.Commands().Push(Mark{1});
			world.Commands().Push(Mark{2});
		}
	}

	const Mover &Moving() const
	{
		return world.Registry().get<Mover>(mover);
	}
};

// The server's state as the client is sent it: where the mover is, which a push of the server's, that
// the client did not predict, put 100 further on.
void ServerTruth(Sim::SimWorld &world)
{
	for (auto [entity, mover] : world.Registry().view<Mover>().each())
		mover.position += 100;
}
} // namespace


TEST_CASE(
    "Predictor: a correction at any depth of the window gives the world that had the truth all along")
{
	constexpr std::uint64_t kPresent = 40;
	for (const std::uint64_t depth : {1u, 2u, 7u, 12u, 24u})
	{
		CAPTURE(depth);
		const std::uint64_t truthStep = kPresent - depth;

		// The server's world, as the client's would be had it had the truth from the start.
		World server;
		while (server.world.Clock().Step() < kPresent)
		{
			if (server.world.Clock().Step() == truthStep)
				ServerTruth(server.world);
			server.Send(server.world.Clock().Step());
			server.world.Step();
		}

		World client;
		Sim::Predictor predictor{client.world};
		while (client.world.Clock().Step() < kPresent)
		{
			client.Send(client.world.Clock().Step());
			predictor.Step();
		}
		CHECK(client.world.StateHash() != server.world.StateHash());
		CHECK(predictor.Correct(truthStep, ServerTruth) == depth);
		CHECK(client.world.Clock().Step() == kPresent);
		CHECK(client.Moving().trail == server.Moving().trail);
		CHECK(client.world.StateHash() == server.world.StateHash());

		// The steps run again were kept again, the truth in them: the same correction twice is the
		// server's world twice over.
		CHECK(predictor.Correct(truthStep, [](Sim::SimWorld &) {}) == depth);
		CHECK(client.world.StateHash() == server.world.StateHash());
	}
}


TEST_CASE("Predictor: a server's state older than the window, or not yet stepped to, is snapped to")
{
	World client;
	Sim::Predictor predictor{client.world};
	for (int step = 0; step < 40; ++step)
	{
		client.Send(client.world.Clock().Step());
		predictor.Step();
	}
	const std::int64_t position = client.Moving().position;

	// The oldest step kept is the window's back from the present, and one older is written now.
	CHECK(predictor.Correct(40 - Sim::Predictor::kWindow - 1, ServerTruth) == 0);
	CHECK(client.world.Clock().Step() == 40);
	CHECK(client.Moving().position == position + 100);
	CHECK(predictor.Correct(40, ServerTruth) == 0);
	CHECK(predictor.Correct(41, ServerTruth) == 0);
	CHECK(client.Moving().position == position + 300);

	// A world with nothing kept snaps too.
	World fresh;
	Sim::Predictor unstepped{fresh.world};
	CHECK(unstepped.Correct(0, ServerTruth) == 0);
	CHECK(fresh.Moving().position == 100);
}


TEST_CASE("Predictor: a world started at a step steps on from it, as a client joining part-way does")
{
	World client;
	client.world.StartAt(600);
	CHECK(client.world.Clock().Step() == 600);
	CHECK(client.world.Clock().Now() == 600 * kStep);
	Sim::Predictor predictor{client.world};
	predictor.Step();
	predictor.Step();
	CHECK(client.world.Clock().Step() == 602);
	CHECK(predictor.Correct(600, ServerTruth) == 2);
	CHECK(client.world.Clock().Step() == 602);
}


TEST_CASE("Predictor: commands waiting for the next step wait across a correction")
{
	World unmoved;
	World client;
	Sim::Predictor predictor{client.world};
	for (int step = 0; step < 3; ++step)
	{
		unmoved.Send(unmoved.world.Clock().Step());
		unmoved.world.Step();
		client.Send(client.world.Clock().Step());
		predictor.Step();
	}
	for (World *pWorld : {&unmoved, &client})
	{
		pWorld->world.Commands().Push(Mark{3});
		pWorld->world.Commands().Push(Mark{4});
	}
	CHECK(predictor.Correct(0, [](Sim::SimWorld &) {}) == 3);
	CHECK(predictor.Correct(2, [](Sim::SimWorld &) {}) == 1);
	CHECK(client.world.StateHash() == unmoved.world.StateHash());
	unmoved.world.Step();
	predictor.Step();
	CHECK(client.Moving().trail == 1234);
	CHECK(client.world.StateHash() == unmoved.world.StateHash());
}


TEST_CASE("Predictor: a step the world refuses is not kept, and the oldest kept stays")
{
	World client;
	Sim::Predictor predictor{client.world};
	for (std::size_t step = 0; step < Sim::Predictor::kWindow; ++step)
		predictor.Step();
	client.world.Commands().Push(Late{});
	CHECK_THROWS_AS(predictor.Step(), std::logic_error);
	CHECK(client.world.Clock().Step() == Sim::Predictor::kWindow);
	CHECK(predictor.Correct(0, [](Sim::SimWorld &) {}) == Sim::Predictor::kWindow);

	client.world.RegisterCommand<Late>([](Sim::SimWorld &, const Late &) {});
	predictor.Step();
	const std::uint64_t present = client.world.Clock().Step();
	CHECK(present == Sim::Predictor::kWindow + 1);
	CHECK(predictor.Correct(present - 1, [](Sim::SimWorld &) {}) == 1);
	CHECK(client.world.Clock().Step() == present);
}


TEST_CASE("Predictor: a snap drops the events not yet taken, and keeps those the server's state raises")
{
	World client;
	Sim::Predictor predictor{client.world};
	const std::uint64_t present = Sim::Predictor::kWindow + 2;
	while (client.world.Clock().Step() < present)
		predictor.Step();
	for (const std::uint64_t step : {std::uint64_t{0}, present})
	{
		CAPTURE(step);
		client.world.Events().Emit(Bumped{1});
		CHECK(
		    predictor.Correct(step, [](Sim::SimWorld &world) { world.Events().Emit(Bumped{2}); }) == 0);
		const std::vector<Sim::SimEvent> taken = client.world.Events().Take();
		const std::vector<Bumped> bumps = Sim::EventsOf<Bumped>(taken);
		REQUIRE(bumps.size() == 1);
		CHECK(bumps[0].by == 2);
	}
}
