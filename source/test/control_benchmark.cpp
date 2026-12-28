#include <entt/entt.hpp>

#include <chrono>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#include <jettison/animation/BlendSpace.h>
#include <jettison/animation/Components.h>
#include <jettison/animation/ControlFile.h>
#include <jettison/animation/Playback.h>
#include <jettison/animation/RigLoader.h>
#include <jettison/core/File.h>
#include <jettison/cues/Tags.h>
#include <jettison/geometry/GltfFile.h>
#include <jettison/jobs/WorkerPool.h>

// The control benchmark (docs/character-moves.md, "What it costs"; J155): the CPU time a frame of a
// crowd's control files and poses takes, the ground sample's person choosing its moves by its machine,
// or by rules over tags that say the same, as a game's own code would hold them. It reads the sample's
// cooked content:
//
//   control_benchmark <content> rules|machine [people]

namespace
{
using namespace Jettison;
using Clock = std::chrono::steady_clock;

constexpr std::size_t kDefaultPeople = 1000;
constexpr int kFrames = 300;
constexpr float kFrameTime = 1.0f / 60.0f;

// People a worker takes at a time, as the scene's update hands rigs out (kRigsAChunk).
constexpr std::size_t kPeopleAChunk = 1;

constexpr std::string_view kRules = R"(version: 1
layers: [{name: body}]
rules:
  - {all: [body.seated], layer: body, clip: Sit, fade: 0.4}
  - {all: [body.airborne, body.rising], layer: body, clip: Jump, loop: false, fade: 0.1}
  - {all: [body.airborne], layer: body, clip: Fall, fade: 0.25}
  - {all: [body.landing], layer: body, clip: Land, loop: false, fade: 0.08}
  - {layer: body, blend: animations/walker.blendspace.yaml, fade: 0.25}
)";

// A person's round, in frames: on the ground but for a jump, a fall and a landing, each a third of a
// second, everyone at a different place in it.
constexpr int kRound = 120;
constexpr int kMove = 20;

struct Person
{
	entt::entity entity{entt::null};
	Animation::AnimationControlComponent control;
	Animation::ValuesComponent values;
	Animation::SkeletonComponent skeleton;
};


void Set(entt::registry &scene, entt::entity entity, std::string_view tag, bool held)
{
	const auto *pTags = scene.try_get<Cues::TagsComponent>(entity);
	const bool holds = pTags != nullptr && Cues::HasTag(*pTags, Core::StringId{tag});
	if (held && !holds)
		Cues::HoldTag(scene, entity, tag);
	else if (!held && holds)
		Cues::ReleaseTag(scene, entity, tag);
}


struct Crowd
{
	const Animation::Rig &rig;
	const Animation::ControlFile &file;
	Animation::BlendInputs blends;
	entt::registry scene;
	std::vector<Person> people;


	void Tell(int frame)
	{
		for (std::size_t index = 0; index < people.size(); ++index)
		{
			Person &person = people[index];
			const int at = (frame + static_cast<int>(index)) % kRound;
			Set(scene, person.entity, "body.airborne", at < 2 * kMove);
			Set(scene, person.entity, "body.rising", at < kMove);
			Set(scene, person.entity, "body.landing", at >= 2 * kMove && at < 3 * kMove);
			person.values.values["rise"] = at < kMove ? 2.0f : at < 2 * kMove ? -2.0f : 0.0f;
		}
	}


	void Choose(Person &person) const
	{
		Animation::RunControl(
		    file, 1, scene.try_get<Cues::TagsComponent>(person.entity), person.control, kFrameTime,
		    nullptr, {&person.values, blends.velocity});
	}


	void Pose(Person &person) const
	{
		Animation::PoseRig(
		    rig, nullptr, &person.control, nullptr, nullptr, kFrameTime, person.skeleton, &blends);
	}
};


double Milliseconds(Clock::duration time)
{
	return std::chrono::duration<double, std::milli>(time).count() / kFrames;
}
} // namespace


int main(int argc, char **argv)
{
	try
	{
		const std::string_view way = argc >= 3 ? argv[2] : "";
		if (argc > 4 || (way != "rules" && way != "machine"))
			throw std::invalid_argument{"usage: control_benchmark <content> rules|machine [people]"};
		const std::filesystem::path content{argv[1]};
		const std::size_t people = argc == 4 ? std::stoul(argv[3]) : kDefaultPeople;
		const Animation::Rig rig = Animation::ReadGltfRig(*Geometry::GltfFile::Parse(
		    Core::ReadFile(content / "models" / "person.glb"), "person.glb"));
		const Animation::BlendSpace blend = Animation::ReadBlendSpace(
		    Core::ReadTextFile(content / "animations" / "walker.blendspace.yaml"), "walker");
		const Animation::ControlFile file = Animation::ReadControlFile(
		    way == "rules" ? std::string{kRules}
		                   : Core::ReadTextFile(content / "animations" / "walker.control.yaml"),
		    way);
		Crowd crowd{
		    rig, file, {[&blend](std::string_view) { return &blend; }, {0.0f, 0.0f, 0.4f}}, {}, {}};
		crowd.people.resize(people);
		for (Person &person : crowd.people)
			person.entity = crowd.scene.create();

		Clock::duration choosing{};
		Clock::duration posing{};
		for (int frame = 0; frame < kFrames; ++frame)
		{
			crowd.Tell(frame);
			const auto start = Clock::now();
			for (Person &person : crowd.people)
				crowd.Choose(person);
			const auto chosen = Clock::now();
			for (Person &person : crowd.people)
				crowd.Pose(person);
			choosing += chosen - start;
			posing += Clock::now() - chosen;
		}
		Jobs::WorkerPool pool;
		Clock::duration shared{};
		for (int frame = 0; frame < kFrames; ++frame)
		{
			crowd.Tell(frame);
			const auto start = Clock::now();
			pool.ParallelFor(
			    people, kPeopleAChunk,
			    [&](std::size_t begin, std::size_t end)
			    {
				    for (std::size_t index = begin; index < end; ++index)
				    {
					    crowd.Choose(crowd.people[index]);
					    crowd.Pose(crowd.people[index]);
				    }
			    });
			shared += Clock::now() - start;
		}
		std::printf(
		    "%zu people by %s, ms a frame: choosing %.3f, posing %.3f, both on the caller and %zu "
		    "workers "
		    "%.3f\n",
		    people, argv[2], Milliseconds(choosing), Milliseconds(posing), pool.Threads(),
		    Milliseconds(shared));
		return EXIT_SUCCESS;
	}
	catch (const std::exception &error)
	{
		std::fprintf(stderr, "control_benchmark: %s\n", error.what());
		return EXIT_FAILURE;
	}
}
