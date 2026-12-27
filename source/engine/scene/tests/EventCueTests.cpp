#include <jettison/scene/EventCue.h>

#include <jettison/cues/CueQueue.h>
#include <jettison/reflect/Reflect.h>
#include <jettison/scene/Components.h>
#include <jettison/sim/Events.h>

#include <doctest/doctest.h>
#include <glm/vec3.hpp>

#include <cstdint>
#include <string>

using namespace Jettison;

namespace
{
enum class Grade : std::uint8_t
{
	Light,
	Heavy
};

struct Dropped
{
	entt::entity crate{entt::null};
	std::int32_t count{0};
	float speed{0.0f};
	bool wet{false};
	Grade grade{Grade::Light};
	std::string surface;
	glm::vec3 point{0.0f};
};

struct Unregistered
{
};
} // namespace


TEST_CASE("Event cue: an event's cue is named by its type and has its fields as values")
{
	Reflect::RegisterEnum<Grade>("EventCueTests.Grade")
	    .Value<Grade::Light>("light")
	    .Value<Grade::Heavy>("heavy");
	Reflect::RegisterType<Dropped>("EventCueTests.Dropped")
	    .Field<&Dropped::crate>("crate")
	    .Field<&Dropped::count>("count")
	    .Field<&Dropped::speed>("speed")
	    .Field<&Dropped::wet>("wet")
	    .Field<&Dropped::grade>("grade")
	    .Field<&Dropped::surface>("surface")
	    .Field<&Dropped::point>("point");
	Cues::CueQueue cues;
	int answered = 0;
	cues.Listen(
	    "event.EventCueTests",
	    [&](const Cues::Cue &cue)
	    {
		    ++answered;
		    CHECK(cue.name == "event.EventCueTests.Dropped");
		    CHECK(cue.entity == entt::entity{entt::null});
		    CHECK_FALSE(cue.place.has_value());

		    // All but the point, which is no single value.
		    CHECK(cue.count == 6);
		    CHECK(*cue.Get<entt::entity>("crate") == entt::entity{4});
		    CHECK(*cue.Get<double>("count") == -2.0);
		    CHECK(*cue.Get<double>("speed") == 1.5);
		    CHECK(*cue.Get<double>("wet") == 1.0);
		    CHECK(*cue.Get<std::string_view>("grade") == "heavy");
		    CHECK(*cue.Get<std::string_view>("surface") == "a deck plate of steel");
	    });
	{
		const Sim::SimEvent event{
		    1, entt::meta_any{Dropped{
		           entt::entity{4}, -2, 1.5f, true, Grade::Heavy, "a deck plate of steel",
		           glm::vec3{1.0f}}}};
		Scene::SendEvent(cues, event);
	}
	cues.Deliver();
	CHECK(answered == 1);

	// One Reflect does not know has no name to go by.
	Scene::SendEvent(cues, {1, entt::meta_any{Unregistered{}}});
	cues.Deliver();
	CHECK(answered == 1);
	CHECK(cues.Unanswered().empty());
}


TEST_CASE("Event cue: an emitter bursts on the cue it names, from its own entity or one it is beneath")
{
	entt::registry registry;
	const entt::entity lamp = registry.create();
	const entt::entity other = registry.create();
	const auto emitter = [&](entt::entity parent, const char *pCue)
	{
		const entt::entity entity = registry.create();
		registry.emplace<Scene::ParentComponent>(entity, parent);
		registry.emplace<Scene::ParticleEmitterComponent>(entity).burstOn = pCue;
		return entity;
	};
	const entt::entity sparks = emitter(lamp, "tube.strike");
	const entt::entity strays = emitter(lamp, "tube.crackle");
	const entt::entity others = emitter(other, "tube.strike");
	const auto pulses = [&](entt::entity entity)
	{ return registry.get<Scene::ParticleEmitterComponent>(entity).pulses; };

	Cues::Cue cue{.name = "tube.strike", .entity = lamp};
	cue.Add(Scene::kCueAge, 0.01);
	Scene::PulseEmitters(registry, "tube.strike", cue);
	CHECK(pulses(sparks) == 1);
	CHECK(registry.get<Scene::ParticleEmitterComponent>(sparks).pulseAge == 0.01);
	CHECK(pulses(strays) == 0);
	CHECK(pulses(others) == 0);

	// Of no entity, it is every such emitter's.
	Scene::PulseEmitters(registry, "tube.strike", {.name = "tube.strike"});
	CHECK(pulses(sparks) == 2);
	CHECK(pulses(others) == 1);
}
