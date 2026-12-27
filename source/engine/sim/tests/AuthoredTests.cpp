#include <jettison/sim/Authored.h>

#include <doctest/doctest.h>

#include <any>
#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#include <jettison/reflect/Reflect.h>
#include <jettison/serialise/Archive.h>
#include <jettison/serialise/Binary.h>
#include <jettison/sim/Predictor.h>
#include <jettison/sim/SimWorld.h>
#include <jettison/sim/Snapshot.h>
#include <jettison/test/LogCapture.h>

using namespace Jettison;
using Content = std::vector<Sim::AuthoredThing>;

namespace
{
constexpr std::string_view kYard = "yard";


struct Place
{
	std::int64_t x{0};
};
struct Paint
{
	std::string colour;
};

// Names another entity, as a rope its post.
struct Tied
{
	entt::entity to{entt::null};
};
struct Unsaved
{
	int value{0};
};


struct World
{
	Sim::SimWorld world{1.0, 5};
	Sim::AuthoredThings *things{nullptr};


	World()
	{
		static const bool registered = []
		{
			using Reflect::Attribute;
			Sim::RegisterTypes();
			Reflect::RegisterType<Place>("AuthoredTests.Place").Field<&Place::x>("x", Attribute::Saved);
			Reflect::RegisterType<Paint>("AuthoredTests.Paint")
			    .Field<&Paint::colour>("colour", Attribute::Saved);
			Reflect::RegisterType<Tied>("AuthoredTests.Tied").Field<&Tied::to>("to", Attribute::Saved);
			return true;
		}();
		(void)registered;
		world.RegisterComponent<Place>();
		world.RegisterComponent<Paint>();
		world.RegisterComponent<Tied>();
		things = &Sim::AuthoredThings::Attach(world);
	}


	explicit World(const std::vector<std::byte> &save) : World()
	{
		world.Load(save);
	}


	entt::entity Find(std::string_view name) const
	{
		return things->Find(kYard, name);
	}


	std::int64_t At(std::string_view name) const
	{
		return world.Registry().get<Place>(Find(name)).x;
	}
};


Sim::AuthoredThing Thing(std::string name, bool still, std::int64_t x)
{
	return {
	    std::move(name), still,
	    [x](entt::registry &registry, entt::entity entity) { registry.emplace<Place>(entity, x); }};
}


Content Yard()
{
	return {
	    Thing("wall", true, 10), Thing("step", true, 20), Thing("crate", false, 30),
	    Thing("barrel", false, 40)};
}
} // namespace


TEST_CASE("Authored: a world's things are made from content, and found by name, a load's too")
{
	World yard;
	yard.things->Reconcile(kYard, Yard());
	CHECK(yard.At("wall") == 10);
	CHECK(yard.At("barrel") == 40);
	CHECK(yard.Find("door") == entt::null);
	CHECK(yard.things->Find("harbour", "wall") == entt::null);

	// Two pieces may each have a wall.
	yard.things->Reconcile("harbour", Content{Thing("wall", true, 90)});
	CHECK(yard.things->Find("harbour", "wall") != yard.Find("wall"));

	const std::vector<std::byte> save = yard.world.Save();
	const World loaded{save};
	CHECK(loaded.Find("crate") == yard.Find("crate"));
	CHECK(loaded.world.Save() == save);

	Content twice = Yard();
	twice.push_back(Thing("step", false, 1));
	CHECK_THROWS_WITH_AS(
	    yard.things->Reconcile(kYard, twice), doctest::Contains("'yard' has two things named 'step'"),
	    std::invalid_argument);
	CHECK(yard.world.Save() == save);
}


TEST_CASE("Authored: the same content changes no byte of a world it made, loaded or not")
{
	World yard;
	yard.things->Reconcile(kYard, Yard());
	yard.world.Registry().get<Place>(yard.Find("crate")).x = 31;
	yard.world.Registry().destroy(yard.Find("barrel"));
	const std::vector<std::byte> save = yard.world.Save();
	yard.things->Reconcile(kYard, Yard());
	CHECK(yard.world.Save() == save);
	World loaded{save};
	loaded.things->Reconcile(kYard, Yard());
	CHECK(loaded.world.Save() == save);
}


TEST_CASE("Authored: a save from before the content changed takes what is still and keeps the rest")
{
	World before;
	Content old = Yard();
	old.push_back(Thing("cart", false, 50));
	before.things->Reconcile(kYard, old);
	entt::registry &played = before.world.Registry();
	const entt::entity wall = before.Find("wall");
	const entt::entity cart = before.Find("cart");
	played.get<Place>(before.Find("crate")).x = 35;
	played.emplace<Paint>(before.Find("crate"), "red");
	played.emplace<Paint>(wall, "red");
	played.destroy(before.Find("barrel"));

	// One the content does not have, tied to two that it has dropped since and one that it has not.
	const entt::entity rope = played.create();
	played.emplace<Tied>(rope, before.Find("step"));
	const entt::entity chain = played.create();
	played.emplace<Tied>(chain, wall);
	const std::vector<std::byte> save = before.world.Save();

	// The wall moved, the step and the cart gone, a gate new, and the crate elsewhere for a new game.
	const Content now{
	    Thing("gate", true, 60), Thing("wall", true, 11), Thing("crate", false, 99),
	    Thing("barrel", false, 40)};
	std::vector<std::uint64_t> hashes;
	for (int load = 0; load < 2; ++load)
	{
		World after{save};
		const Test::LogCapture log{"authored"};
		after.things->Reconcile(kYard, now);
		const entt::registry &registry = after.world.Registry();
		CHECK(after.Find("wall") == wall);
		CHECK(after.At("wall") == 11);
		CHECK_FALSE(registry.all_of<Paint>(wall));
		CHECK(after.At("gate") == 60);
		CHECK(after.At("crate") == 35);
		CHECK(registry.get<Paint>(after.Find("crate")).colour == "red");
		CHECK(after.Find("barrel") == entt::null);
		CHECK(after.things->Destroyed(kYard) == std::vector<std::string>{"barrel"});
		CHECK(after.Find("step") == entt::null);
		CHECK_FALSE(registry.valid(cart));
		CHECK(log.Messages().size() == 2);
		CHECK(log.Contains("'cart' is gone from the content 'yard'"));

		// What was tied to the step is tied to nothing, though the gate has the place it left.
		const entt::entity to = registry.get<Tied>(rope).to;
		CHECK_FALSE(registry.valid(to));
		CHECK(to != after.Find("gate"));
		CHECK(registry.get<Tied>(chain).to == after.Find("wall"));
		const World again{after.world.Save()};
		CHECK(again.world.StateHash() == after.world.StateHash());
		hashes.push_back(after.world.StateHash());
	}
	CHECK(hashes[0] == hashes[1]);

	// A game that would keep the cart says so, and it is still the cart.
	World kept{save};
	kept.things->Reconcile(
	    kYard, now, [](std::string_view name, entt::entity /*entity*/) { return name == "cart"; });
	CHECK(kept.Find("cart") == cart);
	CHECK(kept.At("cart") == 50);
	CHECK(kept.Find("step") == entt::null);
}


TEST_CASE("Authored: what play destroyed stays gone, and what the content dropped may return")
{
	World yard;
	yard.things->Reconcile(kYard, Yard());
	yard.world.Registry().destroy(yard.Find("wall"));
	yard.world.Registry().remove<Sim::Authored>(yard.Find("crate"));
	const std::vector<std::string> gone{"crate", "wall"};

	// Another entity in the wall's place is not the wall.
	(void)yard.world.Registry().create();
	CHECK(yard.things->Destroyed(kYard) == gone);
	for (int round = 0; round < 2; ++round)
	{
		World loaded{yard.world.Save()};
		loaded.things->Reconcile(kYard, Yard());
		CHECK(loaded.Find("wall") == entt::null);
		CHECK(loaded.things->Destroyed(kYard) == gone);
	}

	// A mod off for one load and on for the next: what it made comes back, and what was destroyed does
	// not.
	World without{yard.world.Save()};
	without.things->Reconcile(kYard, Content{});
	CHECK(without.Find("barrel") == entt::null);
	CHECK(without.things->Destroyed(kYard) == gone);
	World with{without.world.Save()};
	with.things->Reconcile(kYard, Yard());
	CHECK(with.At("barrel") == 40);
	CHECK(with.At("step") == 20);
	CHECK(with.things->Destroyed(kYard) == gone);
}


TEST_CASE("Authored: a thing may name one before it, and is one entity of what a save holds")
{
	World yard;
	Content tied = Yard();
	tied.push_back(
	    {"rope", true, [&yard](entt::registry &registry, entt::entity entity)
	     { registry.emplace<Tied>(entity, yard.Find("wall")); }});
	yard.things->Reconcile(kYard, tied);
	CHECK(yard.world.Registry().get<Tied>(yard.Find("rope")).to == yard.Find("wall"));

	CHECK_THROWS_WITH_AS(
	    yard.things->Reconcile(
	        "pair",
	        Content{
	            {"pair", true,
	             [](entt::registry &registry, entt::entity /*entity*/) { (void)registry.create(); }}}),
	    doctest::Contains("makes more than its entity"), std::logic_error);
	CHECK_THROWS_WITH_AS(
	    yard.things->Reconcile(
	        "lost",
	        Content{
	            {"lost", true, [](entt::registry &registry, entt::entity entity)
	             { registry.emplace<Unsaved>(entity); }}}),
	    doctest::Contains("which the world does not save"), std::logic_error);
}


// A client that predicts goes back to its own saves, which bring back what was destroyed since and
// nothing that the content alone would have.
TEST_CASE("Authored: a prediction taken back is the world it was, and is not mended")
{
	World client;
	World unbroken;
	for (World *each : {&client, &unbroken})
	{
		each->things->Reconcile(kYard, Yard());
		each->world.Registry().destroy(each->Find("wall"));
	}
	Sim::Predictor predictor{client.world};
	for (int step = 0; step < 3; ++step)
		predictor.Step();
	client.world.Registry().destroy(client.Find("step"));
	CHECK(predictor.Correct(1, [](Sim::SimWorld &) {}) == 2);
	for (int step = 0; step < 3; ++step)
		unbroken.world.Step();
	CHECK(client.At("step") == 20);
	CHECK(client.things->Destroyed(kYard) == std::vector<std::string>{"wall"});
	CHECK(client.world.StateHash() == unbroken.world.StateHash());
}


namespace
{
// The names destroyed, as a save could be edited to have them.
class Written final : public Sim::WorldService
{
  public:
	explicit Written(std::map<std::string, std::vector<std::string>> gone) : m_gone{std::move(gone)}
	{
	}


	void Save(Serialise::BinaryWriter &writer) const override
	{
		writer.Write(m_gone);
	}


	std::any Prepare(
	    Serialise::BinaryReader & /*reader*/, const entt::registry & /*loaded*/,
	    std::span<const entt::meta_any> /*queued*/, double /*simSeconds*/) const override
	{
		return {};
	}


	void Commit(std::any & /*prepared*/) noexcept override
	{
	}

  private:
	std::map<std::string, std::vector<std::string>> m_gone;
};


std::vector<std::byte> Edited(int walls, std::vector<std::string> destroyed)
{
	Sim::SimWorld world{1.0, 5};
	world.RegisterComponent<Sim::Authored>();
	world.AddService(
	    std::string{Sim::AuthoredThings::kServiceName},
	    std::make_unique<Written>(
	        std::map<std::string, std::vector<std::string>>{{"yard", std::move(destroyed)}}));
	for (int wall = 0; wall < walls; ++wall)
		world.Registry().emplace<Sim::Authored>(world.Registry().create(), "yard", "wall");
	return world.Save();
}
} // namespace


TEST_CASE("Authored: a save with a name twice is refused by it, and the world is as it was")
{
	World yard;
	yard.things->Reconcile(kYard, Yard());
	const std::vector<std::byte> save = yard.world.Save();
	CHECK_THROWS_WITH_AS(
	    yard.world.Load(Edited(2, {})),
	    doctest::Contains("two things named 'wall' of the content 'yard'"), Serialise::FormatError);
	CHECK_THROWS_WITH_AS(
	    yard.world.Load(Edited(1, {"wall"})),
	    doctest::Contains("'wall' of the content 'yard' destroyed"), Serialise::FormatError);
	CHECK_THROWS_WITH_AS(
	    yard.world.Load(Edited(0, {"step", "step"})),
	    doctest::Contains("'step' of the content 'yard' destroyed"), Serialise::FormatError);
	CHECK(yard.world.Save() == save);
	yard.world.Load(Edited(1, {"step"}));
	CHECK(yard.Find("wall") != entt::null);
	CHECK(yard.things->Destroyed(kYard) == std::vector<std::string>{"step"});
}
