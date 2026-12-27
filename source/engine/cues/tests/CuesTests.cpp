#include <jettison/cues/CueQueue.h>
#include <jettison/cues/Tags.h>

#include <jettison/test/LogCapture.h>

#include <doctest/doctest.h>

#include <chrono>
#include <cstdio>
#include <string>
#include <vector>

using namespace Jettison;
using Cues::Cue;
using Cues::CueQueue;

namespace
{
// What a queue answered, in order: each cue's name, under the name listened for.
struct Heard
{
	explicit Heard(CueQueue &listened) : queue{listened}
	{
	}


	void Listen(const std::string &name)
	{
		queue.Listen(
		    name, [this, name](const Cue &cue) { cues.push_back(name + "<" + std::string{cue.name}); });
	}


	std::vector<std::string> Deliver()
	{
		cues.clear();
		queue.Deliver();
		return cues;
	}

	CueQueue &queue;
	std::vector<std::string> cues;
};


bool Holds(const entt::registry &registry, entt::entity entity, std::string_view tag)
{
	return Cues::HasTag(registry.get<Cues::TagsComponent>(entity), Core::StringId{tag});
}
} // namespace


TEST_CASE("Tags: a tag is held with its parents, counted, and let go only where it is held")
{
	entt::registry registry;
	const entt::entity face = registry.create();
	CHECK_FALSE(Cues::ReleaseTag(registry, face, "face"));
	Cues::HoldTag(registry, face, "face.mood.angry");
	for (const std::string_view held : {"face", "face.mood", "face.mood.angry"})
		CHECK(Holds(registry, face, held));
	for (const std::string_view missing :
	     {"face.mood.ang", "face.calm", "mood", "face.mood.angry.very"})
		CHECK_FALSE(Holds(registry, face, missing));

	// Held twice, and a parent through two children.
	Cues::HoldTag(registry, face, "face.mood.angry");
	Cues::HoldTag(registry, face, "face.calm");
	CHECK(Cues::ReleaseTag(registry, face, "face.mood.angry"));
	CHECK(Holds(registry, face, "face.mood.angry"));
	CHECK_FALSE(Cues::ReleaseTag(registry, face, "face.mood"));
	CHECK(Cues::ReleaseTag(registry, face, "face.mood.angry"));
	CHECK_FALSE(Holds(registry, face, "face.mood"));
	CHECK(Holds(registry, face, "face"));
	CHECK(Cues::ReleaseTag(registry, face, "face.calm"));
	CHECK_FALSE(Holds(registry, face, "face"));
	registry.destroy(face);
	CHECK_FALSE(Cues::ReleaseTag(registry, face, "face.calm"));

	CHECK(Cues::IsName("speech"));
	for (const std::string_view bad : {"", ".", ".face", "face.", "face..mood"})
		CHECK_FALSE(Cues::IsName(bad));
}


TEST_CASE("Tags: the world holds its own, and a condition asks an entity's and the world's together")
{
	entt::registry registry;
	const entt::entity walker = registry.create();
	CHECK(Cues::WorldTags(registry) == nullptr);
	Cues::HoldTag(registry, walker, "body.seated");
	Cues::HoldTag(registry, entt::null, "room.hangar");
	const auto &own = registry.get<Cues::TagsComponent>(walker);
	const Cues::TagsComponent *pWorld = Cues::WorldTags(registry);
	REQUIRE(pWorld != nullptr);
	const Core::StringId seated{"body.seated"};
	const Core::StringId room{"room"};
	const Core::StringId rain{"rain"};
	CHECK(Cues::Holds({}, nullptr));
	CHECK(Cues::Holds({.all = {seated, room}}, &own, pWorld));
	CHECK_FALSE(Cues::Holds({.all = {seated, room}}, &own));
	CHECK(Cues::Holds({.any = {rain, room}}, nullptr, pWorld));
	CHECK_FALSE(Cues::Holds({.any = {rain}}, &own, pWorld));
	CHECK_FALSE(Cues::Holds({.none = {room}}, &own, pWorld));
	CHECK(Cues::ReleaseTag(registry, entt::null, "room.hangar"));
	CHECK_FALSE(Cues::ReleaseTag(registry, entt::null, "room.hangar"));
}


TEST_CASE("Cues: what listens for a name hears it and all beneath it, in the order sent")
{
	CueQueue queue;
	Heard heard{queue};
	heard.Listen("foot");
	heard.Listen("foot.left");
	CHECK(heard.Deliver().empty());
	queue.Send({.name = "foot.right"});
	queue.Send({.name = "foot.left"});
	queue.Send({.name = "football"});
	CHECK(
	    heard.Deliver() ==
	    std::vector<std::string>{"foot<foot.right", "foot<foot.left", "foot.left<foot.left"});

	// Once: a cue is not kept.
	CHECK(heard.Deliver().empty());
}


TEST_CASE("Cues: a cue carries its entity, its place and its values, its texts kept for its answers")
{
	CueQueue queue;
	int answered = 0;
	queue.Listen(
	    "event.dock",
	    [&](const Cue &cue)
	    {
		    ++answered;
		    CHECK(cue.name == "event.dock.landed.on.a.berth.of.some.length");
		    CHECK(cue.entity == entt::entity{7});
		    CHECK(cue.place == glm::dvec3{1.0, 2.0, 3.0});
		    REQUIRE(cue.Get<std::string_view>("surface") != nullptr);
		    CHECK(*cue.Get<std::string_view>("surface") == "gravel");
		    CHECK(*cue.Get<double>("speed") == 1.5);
		    CHECK(*cue.Get<entt::entity>("station") == entt::entity{3});
		    CHECK(cue.Get<double>("surface") == nullptr);
		    CHECK(cue.Get<double>("mass") == nullptr);
		    CHECK(cue.count == 3);
	    });
	{
		std::string name = "dock.landed.on.a.berth.of.some.length";
		std::string surface = "gravel";
		Cue cue{.name = name, .entity = entt::entity{7}, .place = glm::dvec3{1.0, 2.0, 3.0}};
		cue.Add("surface", std::string_view{surface});
		cue.Add("speed", 1.5);
		cue.Add("station", entt::entity{3});
		queue.Send(cue, "event.");
		name.assign(name.size(), 'x');
		surface.assign(surface.size(), 'x');
	}
	queue.Deliver();
	CHECK(answered == 1);
}


TEST_CASE("Cues: an answer's cue is answered in the same delivery, after those before it")
{
	CueQueue queue;
	Heard heard{queue};
	queue.Listen("dock.landed", [&](const Cue &) { queue.Send({.name = "dust"}); });
	heard.Listen("dust");
	heard.Listen("dock");
	queue.Send({.name = "dock.landed"});
	queue.Send({.name = "dock.closed"});
	CHECK(
	    heard.Deliver() ==
	    std::vector<std::string>{"dock<dock.landed", "dock<dock.closed", "dust<dust"});
}


TEST_CASE("Cues: answers that never end are stopped each delivery, and logged once")
{
	const Test::LogCapture log{"cues"};
	CueQueue queue;
	std::size_t answered = 0;
	queue.Listen(
	    "echo",
	    [&](const Cue &)
	    {
		    ++answered;
		    queue.Send({.name = "echo"});
		    queue.Send({.name = "echo"});
	    });
	for (int frame = 0; frame < 2; ++frame)
	{
		answered = 0;
		queue.Send({.name = "echo"});
		queue.Deliver();
		CHECK(answered == 1 + Cues::kMaxAnswerCues);
	}
	CHECK(log.Messages().size() == 1);

	// And what comes after is delivered as ever.
	Heard heard{queue};
	heard.Listen("dust");
	queue.Send({.name = "dust"});
	CHECK(heard.Deliver().size() == 1);
}


TEST_CASE("Cues: a tag taken and let go is a cue, by its first hold and its last")
{
	entt::registry registry;
	CueQueue queue;
	Heard heard{queue};
	heard.Listen("tag.held.body");
	heard.Listen("tag.released");
	const entt::entity walker = registry.create();

	// To no queue, to one, and to none again.
	Cues::HoldTag(registry, walker, "body.idle");
	Cues::SendTagsTo(registry, &queue);
	entt::entity on = entt::null;
	queue.Listen("tag", [&](const Cue &cue) { on = cue.entity; });
	Cues::HoldTag(registry, walker, "body.seated");
	Cues::HoldTag(registry, walker, "body.seated");
	Cues::ReleaseTag(registry, walker, "body.seated");
	CHECK(heard.Deliver() == std::vector<std::string>{"tag.held.body<tag.held.body.seated"});
	CHECK(on == walker);
	Cues::ReleaseTag(registry, walker, "body.seated");
	Cues::HoldTag(registry, entt::null, "room.hangar");
	CHECK(heard.Deliver() == std::vector<std::string>{"tag.released<tag.released.body.seated"});
	CHECK(on == entt::entity{entt::null});
	Cues::SendTagsTo(registry, nullptr);
	Cues::ReleaseTag(registry, walker, "body.idle");
	CHECK(heard.Deliver().empty());
}


TEST_CASE("Cues: what is sent with no answer and what is listened for and never sent are told")
{
	CueQueue queue;
	Heard heard{queue};
	heard.Listen("foot");
	heard.Listen("dock.landde");
	heard.Listen("dock.landde");
	for (int step = 0; step < 2; ++step)
	{
		queue.Send({.name = "foot.left"});
		queue.Send({.name = "dock.landed"});
	}
	CHECK(queue.Unanswered().empty());
	queue.Deliver();
	REQUIRE(queue.Unanswered().size() == 1);
	CHECK(queue.Unanswered().at("dock.landed") == 2);
	CHECK(queue.Unsent() == std::vector<std::string_view>{"dock.landde"});
}


// What cues cost a frame, on one thread: a frame of none, and one of ten that nothing answers. Skipped
// by default: a timing needs a release build and an idle machine (docs/build-and-gates.md,
// "Profiling").
//
//   build/clang-release/source/engine/cues/jettison_cues_tests --no-skip -tc='Cues benchmark*'
TEST_CASE("Cues benchmark: a frame with no cue, and with ten" * doctest::skip())
{
	using Clock = std::chrono::steady_clock;
	constexpr int kFrames = 1'000'000;
	constexpr int kCues = 10;
	for (const int cues : {0, kCues})
	{
		CueQueue queue;
		queue.Listen("foot", [](const Cue &) {});
		const auto start = Clock::now();
		for (int frame = 0; frame < kFrames; ++frame)
		{
			for (int cue = 0; cue < cues; ++cue)
				queue.Send({.name = "clamp.closed"});
			queue.Deliver();
		}
		const std::chrono::duration<double, std::nano> took = Clock::now() - start;
		std::printf("%2d cues: %8.1f ns a frame\n", cues, took.count() / kFrames);
		CHECK(queue.Unanswered().size() == (cues > 0 ? 1 : 0));
	}
}
