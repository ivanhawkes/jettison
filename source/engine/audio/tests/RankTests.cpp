#include <jettison/audio/AudioSystem.h>
#include <jettison/audio/DrivenSounds.h>
#include <jettison/audio/EventSounds.h>
#include <jettison/audio/SoundRanks.h>
#include <jettison/audio/SoundSources.h>

#include <jettison/core/Bytes.h>
#include <jettison/cues/CueQueue.h>
#include <jettison/cues/Tags.h>
#include <jettison/scene/Components.h>
#include <jettison/sim/DefinitionRegistry.h>
#include <jettison/test/Checks.h>
#include <jettison/test/Scratch.h>
#include <jettison/vfs/FileSystem.h>

#include <doctest/doctest.h>
#include <miniaudio.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <functional>
#include <limits>
#include <map>
#include <numbers>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

using namespace Jettison;
using Audio::AudioSystem;
using Audio::Bus;
using Audio::RankedSound;
using Audio::SourceHandle;

namespace
{
// A frame of a game's at 60 a second, and how many a second has.
constexpr std::size_t kFrame = 800;
constexpr int kFrames = 60;

// Full volume out to a kilometre, so a sound's level is not its distance's.
constexpr Audio::Falloff kNear{.minDistance = 1000.0f, .maxDistance = 1.0e6f};

const glm::dquat kLevel{1.0, 0.0, 0.0, 0.0};

// Sets as a game may have them, and the suite's own: the test content has none, since its hall sounds
// more than four at once. The tight one is for a fight where what is heard decides who lives; the
// battle's is for a large one, which it leaves within a decibel of as loud.
constexpr std::string_view kTight = R"(version: 1
buses: [effects]
ranks:
  - {places: 4}
  - {places: 8, decibels: 4}
  - {places: 20, decibels: 10}
keepDecibels: 3
easeSeconds: 0.3
)";

constexpr std::string_view kBattle = R"(version: 1
buses: [effects]
ranks:
  - {places: 16}
  - {places: 48, decibels: 5}
keepDecibels: 3
easeSeconds: 0.6
)";


std::string LittleEndian(std::uint32_t value, std::size_t bytes)
{
	std::vector<std::byte> out;
	Core::AppendLittleEndian(out, value, bytes);
	return std::string{Core::AsText(out)};
}


// A mono WAV of a tone at the mixer's rate, for that long, which starts at its peak.
std::string Tone(double hertz, double amplitude, double seconds = 1.0)
{
	const auto frames = static_cast<std::uint32_t>(std::lround(seconds * Audio::kMixRate));
	std::string wav = "RIFF" + LittleEndian(36 + frames * 2, 4) + "WAVEfmt " + LittleEndian(16, 4) +
	                  LittleEndian(1, 2) + LittleEndian(1, 2) + LittleEndian(Audio::kMixRate, 4) +
	                  LittleEndian(Audio::kMixRate * 2, 4) + LittleEndian(2, 2) + LittleEndian(16, 2) +
	                  "data" + LittleEndian(frames * 2, 4);
	for (std::uint32_t frame = 0; frame < frames; ++frame)
		wav += LittleEndian(
		    static_cast<std::uint16_t>(static_cast<std::int16_t>(std::lround(
		        amplitude * 32767.0 *
		        std::cos(2.0 * std::numbers::pi * hertz * frame / Audio::kMixRate)))),
		    2);
	return wav;
}


class Files : public Test::Scratch
{
  public:
	explicit Files(std::string_view name = "rank-tests") : Test::Scratch{name}
	{
		m_files.AddMount({"scratch", Directory(), false});
	}


	const Vfs::FileSystem &Get() const
	{
		return m_files;
	}

  private:
	Vfs::FileSystem m_files;
};


Audio::SoundRankSets Loaded(const Vfs::FileSystem &files)
{
	Audio::RegisterSoundRanks();
	Sim::DefinitionRegistry definitions(files);
	definitions.Load<Audio::SoundRanks>(
	    Audio::kSoundRanksDirectory, Serialise::FormatVersion{Audio::kSoundRanksVersion});
	return Audio::SoundRankSetsOf(definitions);
}


Audio::SoundRankSets GameSets()
{
	const Files files{"rank-rules"};
	files.Put("defs/sound-ranks/tight.yaml", kTight);
	files.Put("defs/sound-ranks/battle.yaml", kBattle);
	return Loaded(files.Get());
}


Audio::SoundRanks GameRanks()
{
	return GameSets().at("tight");
}


// A system with those ranks in force from its start, or with none for ranks of none.
class RankedSystem : public AudioSystem
{
  public:
	RankedSystem(
	    const Vfs::FileSystem &files, const Audio::SoundRanks &ranks,
	    Audio::Output output = Audio::Output::None)
	    : AudioSystem{files, {.output = output, .soundRanks = {{"ranks", ranks}}}}
	{
		SetLevelRanks(ranks.ranks.empty() ? Audio::kNoRanks : "ranks");
	}
};


// The left channel over that many frames, each run by the call given before the update and then mixed.
std::vector<float> Hear(
    AudioSystem &audio, int frames, const std::function<void(int)> &before = {},
    const std::function<void(int)> &after = {})
{
	std::vector<float> left;
	std::vector<float> buffer(2 * kFrame);
	for (int frame = 0; frame < frames; ++frame)
	{
		if (before)
			before(frame);
		audio.Update();
		if (after)
			after(frame);
		REQUIRE(audio.Mix(buffer) == kFrame);
		for (std::size_t at = 0; at < buffer.size(); at += 2)
			left.push_back(buffer[at]);
	}
	return left;
}


// How strongly a frequency sounds, as the amplitude of a sine.
double Level(std::span<const float> samples, double hertz)
{
	double real = 0.0;
	double imaginary = 0.0;
	for (std::size_t index = 0; index < samples.size(); ++index)
	{
		const double phase =
		    2.0 * std::numbers::pi * hertz * static_cast<double>(index) / Audio::kMixRate;
		real += static_cast<double>(samples[index]) * std::cos(phase);
		imaginary += static_cast<double>(samples[index]) * std::sin(phase);
	}
	return 2.0 * std::hypot(real, imaginary) / static_cast<double>(samples.size());
}


float Steepest(std::span<const float> samples)
{
	float most = 0.0f;
	for (std::size_t index = 1; index < samples.size(); ++index)
		most = std::max(most, std::abs(samples[index] - samples[index - 1]));
	return most;
}


double Lowered(double decibels)
{
	return std::pow(10.0, -decibels / 20.0);
}


std::optional<RankedSound> Find(const AudioSystem &audio, SourceHandle source)
{
	for (const RankedSound &sound : audio.Ranked())
		if (sound.source == source)
			return sound;
	return std::nullopt;
}


std::optional<std::size_t> RankOf(const AudioSystem &audio, SourceHandle source)
{
	const std::optional<RankedSound> found = Find(audio, source);
	return found ? found->rank : std::nullopt;
}


std::size_t Mixed(const AudioSystem &audio)
{
	return audio.Playing() - audio.Counters().resting;
}


bool Rises(const std::optional<std::size_t> &from, const std::optional<std::size_t> &to)
{
	return to && (!from || *to < *from);
}


// Whether a sound that rises at a frame did within the second before it, which it then has.
bool RoseLately(std::optional<int> &rose, int frame)
{
	const std::optional<int> before = std::exchange(rose, frame);
	return before && *before > frame - kFrames;
}


// Two hundred sounds all loud enough to be heard, going about the listener at their own paces: most
// loops, some played again and again. The first is the faintest.
struct Fight
{
	static constexpr int kSounds = 200;
	static constexpr int kLoops = 160;


	explicit Fight(
	    const Files &files, Audio::SoundRankSets sets = {}, std::string_view level = Audio::kNoRanks)
	    : audio{files.Get(), {.output = Audio::Output::None, .soundRanks = std::move(sets)}}
	{
		audio.SetLevelRanks(level);
		audio.SetListener(glm::dvec3{0.0}, kLevel);
	}


	static void PutFiles(const Files &files)
	{
		for (int file = 0; file < kFiles; ++file)
			files.Put(
			    std::to_string(file) + ".wav",
			    Tone(200.0 + 40.0 * file, 0.2 + 0.1 * file, file == kFiles - 1 ? 0.7 : 1.0));
	}


	void Move(int frame)
	{
		const double time = static_cast<double>(frame) / kFrames;
		for (int index = 0; index < kSounds; ++index)
		{
			const auto slot = static_cast<std::size_t>(index);
			const double pace = 0.5 + 0.37 * (index % 13);
			const double metres = index == 0 ? 60.0 : 15.0 + 10.0 * std::sin(pace * time + index);
			const glm::dvec3 at{metres * std::cos(index), 0.0, metres * std::sin(index)};
			const bool loops = index < kLoops;
			if (frame == 0 ? loops
			               : !loops && !audio.IsPlaying(sources[slot]) && frame % 7 == index % 7)
			{
				sources[slot] = audio.Play(
				    std::to_string(loops ? index % (kFiles - 1) : kFiles - 1) + ".wav", Bus::Effects,
				    at, loops, {2.0f, 500.0f, 1.0f});
				if (index == 0)
					audio.SetMatters(sources[slot], 80.0f);
			}
			audio.SetPosition(sources[slot], at);
		}
	}

	static constexpr int kFiles = 5;
	AudioSystem audio;
	std::vector<SourceHandle> sources = std::vector<SourceHandle>(kSounds);
};
} // namespace


TEST_CASE(
    "Ranks: of 200 sounds no more have places than there are, the first always one, and none flits")
{
	constexpr int kSeconds = 10;
	const Files files;
	Fight::PutFiles(files);
	const Audio::SoundRanks ranks = GameRanks();
	std::size_t places = 0;
	for (const Audio::SoundRank &rank : ranks.ranks)
		places += rank.places;

	// With no ranks they are all mixed: every one can be heard, but for the last of a tone that ends.
	Fight all(files);
	std::size_t most = 0;
	Hear(
	    all.audio, 2 * kFrames, [&](int frame) { all.Move(frame); },
	    [&](int) { most = std::max(most, Mixed(all.audio)); });
	CHECK(most == Fight::kSounds);
	CHECK(all.audio.Counters().resting == 0);
	CHECK(all.audio.Ranked().empty());

	struct History
	{
		std::optional<std::size_t> rank;
		std::optional<int> rose;
		int going{0};
	};
	Fight fight(files, GameSets(), "tight");
	std::map<std::pair<std::uint32_t, std::uint32_t>, History> histories;
	std::size_t changes = 0;
	std::size_t mostGoing = 0;
	const std::vector<float> heard = Hear(
	    fight.audio, kSeconds * kFrames, [&](int frame) { fight.Move(frame); },
	    [&](int frame)
	    {
		    std::vector<std::uint32_t> held(ranks.ranks.size());
		    std::size_t going = 0;
		    for (const RankedSound &sound : fight.audio.Ranked())
		    {
			    const auto [found, fresh] =
			        histories.try_emplace({sound.source.index, sound.source.generation});
			    History &history = found->second;
			    if (!fresh && history.rank != sound.rank)
			    {
				    ++changes;
				    if (Rises(history.rank, sound.rank) && RoseLately(history.rose, frame))
					    FAIL("a sound rose twice within a second of frame ", frame);
			    }
			    history.rank = sound.rank;
			    if (sound.rank)
				    ++held[*sound.rank];

			    // One left out is gone within the ease, and a frame at either end of it.
			    history.going = sound.mixed && !sound.rank ? history.going + 1 : 0;
			    going += history.going > 0 ? 1 : 0;
			    if (static_cast<float>(history.going - 2) > ranks.easeSeconds * kFrames)
				    FAIL("a sound left out is mixed for ", history.going, " frames");
		    }
		    std::size_t given = 0;
		    for (std::size_t rank = 0; rank < held.size(); ++rank)
		    {
			    if (held[rank] > ranks.ranks[rank].places)
				    FAIL("rank ", rank, " has ", held[rank], " at frame ", frame);
			    given += held[rank];
		    }
		    if (Mixed(fight.audio) != given + going || going > places)
			    FAIL(Mixed(fight.audio), " mixed: ", given, " in places and ", going, " going");
		    mostGoing = std::max(mostGoing, going);
		    if (RankOf(fight.audio, fight.sources[0]) != 0)
			    FAIL("the first has no place in the first rank at frame ", frame);
	    });
	CHECK(changes > 50);
	CHECK(mostGoing > 0);

	// The same to the bit every run.
	Fight again(files, GameSets(), "tight");
	CHECK(Hear(again.audio, kSeconds * kFrames, [&](int frame) { again.Move(frame); }) == heard);
	CHECK(fight.audio.Problems() == 0);
}


TEST_CASE(
    "Ranks: sounds that all have a place in a rank that lowers nothing are mixed to the same bits")
{
	const Files files;
	files.Put("low.wav", Tone(110.0, 0.2));
	files.Put("shot.wav", Tone(900.0, 0.5, 0.2));
	const auto heard = [&](const Audio::SoundRanks &ranks)
	{
		RankedSystem audio(files.Get(), ranks);
		audio.SetListener(glm::dvec3{0.0}, kLevel);
		const std::array rooms{Audio::HeardRoom{"hall", {.seconds = 1.0f, .amount = 0.5f}, 1.0f}};
		SourceHandle loop;
		SourceHandle faded;
		return Hear(
		    audio, 180,
		    [&](int frame)
		    {
			    audio.SetRooms(rooms);
			    if (frame == 3)
				    loop = audio.Play("low.wav", Bus::Effects, {3.0, 0.0, -1.0}, true, kNear);
			    if (frame == 9)
				    faded =
				        audio.Play("low.wav", Bus::Effects, {-3.0, 0.0, 0.0}, true, kNear, 0.5f, 0.1f);
			    if (frame % 25 == 5)
				    audio.Play("shot.wav", Bus::Effects, {-5.0, 0.0, 0.0}, false, kNear);
			    if (frame == 60)
				    audio.PlayFlat("shot.wav", Bus::Effects);

			    // Away for long enough to rest, and back.
			    audio.SetPosition(loop, {frame > 80 && frame < 120 ? 1.0e9 : 3.0, 0.0, -1.0});
			    if (frame == 150)
				    audio.Stop(faded, 0.1f);
		    });
	};
	const std::vector<float> ranked = heard({.buses = {Bus::Effects}, .ranks = {{.places = 20}}});
	const std::vector<float> plain = heard({});
	CHECK(*std::ranges::max_element(plain) > 0.3f);
	CHECK(ranked == plain);
}


TEST_CASE("Ranks: a sound is lowered or left out by its rank, eased, and one raised is heard at once")
{
	const Files files;
	files.Put("a.wav", Tone(200.0, 0.2));
	files.Put("b.wav", Tone(300.0, 0.15));
	files.Put("c.wav", Tone(500.0, 0.1));
	files.Put("speech.wav", Tone(700.0, 0.02));
	RankedSystem audio(
	    files.Get(),
	    {.buses = {Bus::Effects}, .ranks = {{.places = 1}, {.places = 1, .decibels = 6.0f}}});
	const SourceHandle c = audio.PlayFlat("c.wav", Bus::Effects, true);
	const SourceHandle b = audio.PlayFlat("b.wav", Bus::Effects, true);
	const SourceHandle a = audio.PlayFlat("a.wav", Bus::Effects, true);
	audio.PlayFlat("speech.wav", Bus::Voice, true);
	const auto levels = [&](double first, double second, double third)
	{
		const std::vector<float> heard = Hear(audio, kFrames + 3);
		CHECK(Level(heard, 200.0) == doctest::Approx(first).epsilon(0.01));
		CHECK(Level(heard, 300.0) == doctest::Approx(second).epsilon(0.01));
		CHECK(Level(heard, 500.0) == doctest::Approx(third).epsilon(0.01));

		// Of a bus with no ranks.
		CHECK(Level(heard, 700.0) == doctest::Approx(0.02).epsilon(0.01));
	};
	levels(0.2, 0.15 * Lowered(6.0), 0.0);
	CHECK(audio.Ranked().size() == 3);
	CHECK(audio.Counters().resting == 1);

	// Raised, it takes the first place in one step, and what it puts out is gone within the ease.
	audio.SetMatters(c, 40.0f);
	std::vector<float> heard = Hear(audio, 20);
	CHECK(RankOf(audio, c) == 0);
	CHECK(RankOf(audio, a) == 1);
	CHECK_FALSE(RankOf(audio, b));
	CHECK(audio.Counters().resting == 1);
	constexpr double kSteepest = 2.0 * std::numbers::pi / Audio::kMixRate *
	                             (0.2 * 200.0 + 0.15 * 300.0 + 0.1 * 500.0 + 0.02 * 700.0);
	CHECK(Steepest(heard) < kSteepest * 1.05);
	levels(0.2 * Lowered(6.0), 0.0, 0.1);

	// No longer raised, it falls, and the others rise once they have been where they are for a second.
	audio.SetMatters(c, 0.0f);
	heard = Hear(audio, 2 * kFrames);
	CHECK(Steepest(heard) < kSteepest * 1.05);
	levels(0.2, 0.15 * Lowered(6.0), 0.0);
	CHECK(audio.Problems() == 0);
}


TEST_CASE(
    "Ranks: a sound that falls and falls again is heard where there is a place, and is not dropped")
{
	const Files files;
	files.Put("a.wav", Tone(200.0, 0.05));
	files.Put("b.wav", Tone(300.0, 0.1));
	files.Put("c.wav", Tone(500.0, 0.2));
	RankedSystem audio(
	    files.Get(), {.buses = {Bus::Effects},
	                  .ranks = {{.places = 1}, {.places = 1}, {.places = 4, .decibels = 6.0f}}});

	// Pushed down by a louder one and by another, all within a second of its start.
	const SourceHandle a = audio.PlayFlat("a.wav", Bus::Effects, true);
	Hear(audio, 10);
	CHECK(RankOf(audio, a) == 0);
	const SourceHandle b = audio.PlayFlat("b.wav", Bus::Effects, true);
	Hear(audio, 10);
	CHECK(RankOf(audio, a) == 1);
	const SourceHandle c = audio.PlayFlat("c.wav", Bus::Effects, true);
	Hear(audio, 10);
	CHECK(RankOf(audio, a) == 2);
	CHECK(Level(Hear(audio, 6), 200.0) == doctest::Approx(0.05 * Lowered(6.0)).epsilon(0.05));

	// Up again once in a second, and down as soon as it is pushed.
	audio.Stop(c);
	Hear(audio, 30);
	CHECK(RankOf(audio, a) == 2);
	Hear(audio, 30);
	CHECK(RankOf(audio, a) == 1);
	audio.Stop(b);
	Hear(audio, 10);
	CHECK(RankOf(audio, a) == 1);
	audio.PlayFlat("b.wav", Bus::Effects, true);
	audio.PlayFlat("c.wav", Bus::Effects, true);
	Hear(audio, 10);
	CHECK(RankOf(audio, a) == 2);
}


TEST_CASE("Ranks: two sounds much alike do not take turns")
{
	const Files files;
	files.Put("a.wav", Tone(200.0, 0.2));
	files.Put("b.wav", Tone(300.0, 0.2));
	RankedSystem audio(files.Get(), {.buses = {Bus::Effects}, .ranks = {{.places = 1}, {.places = 1}}});
	const SourceHandle a = audio.PlayFlat("a.wav", Bus::Effects, true);
	const SourceHandle b = audio.PlayFlat("b.wav", Bus::Effects, true);
	Hear(
	    audio, 5 * kFrames, [&](int frame) { audio.SetVolume(b, frame % 80 < 40 ? 0.8f : 1.3f); },
	    [&](int frame)
	    {
		    if (RankOf(audio, a) != 0 || RankOf(audio, b) != 1)
			    FAIL("they changed at frame ", frame);
	    });

	// Past what a place counts for, they do.
	audio.SetVolume(b, 1.6f);
	Hear(audio, 1);
	CHECK(RankOf(audio, b) == 0);
}


TEST_CASE("Ranks: a sound refused a place ends when it would have, or comes in where it would be")
{
	const Files files;
	files.Put("first.wav", Tone(10.0, 0.05));
	files.Put("faint.wav", Tone(10.0, 0.1, 2.0));
	RankedSystem audio(files.Get(), {.buses = {Bus::Effects}, .ranks = {{.places = 1}}});
	const SourceHandle first = audio.PlayFlat("first.wav", Bus::Effects, true);
	audio.SetMatters(first, 80.0f);
	Hear(audio, 10);
	const SourceHandle refused = audio.PlayFlat("faint.wav", Bus::Effects);
	const SourceHandle second = audio.PlayFlat("faint.wav", Bus::Effects);
	Hear(audio, kFrames);
	CHECK(audio.Counters().resting == 2);
	CHECK(audio.PlayPosition(refused) == doctest::Approx(1.0));

	// The place free, the first asked for has it, from where it would have been: the wave is at its
	// peak at each whole tenth of a second.
	audio.Stop(first, 0.05f);
	const std::vector<float> heard = Hear(audio, 45);
	CHECK(RankOf(audio, refused) == 0);
	CHECK_FALSE(RankOf(audio, second));
	CHECK(Steepest(heard) < 0.1 * 2.0 * std::numbers::pi * 10.0 / Audio::kMixRate * 1.5);
	const auto last = std::span{heard}.last(Audio::kMixRate / 10);
	const auto peak = std::ranges::max_element(last) - last.begin();
	const double tenth =
	    10.0 * (1.0 + 45.0 / kFrames - 0.1 + static_cast<double>(peak) / Audio::kMixRate);
	CHECK(std::abs(tenth - std::round(tenth)) < 0.02);
	Hear(audio, 14);
	CHECK(audio.IsPlaying(second));
	Hear(audio, 3);
	CHECK_FALSE(audio.IsPlaying(refused));
	CHECK_FALSE(audio.IsPlaying(second));
}


TEST_CASE("Ranks: what cannot be heard asks for no place, but a crowd of it that can be does")
{
	const Files files;
	files.Put("tone.wav", Tone(200.0, 0.5));
	const Audio::SoundRanks ranks = GameRanks();

	// 75 dB under full each: five are 68 under, and a thousand 45.
	const auto placed = [&](int sounds)
	{
		RankedSystem audio(files.Get(), ranks);
		for (int index = 0; index < sounds; ++index)
			audio.SetMatters(
			    audio.PlayFlat("tone.wav", Bus::Effects, true, 0.000356f),
			    index == 0 ? Audio::kMostMatters : 0.0f);
		Hear(audio, 10);
		return std::ranges::count_if(
		    audio.Ranked(), [](const RankedSound &sound) { return sound.rank.has_value(); });
	};
	CHECK(placed(5) == 0);
	CHECK(placed(1000) == 32);
}


TEST_CASE("Ranks: what an entity matters is said once, for every sound from it and under it")
{
	Files files;
	files.Put("tone.wav", Tone(200.0, 0.5));
	files.Put("defs/sounds/step.yaml", "version: 1\ncue: step\nsounds: [tone.wav]\nmatters: 3\n");
	files.Put("defs/sounds/hum.yaml", "version: 1\nloop: true\nany: [humming]\nsounds: [tone.wav]\n");
	files.Put(
	    "defs/driven-sounds/engine.yaml",
	    "version: 1\nmatters: 5\nlayers: [{sound: tone.wav, restVolume: 1}]\n");
	Audio::RegisterTypes();
	Sim::DefinitionRegistry definitions(files.Get());
	definitions.Load<Audio::EventSound>(Audio::kEventSoundDirectory, {Audio::kEventSoundVersion});
	definitions.Load<Audio::DrivenSound>(Audio::kDrivenSoundDirectory, {Audio::kDrivenSoundVersion});
	Audio::EventSounds events(definitions);
	Audio::DrivenSounds driven(definitions);
	Audio::SoundSources sources;
	RankedSystem audio(files.Get(), GameRanks());

	entt::registry scene;
	const entt::entity ship = scene.create();
	const entt::entity part = scene.create();
	scene.emplace<Audio::MattersComponent>(ship).decibels = 20.0f;
	scene.emplace<Scene::ParentComponent>(part).entity = ship;
	scene.emplace<Scene::WorldTransformComponent>(part);
	scene.emplace<Audio::SoundComponent>(part).sound = "tone.wav";
	scene.emplace<Audio::DrivenSoundComponent>(part).sound = "engine";
	Cues::HoldTag(scene, part, "humming");
	const auto matters = [&]
	{
		sources.Update(scene, audio);
		driven.Update(scene, audio, 0.016);
		events.UpdateLoops(scene, audio);
		audio.Update();
		std::vector<float> said;
		for (const RankedSound &sound : audio.Ranked())
			said.push_back(sound.matters);
		std::ranges::sort(said);
		return said;
	};
	CHECK(matters() == std::vector{20.0f, 20.0f, 25.0f});
	CHECK(events.Answer("step", {.name = "step", .entity = part}, {audio, scene, {}}) == 1);
	CHECK(matters() == std::vector{20.0f, 20.0f, 23.0f, 25.0f});

	// A loop follows what is said, and what has started is as it was.
	scene.remove<Audio::MattersComponent>(ship);
	CHECK(matters() == std::vector{0.0f, 0.0f, 5.0f, 23.0f});
}


TEST_CASE("Ranks: ranks that no mix can have are refused, naming the definition")
{
	const auto refusal = [](const std::string &text)
	{
		const Files files;
		files.Put("defs/sound-ranks/bad.yaml", "version: 1\n" + text);
		return Test::Refusal([&] { Loaded(files.Get()); });
	};
	const std::string buses = "buses: [effects]\n";
	const std::string good = buses + "ranks: [{places: 2}]\n";
	CHECK(refusal("ranks: [{places: 2}]\n") == "defs/sound-ranks/bad: ranks the sounds of no bus");
	CHECK(refusal("buses: [master]\nranks: [{places: 2}]\n").find("master") != std::string::npos);
	CHECK(refusal(buses).find("no ranks") != std::string::npos);
	CHECK(refusal(buses + "ranks: [{places: 0}]\n").find("no places") != std::string::npos);
	CHECK(
	    refusal(buses + "ranks: [{places: 1, decibels: -3}]\n").find("decibels") != std::string::npos);
	CHECK(refusal(good + "keepDecibels: .nan\n").find("keepDecibels") != std::string::npos);
	CHECK(refusal(good + "easeSeconds: 0.1\n").find("ease") != std::string::npos);
	CHECK(refusal(good).empty());

	const Files named;
	CHECK(Loaded(named.Get()).empty());
	named.Put("defs/sound-ranks/a.yaml", "version: 1\n" + good);
	named.Put("defs/sound-ranks/b.yaml", "version: 1\n" + good);
	CHECK(Loaded(named.Get()).size() == 2);
	named.Put("defs/sound-ranks/none.yaml", "version: 1\n" + good);
	CHECK(
	    Test::Refusal([&] { Loaded(named.Get()); }) ==
	    "defs/sound-ranks/none: has the name that asks for no ranks");
}


TEST_CASE("Ranks: a level's set is in force but while the play asks for another, or for none")
{
	const Files files;
	files.Put("tone.wav", Tone(200.0, 0.05));
	AudioSystem audio(files.Get(), {.output = Audio::Output::None, .soundRanks = GameSets()});
	for (int index = 0; index < 100; ++index)
		audio.PlayFlat("tone.wav", Bus::Effects, true);
	const auto placed = [&]
	{
		audio.Update();
		return std::ranges::count_if(
		    audio.Ranked(), [](const RankedSound &sound) { return sound.rank.has_value(); });
	};

	// None of itself, nor by letting go of nothing.
	CHECK(audio.RanksInForce() == Audio::kNoRanks);
	audio.LetGoOfRanks();
	CHECK(placed() == 0);
	CHECK(audio.Counters().resting == 0);

	audio.SetLevelRanks("battle");
	CHECK(audio.RanksInForce() == "battle");
	CHECK(placed() == 64);
	audio.LetGoOfRanks();
	CHECK(placed() == 64);

	// Asked for over it, one in place of another, and let go of, once for all of them.
	audio.AskForRanks(Audio::kNoRanks);
	CHECK(audio.RanksInForce() == Audio::kNoRanks);
	CHECK(placed() == 0);
	audio.AskForRanks("tight");
	CHECK(audio.RanksInForce() == "tight");
	CHECK(placed() == 32);
	audio.LetGoOfRanks();
	CHECK(audio.RanksInForce() == "battle");
	CHECK(placed() == 64);

	// A name no set has changes nothing.
	audio.AskForRanks("tight");
	CHECK(Test::Refusal([&] { audio.AskForRanks("tigth"); }) == "defs/sound-ranks has no 'tigth'");
	CHECK(audio.RanksInForce() == "tight");

	// The next level has its own, whatever was asked for in the last.
	audio.SetLevelRanks("battle");
	CHECK(audio.RanksInForce() == "battle");
	audio.AskForRanks("tight");
	audio.SetLevelRanks(Audio::kNoRanks);
	CHECK(placed() == 0);
	audio.LetGoOfRanks();
	CHECK(audio.RanksInForce() == Audio::kNoRanks);
	audio.SetLevelRanks("tight");
	audio.SetLevelRanks("tigth");
	CHECK(audio.RanksInForce() == Audio::kNoRanks);
}


TEST_CASE("Ranks: sets that nobody asks for leave the mix as it is, to the bit")
{
	const Files files;
	Fight::PutFiles(files);
	Fight none(files);
	Fight unasked(files, GameSets());
	const auto heard = [](Fight &fight)
	{ return Hear(fight.audio, 2 * kFrames, [&](int frame) { fight.Move(frame); }); };
	CHECK((heard(unasked) == heard(none)));
}


TEST_CASE("Ranks: one set gives way to another with no step, and each sound at its new rank")
{
	const Files files;
	files.Put("a.wav", Tone(200.0, 0.2));
	files.Put("b.wav", Tone(300.0, 0.15));
	files.Put("c.wav", Tone(500.0, 0.1));
	files.Put("speech.wav", Tone(700.0, 0.02));
	AudioSystem audio(
	    files.Get(),
	    {.output = Audio::Output::None,
	     .soundRanks = {
	         {"narrow",
	          {.buses = {Bus::Effects}, .ranks = {{.places = 1}, {.places = 1, .decibels = 6.0f}}}},
	         {"wide",
	          {.buses = {Bus::Effects},
	           .ranks = {{.places = 1}, {.places = 1, .decibels = 2.0f}, {.places = 1}}}},
	         {"speech", {.buses = {Bus::Voice}, .ranks = {{.places = 1, .decibels = 6.0f}}}}}});
	audio.PlayFlat("c.wav", Bus::Effects, true);
	audio.PlayFlat("b.wav", Bus::Effects, true);
	audio.PlayFlat("a.wav", Bus::Effects, true);
	audio.PlayFlat("speech.wav", Bus::Voice, true);
	Hear(audio, 10);
	constexpr double kSteepest = 2.0 * std::numbers::pi / Audio::kMixRate *
	                             (0.2 * 200.0 + 0.15 * 300.0 + 0.1 * 500.0 + 0.02 * 700.0);
	const auto becomes = [&](std::string_view set, double b, double c, double speech)
	{
		CAPTURE(set);
		audio.AskForRanks(set);
		CHECK(Steepest(Hear(audio, 25)) < kSteepest * 1.05);
		const std::vector<float> heard = Hear(audio, kFrames);
		CHECK(Level(heard, 200.0) == doctest::Approx(0.2).epsilon(0.01));
		CHECK(Level(heard, 300.0) == doctest::Approx(b).epsilon(0.01));
		CHECK(Level(heard, 500.0) == doctest::Approx(c).epsilon(0.01));
		CHECK(Level(heard, 700.0) == doctest::Approx(speech).epsilon(0.01));
	};
	becomes("narrow", 0.15 * Lowered(6.0), 0.0, 0.02);
	becomes("wide", 0.15 * Lowered(2.0), 0.1, 0.02);
	becomes("narrow", 0.15 * Lowered(6.0), 0.0, 0.02);

	// The buses that only one of the two names: the one's sounds all come back, the other's go down.
	becomes("speech", 0.15, 0.1, 0.02 * Lowered(6.0));
	becomes("narrow", 0.15 * Lowered(6.0), 0.0, 0.02);
	becomes(Audio::kNoRanks, 0.15, 0.1, 0.02);

	// However long there were none, it takes the whole of the ease: a third of it on, most is there.
	audio.AskForRanks("narrow");
	CHECK(Level(Hear(audio, 6), 300.0) > 0.15 * 0.7);
	becomes(Audio::kNoRanks, 0.15, 0.1, 0.02);
	becomes("speech", 0.15, 0.1, 0.02 * Lowered(6.0));
	CHECK(audio.Problems() == 0);
}


TEST_CASE("Ranks: a sound that has just fallen or been left out may rise as the set changes")
{
	const Files files;
	files.Put("a.wav", Tone(200.0, 0.05));
	files.Put("b.wav", Tone(300.0, 0.1));
	files.Put("c.wav", Tone(500.0, 0.2));
	AudioSystem audio(
	    files.Get(),
	    {.output = Audio::Output::None,
	     .soundRanks = {
	         {"narrow", {.buses = {Bus::Effects}, .ranks = {{.places = 1}, {.places = 1}}}},
	         {"wide", {.buses = {Bus::Effects}, .ranks = {{.places = 2}, {.places = 1}}}}}});
	audio.SetLevelRanks("narrow");
	const SourceHandle a = audio.PlayFlat("a.wav", Bus::Effects, true);
	const SourceHandle b = audio.PlayFlat("b.wav", Bus::Effects, true);
	Hear(audio, 10);
	CHECK(RankOf(audio, b) == 0);
	CHECK(RankOf(audio, a) == 1);
	audio.PlayFlat("c.wav", Bus::Effects, true);
	Hear(audio, 2);
	CHECK(RankOf(audio, b) == 1);
	CHECK_FALSE(RankOf(audio, a));
	audio.AskForRanks("wide");
	Hear(audio, 1);
	CHECK(RankOf(audio, b) == 0);
	CHECK(RankOf(audio, a) == 1);
}


TEST_CASE(
    "Ranks: a sound on a bus only one of two sets names comes to it, and leaves it, as it is heard")
{
	const Files files;
	files.Put("loud.wav", Tone(200.0, 0.25));
	files.Put("voice.wav", Tone(300.0, 0.2));
	AudioSystem audio(
	    files.Get(), {.output = Audio::Output::None,
	                  .soundRanks = {
	                      {"voice", {.buses = {Bus::Voice}, .ranks = {{.places = 1}}}},
	                      {"both", {.buses = {Bus::Voice, Bus::Effects}, .ranks = {{.places = 1}}}}}});
	audio.SetLevelRanks("voice");
	const SourceHandle voice = audio.PlayFlat("voice.wav", Bus::Voice, true);
	const SourceHandle loud = audio.PlayFlat("loud.wav", Bus::Effects, true);
	Hear(audio, 10);
	CHECK(RankOf(audio, voice) == 0);

	// Both were heard in full, so the louder has the one place, though by less than one keeps it for.
	audio.AskForRanks("both");
	Hear(audio, 30);
	CHECK(RankOf(audio, loud) == 0);
	CHECK_FALSE(RankOf(audio, voice));

	// Refused a place as it started, and never heard: it comes up over the ease and not at once.
	const SourceHandle refused = audio.PlayFlat("voice.wav", Bus::Effects, true);
	Hear(audio, 10);
	CHECK_FALSE(RankOf(audio, refused));
	audio.Stop(voice);
	audio.LetGoOfRanks();
	CHECK(Level(Hear(audio, 6), 300.0) < 0.2 * 0.4);
	CHECK(Level(Hear(audio, 30), 300.0) > 0.2 * 0.8);
}


TEST_CASE("Ranks: a shot fired as the set changes keeps its attack")
{
	const Files files;
	files.Put("shot.wav", Tone(300.0, 0.4, 0.3));
	const auto first = [&](std::string_view before, std::string_view after)
	{
		AudioSystem audio(files.Get(), {.output = Audio::Output::None, .soundRanks = GameSets()});
		audio.SetLevelRanks(before);
		audio.PlayFlat("shot.wav", Bus::Effects);
		audio.AskForRanks(after);
		return Hear(audio, 6);
	};
	const std::vector<float> plain = first(Audio::kNoRanks, Audio::kNoRanks);
	CHECK(*std::ranges::max_element(std::span{plain}.first(100)) > 0.3f);
	for (const std::string_view before : {Audio::kNoRanks, std::string_view{"tight"}})
		for (const std::string_view after : {Audio::kNoRanks, std::string_view{"battle"}})
			CHECK((first(before, after) == plain));
}


TEST_CASE("Ranks: as the set changes in a fight a sound keeps its place, and none flits after")
{
	const Files files;
	Fight::PutFiles(files);
	Fight fight(files, GameSets(), "tight");
	const std::map<int, std::string_view> asked{
	    {120, "battle"}, {240, "tight"}, {360, Audio::kNoRanks}, {420, "battle"}, {440, "tight"}};
	const Audio::SoundRankSets sets = GameSets();
	using Key = std::pair<std::uint32_t, std::uint32_t>;
	std::map<Key, std::optional<std::size_t>> ranks;
	std::map<Key, std::optional<int>> rose;
	Hear(
	    fight.audio, 600,
	    [&](int frame)
	    {
		    fight.Move(frame);
		    if (const auto found = asked.find(frame); found != asked.end())
			    fight.audio.AskForRanks(found->second);
	    },
	    [&](int frame)
	    {
		    const auto inForce = sets.find(fight.audio.RanksInForce());
		    if (inForce == sets.end())
		    {
			    CHECK(fight.audio.Ranked().empty());
			    return;
		    }
		    std::vector<std::uint32_t> held(inForce->second.ranks.size());
		    std::map<Key, std::optional<std::size_t>> now;
		    for (const RankedSound &sound : fight.audio.Ranked())
		    {
			    const Key key{sound.source.index, sound.source.generation};
			    now[key] = sound.rank;
			    if (sound.rank)
				    ++held[*sound.rank];
			    const auto before = ranks.find(key);
			    if (before == ranks.end() || before->second == sound.rank)
				    continue;

			    // To more places none loses its own; what the change moves is not held to one a second.
			    if (frame == 120 && before->second && !sound.rank)
				    FAIL("a sound lost its place to a set of more");
			    if (asked.contains(frame))
				    continue;
			    if (Rises(before->second, sound.rank) && RoseLately(rose[key], frame))
				    FAIL("a sound rose twice within a second of frame ", frame);
		    }
		    for (std::size_t rank = 0; rank < held.size(); ++rank)
			    if (held[rank] > inForce->second.ranks[rank].places)
				    FAIL("rank ", rank, " has ", held[rank], " at frame ", frame);
		    if (RankOf(fight.audio, fight.sources[0]) != 0)
			    FAIL("the first has no place in the first rank at frame ", frame);
		    ranks = std::move(now);
	    });
	CHECK(rose.size() > 20);
	CHECK(fight.audio.Problems() == 0);
}


TEST_CASE("Ranks: sounds change places as the device mixes")
{
	// A race here is ThreadSanitizer's to report.
	const Files files;
	files.Put("tone.wav", Tone(200.0, 0.2));
	RankedSystem audio(
	    files.Get(),
	    {.buses = {Bus::Effects},
	     .ranks = {{.places = 2}, {.places = 3, .decibels = 6.0f}},
	     .easeSeconds = 0.15f},
	    Audio::Output::Null);
	std::vector<SourceHandle> sources;
	for (int index = 0; index < 20; ++index)
		sources.push_back(
		    audio.Play("tone.wav", Bus::Effects, {1.0, 0.0, 0.0}, true, {1.0f, 500.0f, 1.0f}));
	std::size_t rested = 0;
	for (int frame = 0; frame < 250; ++frame)
	{
		for (std::size_t index = 0; index < sources.size(); ++index)
			audio.SetPosition(
			    sources[index],
			    {5.0 + 4.0 * std::sin(0.05 * frame + static_cast<double>(index)), 0.0, 0.0});
		if (frame % 20 == 0)
			audio.Play("tone.wav", Bus::Effects, {1.0, 0.0, 0.0}, false, {1.0f, 500.0f, 1.0f});
		audio.SetMatters(
		    sources[static_cast<std::size_t>(frame / 10) % sources.size()],
		    0.1f * static_cast<float>(frame));
		if (frame % 80 == 60)
			audio.AskForRanks(Audio::kNoRanks);
		else if (frame % 80 == 0)
			audio.LetGoOfRanks();
		audio.Update();
		rested = std::max(rested, audio.Counters().resting);
		std::this_thread::sleep_for(std::chrono::milliseconds(4));
	}
	CHECK(rested > 10);
	CHECK(audio.Problems() == 0);
}


TEST_CASE("Ranks: one that comes by a long way or through a wall counts as it is heard, and may rest")
{
	const Files files;
	files.Put("tone.wav", Tone(200.0, 0.5));
	RankedSystem audio(files.Get(), {{Bus::Effects}, {{1}}, 3.0f, 0.3f});
	audio.SetListener(glm::dvec3{0.0}, kLevel);

	// The sound to the left is in another room, whose door may be shut.
	bool open = false;
	audio.SetSoundWays(
	    [&](const glm::dvec3 &sound) -> std::optional<Audio::SoundWay>
	    {
		    if (sound.x >= 0.0)
			    return std::nullopt;
		    if (!open)
			    return Audio::SoundWay{.toward = {-1.0, 0.0, 0.0}, .metres = -sound.x};
		    return Audio::SoundWay{.toward = {0.0, 0.0, -1.0}, .metres = 3.0, .turn = 1.0, .open = 1.0};
	    });
	constexpr Audio::Falloff kFalls{1.0f, 500.0f, 1.0f};
	const SourceHandle next = audio.Play("tone.wav", Bus::Effects, {-2.0, 0.0, 0.0}, true, kFalls);
	const SourceHandle here = audio.Play("tone.wav", Bus::Effects, {8.0, 0.0, 0.0}, true, kFalls);
	std::vector<float> buffer(2 * kFrame);
	const auto first = [&]
	{
		for (int frame = 0; frame < 2 * kFrames; ++frame)
		{
			audio.Update();
			audio.Mix(buffer);
		}
		return audio.Ranked().front();
	};
	const RankedSound shut = first();
	CHECK(shut.source == here);
	CHECK(shut.decibels == doctest::Approx(20.0 * std::log10(0.5 / 8.0)).epsilon(0.01));

	// Out of the door it comes by 3 m and one turn of a radian, a third of the way to muffled.
	open = true;
	const RankedSound opened = first();
	CHECK(opened.source == next);
	CHECK(opened.metres.value_or(0.0f) == doctest::Approx(3.0));
	const double turned = 1.0 - 0.6 * 0.6 / (std::numbers::pi / 2.0);
	CHECK(opened.decibels == doctest::Approx(20.0 * std::log10(0.5 / 3.0 * turned)).epsilon(0.01));

	// One too faint through the wall is out of the mix, and not without it.
	open = false;
	audio.Stop(here);
	audio.SetVolume(next, 0.05f);
	first();
	CHECK(audio.Counters().resting == 1);
	CHECK(!audio.CanBeHeard(next));
	open = true;
	first();
	CHECK(audio.Counters().resting == 0);
	CHECK(audio.IsPlaying(next));
}


// The miniaudio-gains patch (docs/faults-of-others.md): without it a gain for each of two channels
// takes some seven times what one for both does, and with it not twice.
TEST_CASE("Gains benchmark: miniaudio gives two channels their gains as fast as one" * doctest::skip())
{
	constexpr std::size_t kMixed = Audio::kMixRate / 100;
	constexpr int kRuns = 10000;
	constexpr double kMostTimes = 3.0;
	const std::vector<float> in(kMixed * 2, 0.25f);
	std::vector<float> out(in.size());
	std::array<float, 2> gains{0.5f, 0.75f};
	const auto least = [](auto &&apply)
	{
		using Clock = std::chrono::steady_clock;
		Clock::duration best = Clock::duration::max();
		for (int run = 0; run < kRuns; ++run)
		{
			const Clock::time_point begin = Clock::now();
			apply();
			best = std::min(best, Clock::now() - begin);
		}
		return std::chrono::duration<double, std::micro>{best}.count();
	};
	const double one =
	    least([&] { ma_copy_and_apply_volume_factor_f32(out.data(), in.data(), in.size(), gains[0]); });
	const double two = least(
	    [&]
	    {
		    ma_copy_and_apply_volume_factor_per_channel_f32(
		        out.data(), in.data(), kMixed, 2, gains.data());
	    });
	std::printf("one gain %.3f us, a gain a channel %.3f us\n", one, two);
	CHECK(two < one * kMostTimes);
	CHECK(out[0] == in[0] * gains[0]);
	CHECK(out[1] == in[1] * gains[1]);
}


TEST_CASE(
    "Ranks benchmark: an update and a mix of 1,000 sounds that could all be heard" * doctest::skip())
{
	constexpr int kSounds = 1000;
	constexpr int kRuns = 1000;
	const Files files;
	files.Put("tone.wav", Tone(200.0, 0.5));
	std::printf("%-10s %14s %14s\n", "", "update us", "mix 10 ms us");
	for (const bool ranked : {false, true})
	{
		RankedSystem audio(files.Get(), ranked ? GameRanks() : Audio::SoundRanks{});
		audio.SetListener(glm::dvec3{0.0}, kLevel);
		std::vector<SourceHandle> sources;
		for (int index = 0; index < kSounds; ++index)
			sources.push_back(
			    audio.Play("tone.wav", Bus::Effects, {0.0, 0.0, -5.0}, true, {2.0f, 500.0f, 1.0f}));
		std::vector<float> buffer(std::size_t{2} * Audio::kMixRate / 100);
		double update = std::numeric_limits<double>::max();
		double mix = std::numeric_limits<double>::max();
		for (int run = 0; run < kRuns; ++run)
		{
			for (std::size_t index = 0; index < sources.size(); ++index)
				audio.SetPosition(
				    sources[index],
				    {0.0, 0.0, -20.0 - 15.0 * std::sin(0.01 * run + static_cast<double>(index))});
			using Clock = std::chrono::steady_clock;
			const Clock::time_point begin = Clock::now();
			audio.Update();
			const Clock::time_point updated = Clock::now();
			audio.Mix(buffer);
			const Clock::time_point mixed = Clock::now();
			using Microseconds = std::chrono::duration<double, std::micro>;
			update = std::min(update, Microseconds{updated - begin}.count());
			mix = std::min(mix, Microseconds{mixed - updated}.count());
		}
		std::printf("%-10s %14.1f %14.1f\n", ranked ? "ranks" : "no ranks", update, mix);
	}
}
