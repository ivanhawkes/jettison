#include <jettison/animation/ControlFile.h>
#include <jettison/animation/ControlRig.h>
#include <jettison/animation/RigLoader.h>
#include <jettison/audio/AudioSystem.h>
#include <jettison/audio/DrivenSounds.h>
#include <jettison/audio/DuckRules.h>
#include <jettison/audio/EventSounds.h>
#include <jettison/audio/LightSounds.h>
#include <jettison/audio/Rooms.h>
#include <jettison/audio/SoundSources.h>
#include <jettison/core/Bytes.h>
#include <jettison/cues/CueQueue.h>
#include <jettison/cues/Tags.h>

#include <jettison/core/File.h>
#include <jettison/core/Log.h>
#include <jettison/jobs/IoWorker.h>
#include <jettison/math/Random.h>
#include <jettison/reflect/Reflect.h>
#include <jettison/resource/ResourceManager.h>
#include <jettison/scene/Components.h>
#include <jettison/scene/EventCue.h>
#include <jettison/scene/Scene.h>
#include <jettison/scene/SceneSystems.h>
#include <jettison/sim/DefinitionRegistry.h>
#include <jettison/sim/Events.h>
#include <jettison/test/Checks.h>
#include <jettison/test/LogCapture.h>
#include <jettison/test/Scratch.h>
#include <jettison/vfs/FileSystem.h>
#include <jettison/vfs/Pack.h>

#include "ControlRigFixture.h"
#include "MiniaudioAllocator.h"
#include "PitchResampler.h"

#include <doctest/doctest.h>


#include <algorithm>
#include <array>
#include <bit>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <format>
#include <limits>
#include <map>
#include <numbers>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

using namespace Jettison;
using Audio::AudioSystem;
using Audio::Bus;

namespace
{
// The mixer's rate.
constexpr double kRate = 48000.0;


// The test content's sounds, mounted on their own. No definition under defs/sounds ships with them:
// each test writes the ones it needs, for events it registers itself.
constexpr const char *kFilled = "ui/trade-filled.wav";
constexpr const char *kDocked = "effects/docked.wav";
constexpr const char *kMusic = "music/drift.flac";

// The test content's sounds, and a scratch mount over them for definitions a test writes.
class Scratch : public Test::Scratch
{
  public:
	Scratch() : Test::Scratch{"audio-tests"}
	{
		m_files.AddMount({"sounds", std::filesystem::path(JETTISON_TEST_CONTENT_DIR) / "audio", false});
		m_files.AddMount({"scratch", Directory(), false});
	}


	const Vfs::FileSystem &Files() const
	{
		return m_files;
	}

  private:
	Vfs::FileSystem m_files;
};


Audio::AudioOptions NoDevice()
{
	return {.output = Audio::Output::None};
}

// The loudest sample in each channel over that many seconds of output.
struct Peaks
{
	float left{0.0f};
	float right{0.0f};


	float Both() const
	{
		return std::max(left, right);
	}
};


Peaks MixPeaks(AudioSystem &audio, double seconds)
{
	std::vector<float> buffer(std::size_t{2} * 4800);
	Peaks peaks;
	auto frames = static_cast<std::size_t>(seconds * kRate);
	while (frames > 0)
	{
		const std::size_t chunk = std::min(frames, buffer.size() / 2);
		const std::size_t mixed = audio.Mix({buffer.data(), chunk * 2});
		REQUIRE(mixed == chunk);
		for (std::size_t i = 0; i < chunk; ++i)
		{
			peaks.left = std::max(peaks.left, std::abs(buffer[2 * i]));
			peaks.right = std::max(peaks.right, std::abs(buffer[2 * i + 1]));
		}
		frames -= chunk;
		audio.Update();
	}
	return peaks;
}

// The output over that many seconds as FNV-1a over its samples' bits, so two runs can be found the
// same to the last bit.
std::uint64_t MixHash(AudioSystem &audio, double seconds)
{
	std::vector<float> buffer(std::size_t{2} * 4800);
	std::uint64_t hash = 0xcbf29ce484222325ULL;
	auto frames = static_cast<std::size_t>(seconds * kRate);
	while (frames > 0)
	{
		const std::size_t chunk = std::min(frames, buffer.size() / 2);
		REQUIRE(audio.Mix({buffer.data(), chunk * 2}) == chunk);
		for (std::size_t i = 0; i < chunk * 2; ++i)
		{
			hash ^= std::bit_cast<std::uint32_t>(buffer[i]);
			hash *= 0x100000001b3ULL;
		}
		frames -= chunk;
		audio.Update();
	}
	return hash;
}

// A ship and a station, as an event names them.
struct TestDocked
{
	entt::entity ship{entt::null};
	entt::entity station{entt::null};
	int count{0};
};
struct TestUnheard
{
	int count{0};
};


void RegisterTestTypes()
{
	static const bool registered = []
	{
		using namespace Reflect;
		RegisterType<TestDocked>("AudioTests.Docked")
		    .Field<&TestDocked::ship>("ship")
		    .Field<&TestDocked::station>("station")
		    .Field<&TestDocked::count>("count");
		RegisterType<TestUnheard>("AudioTests.Unheard").Field<&TestUnheard::count>("count");
		return true;
	}();
	(void)registered;
	Audio::RegisterTypes();
}


Audio::SoundComponent SoundOf(const char *sound)
{
	Audio::SoundComponent component;
	component.sound = sound;
	return component;
}


Sim::SimEvent EventOf(auto event)
{
	return {1, entt::meta_any{std::move(event)}};
}


// A little-endian integer of that many bytes, as a WAV's header has its fields.
std::string LittleEndian(std::uint32_t value, std::size_t bytes)
{
	std::vector<std::byte> out;
	Core::AppendLittleEndian(out, value, bytes);
	return std::string{Core::AsText(out)};
}


// A mono WAV of the mixer's rate, one level throughout, for half a second, so a mix's peak says which
// of several played.
std::string LevelWav(float level)
{
	const auto sample = static_cast<std::uint32_t>(level * 32767.0f);
	std::string data;
	for (int frame = 0; frame < 24000; ++frame)
		data += LittleEndian(sample, 2);
	return "RIFF" + LittleEndian(static_cast<std::uint32_t>(36 + data.size()), 4) + "WAVEfmt " +
	       LittleEndian(16, 4) + LittleEndian(1, 2) + LittleEndian(1, 2) + LittleEndian(48000, 4) +
	       LittleEndian(96000, 4) + LittleEndian(2, 2) + LittleEndian(16, 2) + "data" +
	       LittleEndian(static_cast<std::uint32_t>(data.size()), 4) + data;
}


// The event sounds a scratch mount's definitions are, heard as the shell hears them: from cues, in a
// scene of its own, the simulation's entities where the test says.
struct Hall
{
	explicit Hall(const Scratch &scratch) : audio{scratch.Files(), NoDevice()}, sounds{Load(scratch)}
	{
		audio.SetListener({0.0, 0.0, 0.0}, glm::dquat{1.0, 0.0, 0.0, 0.0});
		for (const std::string &name : sounds.CueNames())
			cues.Listen(
			    name, [this, name](const Cues::Cue &cue)
			    { started += sounds.Answer(name, cue, {audio, scene, positionOf}); });
	}


	static Audio::EventSounds Load(const Scratch &scratch)
	{
		RegisterTestTypes();
		Sim::DefinitionRegistry definitions(scratch.Files());
		definitions.Load<Audio::EventSound>(Audio::kEventSoundDirectory, {Audio::kEventSoundVersion});
		return Audio::EventSounds{definitions};
	}


	// How many sounds the cue starts.
	std::size_t Hear(const Cues::Cue &cue)
	{
		cues.Send(cue);
		return Deliver();
	}


	std::size_t Hear(const Sim::SimEvent &event)
	{
		Scene::SendEvent(cues, event);
		return Deliver();
	}


	std::size_t Deliver()
	{
		started = 0;
		cues.Deliver();
		return started;
	}


	entt::entity Place(const glm::dvec3 &at)
	{
		const entt::entity entity = scene.create();
		scene.emplace<Scene::WorldTransformComponent>(entity).matrix[3] = glm::dvec4{at, 1.0};
		return entity;
	}

	AudioSystem audio;
	Audio::EventSounds sounds;
	Cues::CueQueue cues;
	entt::registry scene;
	Audio::PositionOf positionOf;
	std::size_t started{0};
};


// miniaudio's allocations, counted, each held by its address until released, and every one from
// failFrom on refused, as a machine out of memory would.
struct Heap
{
	std::size_t made{0};
	std::size_t failFrom{std::numeric_limits<std::size_t>::max()};
	std::map<void *, std::vector<std::byte>> blocks;


	static void *Allocate(std::size_t bytes, void *pUserData)
	{
		auto &heap = *static_cast<Heap *>(pUserData);
		if (heap.made++ >= heap.failFrom)
			return nullptr;
		std::vector<std::byte> block(std::max<std::size_t>(bytes, 1));
		void *pBlock = block.data();
		heap.blocks.emplace(pBlock, std::move(block));
		return pBlock;
	}


	static void *Reallocate(void *pBlock, std::size_t bytes, void *pUserData)
	{
		if (pBlock == nullptr)
			return Allocate(bytes, pUserData);
		auto &heap = *static_cast<Heap *>(pUserData);
		if (heap.made++ >= heap.failFrom)
			return nullptr;
		auto node = heap.blocks.extract(pBlock);
		node.mapped().resize(std::max<std::size_t>(bytes, 1));
		node.key() = node.mapped().data();
		return heap.blocks.insert(std::move(node)).position->first;
	}


	static void Release(void *pBlock, void *pUserData)
	{
		static_cast<Heap *>(pUserData)->blocks.erase(pBlock);
	}
};
} // namespace


TEST_CASE("Audio: the buses are named as settings and the console name them")
{
	for (const Bus bus : Audio::kBuses)
		CHECK(Audio::BusFromName(Audio::BusName(bus)) == bus);
	CHECK(Audio::BusName(Bus::Effects) == "effects");
	CHECK_FALSE(Audio::BusFromName("sfx"));
}


TEST_CASE("Audio: a sound plays on its bus until it ends, and its handle then names nothing")
{
	Scratch scratch;
	AudioSystem audio(scratch.Files(), NoDevice());

	const Audio::SourceHandle sound = audio.PlayFlat(kFilled, Bus::Ui);
	REQUIRE(sound != Audio::SourceHandle{});
	CHECK_FALSE(sound.IsNull());
	CHECK(audio.IsPlaying(sound));
	CHECK(audio.Counters().started[static_cast<std::size_t>(Bus::Ui)] == 1);

	// The sound is 0.45 s long and normalised to a peak of 0.7.
	const Peaks heard = MixPeaks(audio, 0.5);
	CHECK(heard.Both() > 0.3f);
	CHECK(heard.Both() < 1.0f);
	CHECK_FALSE(audio.IsPlaying(sound));
	CHECK(audio.Playing() == 0);
	CHECK(MixPeaks(audio, 0.1).Both() == 0.0f);

	// The slot is used again, and the old handle does not name the new sound.
	const Audio::SourceHandle again = audio.PlayFlat(kFilled, Bus::Ui);
	CHECK(again.index == sound.index);
	CHECK(again != sound);
	audio.Stop(sound);
	CHECK(audio.IsPlaying(again));
	audio.Stop(again);
	CHECK_FALSE(audio.IsPlaying(again));
	CHECK(audio.Problems() == 0);
}


TEST_CASE("Audio: a bus's volume scales what plays on it, and master's everything")
{
	Scratch scratch;
	AudioSystem audio(scratch.Files(), NoDevice());
	audio.PlayFlat(kFilled, Bus::Ui);
	const float full = MixPeaks(audio, 0.5).Both();

	audio.SetBusVolume(Bus::Ui, 0.5f);
	CHECK(audio.BusVolume(Bus::Ui) == doctest::Approx(0.5f));

	// A bus with nothing playing on it is not mixed, so the ease runs under the next sound to start.
	audio.PlayFlat(kFilled, Bus::Ui);
	MixPeaks(audio, 0.5);
	audio.PlayFlat(kFilled, Bus::Ui);
	CHECK(MixPeaks(audio, 0.5).Both() == doctest::Approx(full * 0.5f).epsilon(0.02));

	// The effects bus is not the UI's.
	audio.PlayFlat(kFilled, Bus::Effects);
	CHECK(MixPeaks(audio, 0.5).Both() == doctest::Approx(full).epsilon(0.02));

	audio.SetBusVolume(Bus::Master, 0.0f);
	MixPeaks(audio, 0.1);
	audio.PlayFlat(kFilled, Bus::Effects);
	CHECK(MixPeaks(audio, 0.5).Both() == 0.0f);

	audio.SetBusVolume(Bus::Master, 9.0f);
	CHECK(audio.BusVolume(Bus::Master) == 4.0f);
}


TEST_CASE("Audio: a bus eases to a volume over 50 ms rather than stepping to it")
{
	Scratch scratch;
	AudioSystem audio(scratch.Files(), NoDevice());
	audio.PlayMusic(kMusic);
	const float full = MixPeaks(audio, 2.0).Both();
	REQUIRE(full > 0.05f);

	// Muted, it is still heard for the first part of the ease, and silent once it is over.
	audio.SetBusVolume(Bus::Music, 0.0f);
	CHECK(audio.BusVolume(Bus::Music) == 0.0f);
	CHECK(MixPeaks(audio, 0.01).Both() > 0.0f);
	CHECK(MixPeaks(audio, 0.03).Both() > 0.0f);
	MixPeaks(audio, 0.03);
	CHECK(MixPeaks(audio, 0.5).Both() == 0.0f);

	// Unmuted, it rises from silence: the first few frames are quieter than the music is once there.
	audio.SetBusVolume(Bus::Music, 1.0f);
	CHECK(MixPeaks(audio, 0.002).Both() < 0.1f * full);
	MixPeaks(audio, 0.05);
	CHECK(MixPeaks(audio, 2.0).Both() > 0.05f);
	CHECK(audio.Problems() == 0);
}


TEST_CASE("Audio: a positioned sound is heard from its side, and quieter with distance")
{
	Scratch scratch;
	AudioSystem audio(scratch.Files(), NoDevice());
	audio.SetListener({0.0, 0.0, 0.0}, glm::dquat{1.0, 0.0, 0.0, 0.0});
	const Audio::Falloff falloff{.minDistance = 10.0f, .maxDistance = 100000.0f, .rolloff = 1.0f};

	// The listener looks down -Z with +Y up, so +X is to its right.
	audio.Play(kDocked, Bus::Effects, {10.0, 0.0, 0.0}, false, falloff);
	const Peaks right = MixPeaks(audio, 1.2);
	CHECK(right.right > 2.0f * right.left);

	audio.Play(kDocked, Bus::Effects, {-10.0, 0.0, 0.0}, false, falloff);
	const Peaks left = MixPeaks(audio, 1.2);
	CHECK(left.left > 2.0f * left.right);

	// Ten times the minimum distance, a tenth of the gain: minDistance / (minDistance + 1 * 90).
	audio.Play(kDocked, Bus::Effects, {0.0, 0.0, -100.0}, false, falloff);
	const float far = MixPeaks(audio, 1.2).Both();
	audio.Play(kDocked, Bus::Effects, {0.0, 0.0, -10.0}, false, falloff);
	const float near = MixPeaks(audio, 1.2).Both();
	CHECK(far == doctest::Approx(near * 0.1f).epsilon(0.05));

	// Turning the listener about +Y by a quarter turn to the left puts the +X sound behind it,
	// and the -Z one on its right.
	const glm::dquat turned = glm::angleAxis(glm::half_pi<double>(), glm::dvec3{0.0, 1.0, 0.0});
	audio.SetListener({0.0, 0.0, 0.0}, turned);
	audio.Play(kDocked, Bus::Effects, {0.0, 0.0, -10.0}, false, falloff);
	const Peaks turnedRight = MixPeaks(audio, 1.2);
	CHECK(turnedRight.right > 2.0f * turnedRight.left);

	// Rolled half a turn about the way it looks, the listener has its right on the frame's left.
	audio.SetListener({0.0, 0.0, 0.0}, glm::angleAxis(glm::pi<double>(), glm::dvec3{0.0, 0.0, -1.0}));
	audio.Play(kDocked, Bus::Effects, {10.0, 0.0, 0.0}, false, falloff);
	const Peaks rolled = MixPeaks(audio, 1.2);
	CHECK(rolled.left > 2.0f * rolled.right);
	CHECK(audio.Problems() == 0);
}


TEST_CASE("Audio: a sound is placed relative to the listener, as precisely far from the origin")
{
	Scratch scratch;
	const Audio::Falloff falloff{.minDistance = 10.0f, .maxDistance = 100000.0f, .rolloff = 1.0f};
	const auto heard = [&](const glm::dvec3 &listener)
	{
		AudioSystem audio(scratch.Files(), NoDevice());
		audio.SetListener(listener, glm::dquat{1.0, 0.0, 0.0, 0.0});
		audio.Play(kDocked, Bus::Effects, listener + glm::dvec3{30.0, 0.0, -40.0}, false, falloff);
		return MixPeaks(audio, 1.2);
	};

	// A hundred million kilometres out, where a float has a step of eight kilometres.
	const Peaks home = heard({0.0, 0.0, 0.0});
	const Peaks out = heard({1.0e11, 0.0, -1.0e11});
	CHECK(out.left == home.left);
	CHECK(out.right == home.right);
}


TEST_CASE("Audio: a source follows the position it is given")
{
	Scratch scratch;
	AudioSystem audio(scratch.Files(), NoDevice());
	audio.SetListener({0.0, 0.0, 0.0}, glm::dquat{1.0, 0.0, 0.0, 0.0});
	const Audio::SourceHandle source = audio.Play(
	    kDocked, Bus::Effects, {10.0, 0.0, 0.0}, true, {.minDistance = 10.0f, .maxDistance = 1.0e5f});
	MixPeaks(audio, 0.05);
	audio.SetPosition(source, {-10.0, 0.0, 0.0});
	audio.Update();

	// miniaudio pans to the new place over a few milliseconds rather than with a click; the loop's
	// next start, 1.1 s in, is heard from there.
	MixPeaks(audio, 0.2);
	const Peaks moved = MixPeaks(audio, 1.2);
	CHECK(moved.left > 2.0f * moved.right);

	// A looping sound plays past its length.
	CHECK(audio.IsPlaying(source));
}


TEST_CASE("Audio: music streams, loops, and a second piece replaces the first")
{
	Scratch scratch;
	AudioSystem audio(scratch.Files(), NoDevice());
	const Audio::SourceHandle music = audio.PlayMusic(kMusic);
	REQUIRE(music != Audio::SourceHandle{});
	CHECK(audio.Counters().started[static_cast<std::size_t>(Bus::Music)] == 1);
	CHECK(MixPeaks(audio, 2.0).Both() > 0.05f);

	// The piece is 32 s long; it is still playing, and heard, past its end.
	MixPeaks(audio, 31.0);
	CHECK(audio.IsPlaying(music));
	CHECK(MixPeaks(audio, 2.0).Both() > 0.05f);

	// A bus set to nothing is silent, and set back to full it is heard again.
	audio.SetBusVolume(Bus::Music, 0.0f);
	MixPeaks(audio, 0.1);
	CHECK(MixPeaks(audio, 0.5).Both() == 0.0f);
	audio.SetBusVolume(Bus::Music, 1.0f);

	const Audio::SourceHandle second = audio.PlayMusic(kMusic, false);
	CHECK_FALSE(audio.IsPlaying(music));
	CHECK(audio.IsPlaying(second));
	CHECK(audio.Playing() == 1);
	audio.StopMusic();
	CHECK(audio.Playing() == 0);
	CHECK(audio.Problems() == 0);
}


TEST_CASE("Audio: a new piece fades in as the one playing fades out, which is then released")
{
	Scratch scratch;
	AudioSystem audio(scratch.Files(), NoDevice());
	const Audio::SourceHandle first = audio.PlayMusic(kMusic);
	MixPeaks(audio, 1.0);
	CHECK(audio.FadeVolume(first) == 1.0f);

	// Over two seconds both are heard, the first falling as the second rises.
	const Audio::SourceHandle second = audio.PlayMusic(kMusic, true, 2.0f);
	CHECK(audio.Music() == second);
	MixPeaks(audio, 0.5);
	CHECK(audio.Playing() == 2);
	CHECK(audio.FadeVolume(first) == doctest::Approx(0.75f).epsilon(0.02));
	CHECK(audio.FadeVolume(second) == doctest::Approx(0.25f).epsilon(0.02));
	CHECK(MixPeaks(audio, 0.5).Both() > 0.05f);
	CHECK(audio.FadeVolume(first) == doctest::Approx(0.5f).epsilon(0.02));
	CHECK(audio.FadeVolume(second) == doctest::Approx(0.5f).epsilon(0.02));

	// Faded out, the first stops and is let go.
	MixPeaks(audio, 1.1);
	CHECK_FALSE(audio.IsPlaying(first));
	CHECK(audio.Playing() == 1);
	CHECK(audio.FadeVolume(second) == 1.0f);

	// Stopped with a fade, the music is no longer the piece, which plays on until it is silent.
	audio.StopMusic(0.5f);
	CHECK(audio.Music() == Audio::SourceHandle{});
	MixPeaks(audio, 0.25);
	CHECK(audio.IsPlaying(second));
	CHECK(audio.FadeVolume(second) == doctest::Approx(0.5f).epsilon(0.02));
	MixPeaks(audio, 0.35);
	CHECK(audio.Playing() == 0);
	CHECK(MixPeaks(audio, 0.1).Both() == 0.0f);
	CHECK(audio.Problems() == 0);
}


TEST_CASE("Audio: a playlist plays its pieces in turn, each fading into the next near its end")
{
	Scratch scratch;
	AudioSystem audio(scratch.Files(), NoDevice());
	const auto started = [&] { return audio.Counters().started[static_cast<std::size_t>(Bus::Music)]; };

	// The effect is 1.1 s long and the chime 0.45 s, and each fades into the next over 0.12 s. The
	// missing piece is dropped from the list when its turn comes.
	audio.PlayPlaylist({kDocked, "music/missing.flac", kFilled}, 0.12f);
	const Audio::SourceHandle docked = audio.Music();
	REQUIRE(docked != Audio::SourceHandle{});
	MixPeaks(audio, 0.9);
	CHECK(started() == 1);

	// Updated 1 s in, the effect is within the crossfade of its end, and the chime starts under it,
	// fading in over the 0.1 s the effect has left rather than the 0.12 s asked for.
	MixPeaks(audio, 0.1);
	const Audio::SourceHandle filled = audio.Music();
	CHECK(started() == 2);
	CHECK(audio.Counters().failed == 1);
	CHECK(filled != docked);
	CHECK(audio.Playing() == 2);
	CHECK(MixPeaks(audio, 0.06).Both() > 0.05f);
	CHECK(audio.FadeVolume(docked) == doctest::Approx(0.4f).epsilon(0.05));
	CHECK(audio.FadeVolume(filled) == doctest::Approx(0.6f).epsilon(0.05));

	MixPeaks(audio, 0.14);
	CHECK_FALSE(audio.IsPlaying(docked));
	CHECK(audio.IsPlaying(filled));

	// The chime's turn ends 0.4 s in, and the list starts again, without the missing piece.
	MixPeaks(audio, 0.2);
	CHECK(started() == 3);
	CHECK(audio.Music() != filled);
	CHECK(audio.Counters().failed == 1);

	// Stopping the music ends the list.
	audio.StopMusic();
	MixPeaks(audio, 2.0);
	CHECK(started() == 3);
	CHECK(audio.Playing() == 0);
}


TEST_CASE("Audio: a playlist's piece that cannot be played leaves the crossfade to the next")
{
	Scratch scratch;
	AudioSystem audio(scratch.Files(), NoDevice());
	audio.PlayPlaylist({kDocked, "music/missing.flac", kFilled}, 0.5f);
	const Audio::SourceHandle docked = audio.Music();
	const auto mixOnly = [&](double seconds)
	{
		std::vector<float> buffer(static_cast<std::size_t>(seconds * kRate) * 2);
		REQUIRE(audio.Mix(buffer) * 2 == buffer.size());
	};

	// The missing piece is opened as the effect starts, and dropped by the first update after.
	mixOnly(0.05);
	audio.Update();
	CHECK(audio.Counters().failed == 1);

	// 0.7 s in, the 1.1 s effect has 0.4 s left, more than half the 0.45 s chime: both fade over
	// 0.225 s, half the chime, though the missing piece was tried first.
	mixOnly(0.65);
	audio.Update();
	const Audio::SourceHandle filled = audio.Music();
	REQUIRE(filled != Audio::SourceHandle{});
	REQUIRE(filled != docked);
	CHECK(audio.Counters().failed == 1);
	mixOnly(0.1);
	CHECK(audio.FadeVolume(docked) == doctest::Approx(0.556f).epsilon(0.05));
	CHECK(audio.FadeVolume(filled) == doctest::Approx(0.444f).epsilon(0.05));

	// The effect stops as its fade ends, with 0.15 s of it left unplayed.
	mixOnly(0.15);
	audio.Update();
	CHECK_FALSE(audio.IsPlaying(docked));
	CHECK(audio.FadeVolume(filled) == 1.0f);

	// Music that cannot be played leaves the piece playing as it was.
	const Audio::SourceHandle playing = audio.Music();
	CHECK(audio.PlayMusic("music/missing.flac") == Audio::SourceHandle{});
	CHECK(audio.Music() == playing);
	CHECK(audio.IsPlaying(playing));
}

TEST_CASE("Audio: a playlist's crossfade longer than its piece fades over half the piece instead")
{
	Scratch scratch;
	AudioSystem audio(scratch.Files(), NoDevice());
	const auto started = [&] { return audio.Counters().started[static_cast<std::size_t>(Bus::Music)]; };

	// The chime is 0.45 s and the crossfade 1 s: each turn fades over 0.225 s, so a second of output
	// starts the chime five times at most, not once a frame.
	audio.PlayPlaylist({kFilled}, 1.0f);
	for (int frame = 0; frame < 100; ++frame)
		MixPeaks(audio, 0.01);
	CHECK(started() >= 4);
	CHECK(started() <= 5);
	CHECK(audio.Playing() <= 2);
}


TEST_CASE("Audio: a playlist of unequal pieces never sounds three at once")
{
	Scratch scratch;
	AudioSystem audio(scratch.Files(), NoDevice());

	// The effect is 1.1 s long and the chime 0.45 s, and the crossfade a second: each fade is at most
	// half of either piece, so the chime is out of its fade-in before it fades out.
	audio.PlayPlaylist({kDocked, kFilled}, 1.0f);
	std::size_t most = 0;
	for (int step = 0; step < 300; ++step)
	{
		MixPeaks(audio, 0.01);
		most = std::max(most, audio.Playing());
	}
	CHECK(most == 2);
	CHECK(audio.Counters().started[static_cast<std::size_t>(Bus::Music)] >= 3);
}


TEST_CASE("Audio: a playlist started over music, and over a piece still fading, sounds two at most")
{
	Scratch scratch;
	AudioSystem audio(scratch.Files(), NoDevice());

	// Music, and a second of it fading in over the first for far longer than the list's first piece.
	const Audio::SourceHandle first = audio.PlayMusic(kMusic);
	MixPeaks(audio, 0.5);
	const Audio::SourceHandle second = audio.PlayMusic(kMusic, true, 5.0f);
	MixPeaks(audio, 0.1);

	// The chime is 0.45 s, so the crossfade into it is 0.225 s of the second asked for, both ways.
	audio.PlayPlaylist({kFilled, kDocked}, 1.0f);
	CHECK_FALSE(audio.IsPlaying(first));
	CHECK(audio.IsPlaying(second));
	std::size_t most = 0;
	for (int step = 0; step < 100; ++step)
	{
		MixPeaks(audio, 0.01);
		most = std::max(most, audio.Playing());
	}
	CHECK(most == 2);
	CHECK_FALSE(audio.IsPlaying(second));

	// A list with nothing in it, or nothing that plays, is the music faded out.
	audio.PlayMusic(kMusic);
	audio.PlayPlaylist({"music/missing.flac"}, 0.1f);
	CHECK(audio.Music() == Audio::SourceHandle{});
	MixPeaks(audio, 0.2);
	CHECK(audio.Playing() == 0);
}


TEST_CASE("Audio: music that has ended, or been stopped by its handle, is no longer the music")
{
	Scratch scratch;
	AudioSystem audio(scratch.Files(), NoDevice());
	audio.PlayMusic(kFilled, false);
	MixPeaks(audio, 1.0);
	CHECK(audio.Playing() == 0);
	CHECK(audio.Music() == Audio::SourceHandle{});

	audio.Stop(audio.PlayMusic(kMusic));
	CHECK(audio.Music() == Audio::SourceHandle{});

	// A piece let go as it has faded out is not the one that followed it.
	audio.PlayMusic(kMusic);
	MixPeaks(audio, 0.1);
	const Audio::SourceHandle next = audio.PlayMusic(kMusic, true, 0.1f);
	MixPeaks(audio, 0.3);
	CHECK(audio.Playing() == 1);
	CHECK(audio.Music() == next);
}


TEST_CASE("Audio: a playlist update that comes late fades over what the piece has left")
{
	Scratch scratch;
	AudioSystem audio(scratch.Files(), NoDevice());
	audio.PlayPlaylist({kDocked, kFilled}, 0.5f);
	const Audio::SourceHandle docked = audio.Music();
	const auto mixOnly = [&](double seconds)
	{
		std::vector<float> buffer(static_cast<std::size_t>(seconds * kRate) * 2);
		REQUIRE(audio.Mix(buffer) * 2 == buffer.size());
	};

	// A second in, the 1.1 s effect has 0.1 s left, not the 0.5 s the crossfade asks for.
	mixOnly(1.0);
	audio.Update();
	const Audio::SourceHandle filled = audio.Music();
	REQUIRE(filled != docked);
	mixOnly(0.05);
	CHECK(audio.FadeVolume(filled) == doctest::Approx(0.5f).epsilon(0.1));
	CHECK(audio.FadeVolume(docked) == doctest::Approx(0.5f).epsilon(0.1));
}


TEST_CASE("Audio: a cut music stop silences the pieces still fading out as well")
{
	Scratch scratch;
	AudioSystem audio(scratch.Files(), NoDevice());

	// The mixer finishes the chunk it had pulled from a sound before the cut, so silence is what
	// follows the next few milliseconds.
	const auto silentAfterCut = [&]
	{
		MixPeaks(audio, 0.01);
		return MixPeaks(audio, 0.1).Both() == 0.0f;
	};

	// A crossfade under way, then a cut: the piece fading out goes too.
	audio.PlayMusic(kMusic);
	MixPeaks(audio, 0.5);
	audio.PlayMusic(kMusic, true, 2.0f);
	MixPeaks(audio, 0.5);
	REQUIRE(audio.Playing() == 2);
	audio.StopMusic();
	CHECK(audio.Playing() == 0);
	CHECK(silentAfterCut());

	// A stop with a fade, then a cut before it ends.
	audio.PlayMusic(kMusic);
	MixPeaks(audio, 0.5);
	audio.StopMusic(1.0f);
	MixPeaks(audio, 0.2);
	audio.StopMusic();
	CHECK(audio.Playing() == 0);
	CHECK(silentAfterCut());

	// A piece started with no fade cuts the one fading out as well as the one before it.
	audio.PlayMusic(kMusic);
	audio.PlayMusic(kMusic, true, 2.0f);
	MixPeaks(audio, 0.5);
	audio.PlayMusic(kMusic, true, 0.0f);
	CHECK(audio.Playing() == 1);
}


TEST_CASE("Audio: a fade that is not a finite duration is bounded, not converted out of range")
{
	Scratch scratch;
	AudioSystem audio(scratch.Files(), NoDevice());

	// NaN is no duration, so it cuts as 0 does.
	const Audio::SourceHandle first = audio.PlayMusic(kMusic);
	MixPeaks(audio, 0.1);
	audio.PlayMusic(kMusic, true, std::nanf(""));
	CHECK_FALSE(audio.IsPlaying(first));

	// Infinity and a duration past the longest fade are the longest fade: the piece fades out so
	// slowly that it is at full volume after a second.
	for (const float seconds : {std::numeric_limits<float>::infinity(), 1.0e12f})
	{
		const Audio::SourceHandle old = audio.PlayMusic(kMusic);
		audio.PlayMusic(kMusic, true, seconds);
		MixPeaks(audio, 1.0);
		CHECK(audio.IsPlaying(old));
		CHECK(audio.FadeVolume(old) > 0.999f);
	}
	audio.StopMusic(std::numeric_limits<float>::infinity());
	MixPeaks(audio, 0.1);
	CHECK(audio.Playing() > 0);
	audio.StopMusic();
	CHECK(audio.Playing() == 0);
	CHECK(audio.Problems() == 0);
}


TEST_CASE("Audio: a sound that cannot be played is reported and counted, not thrown")
{
	Scratch scratch;
	scratch.Put("broken.wav", "RIFF but not really");
	AudioSystem audio(scratch.Files(), NoDevice());
	CHECK(audio.PlayFlat("missing.wav", Bus::Ui) == Audio::SourceHandle{});
	CHECK(audio.Play("broken.wav", Bus::Effects, {0.0, 0.0, 0.0}) == Audio::SourceHandle{});
	CHECK(audio.PlayFlat("../outside.wav", Bus::Ui) == Audio::SourceHandle{});
	CHECK(audio.Counters().failed == 3);
	CHECK(audio.Problems() >= 3);
	CHECK(audio.Playing() == 0);

	// A handle to nothing is ignored.
	audio.SetVolume({}, 1.0f);
	audio.Stop({});
}


TEST_CASE("Audio: a sound file whose header or lengths do not fit it is refused before it is decoded")
{
	using namespace std::string_literals;
	const auto le32 = [](std::uint32_t value) { return LittleEndian(value, 4); };
	const std::string format = "fmt "s + le32(16) + std::string(16, '\x01');
	const auto wave = [&](const std::string &chunks)
	{ return "RIFF"s + le32(static_cast<std::uint32_t>(4 + chunks.size())) + "WAVE" + chunks; };

	// An Ogg page of one packet, and Vorbis's first, of blocks of 256 and 2048.
	const auto page = [&](std::uint32_t serial, const std::string &granule, const std::string &packet)
	{
		return "OggS\0\0"s + granule + le32(serial) + le32(0) + le32(0) + '\x01' +
		       static_cast<char>(packet.size()) + packet;
	};
	const std::string none(8, '\0');
	const auto vorbis = [&](char channels, std::uint32_t rate, char blocks)
	{
		return page(
		    7, none,
		    "\x01vorbis"s + le32(0) + channels + le32(rate) + std::string(12, '\0') + blocks + '\x01');
	};
	const std::string first = vorbis('\x02', 48000, '\xb8');

	Scratch scratch;
	const std::vector<std::pair<std::string, std::string>> refused{
	    {"text.wav", "not a WAV, FLAC, MP3 or Ogg Vorbis file"},
	    {"not-wave.wav", "a RIFF file that is not a WAVE"},
	    {"claims-more.wav", "a WAVE that claims 1008 bytes and has 36"},
	    {"last-cut.wav", "a WAVE whose last chunk is cut short"},
	    {"chunk-past.wav", "a WAVE with a chunk of 64 bytes past its end"},
	    {"no-data.wav", "a WAVE without its format and data chunks"},
	    {"short-format.wav", "a WAVE whose format chunk is too short"},
	    {"marks-past.wav", "a WAVE with more marks than its cue chunk holds"},
	    {"cut-metadata.flac", "a FLAC file cut short in its metadata"},
	    {"no-stream-info.flac", "a FLAC file whose metadata does not begin with its stream info"},
	    {"block-past.flac", "a FLAC file with a metadata block of 4096 bytes past its end"},
	    {"short-tag.mp3", "an MP3 file cut short in its tag"},
	    {"tag-size.mp3", "an MP3 file whose tag's size is not one"},
	    {"tag-past.mp3", "an MP3 file with no frame after its tag"},
	    {"bad-frame.mp3", "an MP3 file whose first frame's header is not one"},
	    {"cut.ogg", "an Ogg file cut short in its first page"},
	    {"opus.ogg", "an Ogg file of Opus, not Vorbis"},
	    {"other.ogg", "an Ogg file that does not begin with Vorbis"},
	    {"no-channels.ogg", "an Ogg file whose Vorbis header is not one"},
	    {"slow.ogg", "an Ogg file whose Vorbis header is not one"},
	    {"blocks.ogg", "an Ogg file whose Vorbis header is not one"},
	    {"two.ogg", "an Ogg file of more than one stream"},
	    {"claims-more.ogg", "an Ogg file that claims 1000000 frames, more than it can hold"},
	    {"claims-most.ogg",
	     "an Ogg file that claims 18446744073709551614 frames, more than it can hold"},
	    {"long.ogg", "an Ogg file of 700000000 frames, more than are played"},
	    {"large.wav", "67108868 bytes, more than the 67108864 a sound may be"}};
	scratch.Put("text.wav", "not a sound");
	scratch.Put("not-wave.wav", "RIFF"s + le32(4) + "AVI ");
	scratch.Put("claims-more.wav", "RIFF"s + le32(1000) + "WAVE" + format);
	scratch.Put("last-cut.wav", wave(format + "abc"));
	scratch.Put("chunk-past.wav", wave(format + "data" + le32(64) + "abcd"));
	scratch.Put("no-data.wav", wave(format));
	scratch.Put("short-format.wav", wave("fmt "s + le32(2) + "ab" + "data" + le32(0)));
	scratch.Put(
	    "marks-past.wav",
	    wave(format + "cue " + le32(28) + le32(2) + std::string(24, '\0') + "data" + le32(0)));
	scratch.Put("cut-metadata.flac", "fLaC\0\0"s);
	scratch.Put("no-stream-info.flac", "fLaC\x81\0\0\x04"s + "abcd");
	scratch.Put("block-past.flac", "fLaC\0\0\0\x22"s + std::string(34, '\0') + "\x84\0\x10\0"s);
	scratch.Put("short-tag.mp3", "ID3\x04"s);
	scratch.Put("tag-size.mp3", "ID3\x04\0\0\x80\0\0\0"s);
	scratch.Put("tag-past.mp3", "ID3\x04\0\0\0\0\x7f\x7f"s);
	scratch.Put("bad-frame.mp3", "\xff\xfb\xf0\0"s);
	scratch.Put("cut.ogg", first.substr(0, 40));
	scratch.Put("opus.ogg", page(7, none, "OpusHead" + std::string(22, '\0')));
	scratch.Put("other.ogg", page(7, none, "\x80theora" + std::string(23, '\0')));
	scratch.Put("no-channels.ogg", vorbis('\0', 48000, '\xb8'));
	scratch.Put("slow.ogg", vorbis('\x02', 1, '\xb8'));
	scratch.Put("blocks.ogg", vorbis('\x02', 48000, '\x8b'));
	scratch.Put("two.ogg", first + page(8, none, "a"));
	scratch.Put("claims-more.ogg", first + page(7, le32(1000000) + le32(0), "a"));
	scratch.Put("claims-most.ogg", first + page(7, "\xfe" + std::string(7, '\xff'), "a"));
	scratch.Put(
	    "long.ogg",
	    first + std::string(std::size_t{1024} * 1024, '\0') + page(7, le32(700000000) + le32(0), "a"));
	scratch.Put("large.wav", "RIFF"s + std::string(std::size_t{64} * 1024 * 1024, '\0'));

	// A megabyte of samples with no format chunk: the walk reads its chunk's header, not the samples.
	const std::size_t samples = std::size_t{1024} * 1024;
	scratch.Put(
	    "no-format.wav",
	    wave("data"s + le32(static_cast<std::uint32_t>(samples)) + std::string(samples, '\0')));

	Test::LogCapture capture{"audio"};
	AudioSystem audio(scratch.Files(), NoDevice());
	for (const auto &[path, problem] : refused)
	{
		CAPTURE(path);
		capture.Clear();
		CHECK(audio.PlayFlat(path, Bus::Ui) == Audio::SourceHandle{});
		const std::string refusal = std::format("'{}' is refused: {}", path, problem);
		const std::vector<std::string> said = capture.Messages();
		CHECK_MESSAGE(std::ranges::find(said, refusal) != said.end(), refusal);
	}
	const std::uint64_t before = scratch.Files().BytesRead();
	CHECK(audio.PlayFlat("no-format.wav", Bus::Ui) == Audio::SourceHandle{});
	CHECK(scratch.Files().BytesRead() - before < samples);
	CHECK(audio.Counters().failed == refused.size() + 1);
}


TEST_CASE(
    "Audio: the sounds with words are the lines and those given a caption, where and how far they are")
{
	Scratch scratch;

	// A second of silence, and a file with marks at half of one, a quarter of one and its start.
	scratch.Put("voice/plain.wav", LevelWav(0.1f));
	std::string marked = LevelWav(0.1f);
	std::string marks = LittleEndian(3, 4);
	for (const std::uint32_t frame : {12000u, 6000u, 0u})
		marks += LittleEndian(1, 4) + LittleEndian(0, 4) + "data" + LittleEndian(0, 4) +
		         LittleEndian(0, 4) + LittleEndian(frame, 4);
	marked += "cue " + LittleEndian(static_cast<std::uint32_t>(marks.size()), 4) + marks;
	marked.replace(4, 4, LittleEndian(static_cast<std::uint32_t>(marked.size() - 8), 4));
	scratch.Put("voice/marked.wav", marked);

	AudioSystem audio(scratch.Files(), NoDevice());
	const Audio::Falloff near{.minDistance = 1.0f, .maxDistance = 1000.0f, .rolloff = 1.0f};
	audio.PlayFlat(kDocked, Bus::Effects);
	audio.PlayFlat("voice/plain.wav", Bus::Voice, true);
	CHECK(audio.Worded().empty());

	const Audio::SourceHandle line =
	    audio.Play("voice/marked.wav", Bus::Voice, {0.0, 0.0, -5.0}, false, near);
	const Audio::SourceHandle hum = audio.PlayFlat(kDocked, Bus::Effects, true);
	audio.SetWords(hum, {"sounds.hum", {}});
	audio.SetWords(line, {{}, "speakers.guide"});
	MixPeaks(audio, 0.2);
	std::vector<Audio::WordedSound> worded = audio.Worded();
	REQUIRE(worded.size() == 2);
	CHECK(worded[0].source == line);
	CHECK(worded[0].path == "voice/marked.wav");
	CHECK(worded[0].pWords->speaker == "speakers.guide");
	CHECK(worded[0].at == doctest::Approx(0.2));
	CHECK(worded[0].length == doctest::Approx(0.5));
	CHECK(
	    std::vector<double>(worded[0].marks.begin(), worded[0].marks.end()) ==
	    std::vector<double>{0.125, 0.25});
	CHECK(worded[0].position == glm::dvec3{0.0, 0.0, -5.0});
	CHECK(worded[1].pWords->caption == "sounds.hum");
	CHECK(worded[1].loops);
	CHECK_FALSE(worded[1].position);

	// Muted by the player it is said all the same; too far off to be heard, it is not.
	audio.SetBusVolume(Bus::Voice, 0.0f);
	CHECK(audio.CanBeHeard(line));
	audio.SetPosition(line, {0.0, 0.0, -200.0});
	CHECK_FALSE(audio.CanBeHeard(line));
	CHECK(audio.Worded().size() == 1);
	audio.Stop(hum);
	CHECK(audio.Worded().empty());
	CHECK_FALSE(audio.CanBeHeard(hum));
}


TEST_CASE("Audio: an event sound's caption goes with it, and changes nothing of how it sounds")
{
	const auto peaks = [](const char *caption)
	{
		Scratch scratch;
		scratch.Put(
		    "defs/sounds/clamp.yaml",
		    std::format("version: 1\ncue: clamp.closed\nsounds: [{}]\n{}", kDocked, caption));
		scratch.Put(
		    "defs/sounds/hum.yaml",
		    std::format("version: 1\nloop: true\nall: [room]\nsounds: [{}]\n{}", kDocked, caption));
		Hall hall{scratch};
		Cues::HoldTag(hall.scene, entt::null, "room");
		hall.Hear({.name = "clamp.closed"});
		hall.sounds.UpdateLoops(hall.scene, hall.audio);
		const std::vector<Audio::WordedSound> worded = hall.audio.Worded();
		if (*caption == '\0')
			CHECK(worded.empty());
		else
		{
			REQUIRE(worded.size() == 2);
			CHECK(worded[0].pWords->caption == "sounds.clamp");
			CHECK(worded[0].pWords->speaker == "Tower");
			CHECK(worded[1].pWords->caption == "sounds.clamp");
		}
		return MixHash(hall.audio, 1.0);
	};
	CHECK(peaks("caption: sounds.clamp\nspeaker: Tower\n") == peaks(""));
}


TEST_CASE("Audio: a sound longer than a read is decoded as it was read whole, across its loop")
{
	Scratch scratch;
	AudioSystem audio(scratch.Files(), NoDevice());

	// 103 KiB of WAV decoded whole, then 1.2 MB of FLAC streamed, read again from its start at 32 s.
	audio.PlayFlat(kDocked, Bus::Effects);
	const std::uint64_t effect = MixHash(audio, 1.2);
	audio.PlayMusic(kMusic);
	const std::uint64_t music = MixHash(audio, 34.0);

	// The output of the files read whole, before they were read in ranges (2026-12-02).
	CHECK(effect == 0x0ce6749bbfed9725ULL);
	CHECK(music == 0xa3ef13b9ca104925ULL);
	CHECK(audio.Problems() == 0);
}


TEST_CASE("Audio: music whose file changes as it streams ends there, the failed read logged")
{
	Scratch scratch;
	const std::string whole =
	    Core::ReadTextFile(std::filesystem::path(JETTISON_TEST_CONTENT_DIR) / "audio" / kMusic);
	scratch.Put("changing.flac", whole);
	AudioSystem audio(scratch.Files(), NoDevice());
	const Audio::SourceHandle music = audio.PlayMusic("changing.flac", false);
	REQUIRE(music != Audio::SourceHandle{});
	CHECK(MixPeaks(audio, 2.0).Both() > 0.05f);
	CHECK(audio.Problems() == 0);

	// Cut short as it plays, it plays no further than the read-ahead it holds.
	std::vector<std::string> said;
	{
		const Test::LogCapture capture{"audio"};
		scratch.Put("changing.flac", whole.substr(0, whole.size() / 2));
		MixPeaks(audio, 34.0);
		said = capture.Messages();
	}
	CHECK_FALSE(audio.IsPlaying(music));
	const std::string failed = "'changing.flac' cannot be read: 'changing.flac' changed as it was read";
	CHECK(std::ranges::find(said, failed) != said.end());
	CHECK(audio.Problems() == 1);
}


TEST_CASE("Audio: music whose file is removed as it streams is counted as a problem")
{
	Scratch scratch;
	const std::string whole =
	    Core::ReadTextFile(std::filesystem::path(JETTISON_TEST_CONTENT_DIR) / "audio" / kMusic);
	scratch.Put("vanishing.flac", whole);
	AudioSystem audio(scratch.Files(), NoDevice());
	const Audio::SourceHandle music = audio.PlayMusic("vanishing.flac", false);
	REQUIRE(music != Audio::SourceHandle{});
	CHECK(MixPeaks(audio, 2.0).Both() > 0.05f);
	CHECK(audio.Problems() == 0);

	std::filesystem::remove(scratch.Path("vanishing.flac"));
	MixPeaks(audio, 34.0);
	CHECK_FALSE(audio.IsPlaying(music));
	CHECK(audio.Problems() == 1);
}


TEST_CASE("Audio: music from a pack removed as it streams plays on, as the file system reads it still")
{
	Scratch scratch;
	Vfs::WritePack(
	    std::filesystem::path(JETTISON_TEST_CONTENT_DIR) / "audio", scratch.Path("sounds.pack"));
	Vfs::FileSystem packed;
	packed.AddMount({"sounds", scratch.Path("sounds.pack"), false});
	AudioSystem audio(packed, NoDevice());
	const Audio::SourceHandle music = audio.PlayMusic(kMusic, false);
	REQUIRE(music != Audio::SourceHandle{});
	CHECK(MixPeaks(audio, 2.0).Both() > 0.05f);

	// The pack's file stays open, and Refresh keeps it: a removal is no change to the files.
	std::filesystem::remove(scratch.Path("sounds.pack"));
	packed.Refresh();
	CHECK(MixPeaks(audio, 10.0).Both() > 0.05f);
	CHECK(audio.IsPlaying(music));
	CHECK(audio.Problems() == 0);
}


TEST_CASE("Audio: a log sink that throws as a file fails loses the line, not the count or the mix")
{
	Scratch scratch;
	scratch.Put(
	    "vanishing.flac",
	    Core::ReadTextFile(std::filesystem::path(JETTISON_TEST_CONTENT_DIR) / "audio" / kMusic));
	scratch.Put("text.wav", "not a sound");
	std::optional<AudioSystem> audio{std::in_place, scratch.Files(), NoDevice()};
	const Audio::SourceHandle music = audio->PlayMusic("vanishing.flac", false);
	REQUIRE(music != Audio::SourceHandle{});
	CHECK(MixPeaks(*audio, 2.0).Both() > 0.05f);

	// The sink throws for the read that fails and for the file refused as it opens.
	int thrown = 0;
	const Core::LogCallbackId throwing = Core::AddLogCallback(
	    [&thrown](const Core::LogRecord &record)
	    {
		    if (record.message.find("cannot be read") != std::string_view::npos ||
		        record.message.find("is refused") != std::string_view::npos)
		    {
			    ++thrown;
			    throw std::runtime_error("a sink that throws");
		    }
	    });
	std::filesystem::remove(scratch.Path("vanishing.flac"));
	CHECK_NOTHROW(MixPeaks(*audio, 34.0));
	CHECK_NOTHROW(CHECK(audio->PlayFlat("text.wav", Bus::Ui) == Audio::SourceHandle{}));
	CHECK_FALSE(audio->IsPlaying(music));

	// The read is one problem, and its warning one line, whatever miniaudio's retries; the refusal is
	// a sound that failed, and miniaudio's warning that it did not load.
	CHECK(thrown == 2);
	CHECK(audio->Counters().failed == 1);
	CHECK(audio->Problems() == 3);
	CHECK_NOTHROW(audio.reset());
	Core::RemoveLogCallback(throwing);
}


TEST_CASE("Audio: a sound compressed in an older pack is read whole once, not inflated per refill")
{
	// Five seconds of silent 16-bit stereo at 48 kHz, which compresses to almost nothing: packed with
	// no stored suffixes, as an older pack was, it is compressed.
	Scratch scratch;
	constexpr std::uint32_t kData = 48000 * 4 * 5;
	const std::string wav = "RIFF" + LittleEndian(36 + kData, 4) + "WAVE" + "fmt " +
	                        LittleEndian(16, 4) + LittleEndian(1, 2) + LittleEndian(2, 2) +
	                        LittleEndian(48000, 4) + LittleEndian(48000 * 4, 4) + LittleEndian(4, 2) +
	                        LittleEndian(16, 2) + "data" + LittleEndian(kData, 4) +
	                        std::string(kData, '\0');
	scratch.Put("older/quiet.wav", wav);
	Vfs::PackOptions options;
	options.storedSuffixes.clear();
	REQUIRE(Vfs::WritePack(scratch.Path("older"), scratch.Path("older.pack"), options).compressed == 1);
	Vfs::FileSystem packed;
	packed.AddMount({"older", scratch.Path("older.pack"), false});

	AudioSystem audio(packed, NoDevice());
	const std::uint64_t before = packed.BytesRead();
	REQUIRE(audio.PlayMusic("quiet.wav", false) != Audio::SourceHandle{});
	MixPeaks(audio, 0.1);
	CHECK(packed.BytesRead() - before == wav.size());
	MixPeaks(audio, 5.5);
	CHECK(packed.BytesRead() - before == wav.size());
	CHECK(audio.Problems() == 0);
}


TEST_CASE("Audio: a start-up that fails releases all it made, and can be tried again")
{
	Scratch scratch;
	Heap heap;
	Audio::MiniaudioAllocator() = {&heap, Heap::Allocate, Heap::Reallocate, Heap::Release};
	struct Restore
	{
		~Restore()
		{
			Audio::MiniaudioAllocator() = {};
		}
	} restore;
	// With a rule, whose node the buses play into.
	const Audio::AudioOptions options{
	    .output = Audio::Output::None, .duckRules = {{.lower = {Bus::Music}}}};
	{
		const AudioSystem audio(scratch.Files(), options);
	}
	const std::size_t made = heap.made;
	REQUIRE(made > 0);
	CHECK(heap.blocks.empty());

	// Every allocation from the nth on fails, for each n a start-up reaches: each stage fails in
	// turn, each bus among them with the ones before it made.
	std::size_t busFailures = 0;
	for (std::size_t failFrom = 0; failFrom < made; ++failFrom)
	{
		CAPTURE(failFrom);
		heap = {.failFrom = failFrom, .blocks = {}};
		try
		{
			const AudioSystem audio(scratch.Files(), options);
		}
		catch (const std::runtime_error &error)
		{
			busFailures += std::string_view{error.what()}.starts_with("Audio: a bus:") ? 1 : 0;
		}
		CHECK(heap.blocks.empty());
	}
	CHECK(busFailures >= Audio::kBuses.size());

	// Given memory again, it starts and plays.
	Audio::MiniaudioAllocator() = {};
	AudioSystem audio(scratch.Files(), NoDevice());
	audio.PlayFlat(kFilled, Bus::Ui);
	CHECK(MixPeaks(audio, 0.5).Both() > 0.3f);
}

namespace
{
// An MP3 with no Xing or Info frame has no frame count, so its length is found by reading every frame.
// Silent MPEG-1 layer III frames at 128 kbit/s and 44.1 kHz with no padding, 417 bytes each: 52 s,
// 834 KB.
std::string UntaggedMp3()
{
	using namespace std::string_literals;
	std::string frame = "\xff\xfb\x90\x00"s;
	frame.resize(417, '\0');
	std::string mp3;
	for (int index = 0; index < 2000; ++index)
		mp3 += frame;
	return mp3;
}
} // namespace


TEST_CASE("Audio: music is read as it plays, not scanned for its length as it starts")
{
	const std::string mp3 = UntaggedMp3();
	Scratch scratch;
	scratch.Put("untagged.mp3", mp3);

	AudioSystem audio(scratch.Files(), NoDevice());
	const std::uint64_t before = scratch.Files().BytesRead();
	const Audio::SourceHandle music = audio.PlayMusic("untagged.mp3", false);
	REQUIRE(music != Audio::SourceHandle{});
	CHECK(scratch.Files().BytesRead() - before < mp3.size() / 4);
	MixPeaks(audio, 1.0);
	CHECK(audio.IsPlaying(music));
	CHECK(audio.Problems() == 0);
}

// The piece after the one playing is opened as that one starts, its length found where miniaudio's
// jobs run (here in Mix), so the update that starts it reads only what is already open.
TEST_CASE("Audio: a playlist's next piece is opened ahead, its length found before its turn")
{
	const std::string mp3 = UntaggedMp3();
	Scratch scratch;
	scratch.Put("untagged.mp3", mp3);
	AudioSystem audio(scratch.Files(), NoDevice());
	audio.PlayPlaylist({kDocked, "untagged.mp3"}, 0.12f);
	const Audio::SourceHandle docked = audio.Music();
	MixPeaks(audio, 0.9);
	std::vector<float> buffer(static_cast<std::size_t>(0.1 * kRate) * 2);
	REQUIRE(audio.Mix(buffer) * 2 == buffer.size());

	const std::uint64_t before = scratch.Files().BytesRead();
	audio.Update();
	CHECK(scratch.Files().BytesRead() - before < mp3.size() / 4);
	const Audio::SourceHandle untagged = audio.Music();
	REQUIRE(untagged != Audio::SourceHandle{});
	CHECK(untagged != docked);
	MixPeaks(audio, 0.5);
	CHECK(audio.IsPlaying(untagged));
	CHECK(audio.Problems() == 0);
}


TEST_CASE("Audio: a sound plays from a pack as it does from a directory")
{
	Scratch scratch;
	Vfs::WritePack(
	    std::filesystem::path(JETTISON_TEST_CONTENT_DIR) / "audio", scratch.Path("sounds.pack"));
	Vfs::FileSystem packed;
	packed.AddMount({"sounds", scratch.Path("sounds.pack"), false});
	const auto heard = [](const Vfs::FileSystem &files)
	{
		AudioSystem audio(files, NoDevice());
		audio.PlayFlat(kFilled, Bus::Ui);
		audio.PlayFlat(kDocked, Bus::Effects);
		audio.PlayMusic(kMusic);
		const std::uint64_t hash = MixHash(audio, 3.0);
		CHECK(audio.Problems() == 0);
		return hash;
	};
	CHECK(heard(packed) == heard(scratch.Files()));
}


TEST_CASE(
    "Audio: a sound cut short or with bytes changed is refused or plays, and reads nothing past it")
{
	Scratch scratch;
	const auto read = [](const char *path, std::size_t most)
	{
		std::string bytes =
		    Core::ReadTextFile(std::filesystem::path(JETTISON_TEST_CONTENT_DIR) / "audio" / path);
		bytes.resize(std::min(bytes.size(), most));
		return bytes;
	};

	// The effect whole, and the head of the music, whose frames are all alike to a decoder.
	const std::array<std::pair<std::string, std::string>, 3> sounds{
	    std::pair{std::string{".wav"}, read(kFilled, std::string::npos)},
	    std::pair{std::string{".ogg"}, read("effects/docked.ogg", std::string::npos)},
	    std::pair{std::string{".flac"}, read(kMusic, std::size_t{64} * 1024)}};
	AudioSystem audio(scratch.Files(), NoDevice());
	std::vector<float> buffer(std::size_t{2} * 2400);
	std::size_t played = 0;
	std::size_t copy = 0;
	const auto play = [&](const std::string &bytes, const std::string &extension)
	{
		const std::string path = "malformed-" + std::to_string(copy++) + extension;
		scratch.Put(path, bytes);
		const Audio::SourceHandle source = audio.PlayFlat(path, Bus::Ui);
		if (source == Audio::SourceHandle{})
			return;
		++played;
		audio.Mix(buffer);
		audio.Stop(source);
		audio.Update();
	};
	for (const auto &[extension, whole] : sounds)
	{
		REQUIRE(!whole.empty());
		for (std::size_t length = 0; length < whole.size(); length += 1 + length / 4)
			play(whole.substr(0, length), extension);
		for (std::size_t at = 0; at < whole.size(); at += 1 + at / 2)
		{
			std::string changed = whole;
			changed[at] = static_cast<char>(changed[at] ^ 0x5a);
			play(changed, extension);
		}
	}
	CHECK(played >= 3);
}


TEST_CASE("Audio: Mix is refused with a device, which mixes on its own")
{
	Scratch scratch;

	// The null backend is a device that plays to nowhere, at the pace a sound card would.
	AudioSystem audio(scratch.Files(), {.output = Audio::Output::Null});
	std::vector<float> buffer(64);
	CHECK_THROWS_AS(audio.Mix(buffer), std::logic_error);

	// Nor can a fade be read while the mix thread writes it.
	CHECK_THROWS_AS(audio.FadeVolume({}), std::logic_error);
}


TEST_CASE("Audio: the listener moves and rolls as the device mixes, which never reads it")
{
	// The device's thread mixes the looping sound throughout, while this one moves and rolls the
	// listener each frame: run under ThreadSanitizer (the clang-tsan preset), a write the mix reads
	// is a reported race.
	Scratch scratch;
	AudioSystem audio(scratch.Files(), {.output = Audio::Output::Null});
	const Audio::SourceHandle source = audio.Play(kDocked, Bus::Effects, {10.0, 0.0, 0.0}, true);
	REQUIRE(source != Audio::SourceHandle{});
	for (int frame = 0; frame < 100; ++frame)
	{
		audio.SetListener(
		    {0.0, 0.0, 0.01 * frame}, glm::angleAxis(0.1 * frame, glm::dvec3{0.0, 0.0, -1.0}));
		audio.Update();
		std::this_thread::sleep_for(std::chrono::milliseconds(2));
	}
	CHECK(audio.IsPlaying(source));
	CHECK(audio.Problems() == 0);
}

TEST_CASE("Audio: an event plays the sounds its definitions map it to, placed at the entity named")
{
	Scratch scratch;
	scratch.Put(
	    "defs/sounds/docked.yaml",
	    "version: 1\ncue: event.AudioTests.Docked\nsounds: [effects/docked.wav]\n"
	    "bus: effects\nat: station\nminDistance: 10\n");
	scratch.Put(
	    "defs/sounds/docked-chime.yaml", "version: 1\ncue: event.AudioTests.Docked\nsounds: "
	                                     "[ui/trade-filled.wav]\nbus: ui\nvolume: 0.5\n");
	Hall hall{scratch};
	CHECK(hall.sounds.CueNames() == std::vector<std::string>{"event.AudioTests.Docked"});
	CHECK(hall.sounds.Sounds() == 2);
	entt::registry world;
	const entt::entity ship = world.create();
	const entt::entity station = world.create();
	std::vector<entt::entity> asked;
	hall.positionOf = [&](entt::entity entity) -> std::optional<glm::dvec3>
	{
		asked.push_back(entity);
		if (entity == station)
			return glm::dvec3{10.0, 0.0, 0.0};
		return std::nullopt;
	};

	CHECK(hall.Hear(EventOf(TestDocked{ship, station, 1})) == 2);
	CHECK(asked == std::vector{station});
	CHECK(hall.audio.Counters().started[static_cast<std::size_t>(Bus::Effects)] == 1);
	CHECK(hall.audio.Counters().started[static_cast<std::size_t>(Bus::Ui)] == 1);

	// The docked sound is at the station, on the listener's right; the chime is flat, in both ears.
	const Peaks heard = MixPeaks(hall.audio, 1.2);
	CHECK(heard.right > 1.5f * heard.left);

	// An event no definition names plays nothing; one whose entity presentation cannot place plays
	// flat, in both ears alike.
	CHECK(hall.Hear(EventOf(TestUnheard{})) == 0);
	CHECK(hall.Hear(EventOf(TestDocked{ship, ship, 2})) == 2);
	const Peaks flat = MixPeaks(hall.audio, 1.2);
	CHECK(flat.left == doctest::Approx(flat.right).epsilon(0.01));
	CHECK(hall.audio.Problems() == 0);
}


TEST_CASE("Audio: a cue's sound is the mixer's own to the bit, placed or flat, whoever sent it")
{
	Scratch scratch;
	scratch.Put(
	    "defs/sounds/docked.yaml",
	    "version: 1\ncue: event.AudioTests.Docked\nsounds: [effects/docked.wav]\n"
	    "at: station\nminDistance: 10\n");
	scratch.Put(
	    "defs/sounds/docked-chime.yaml",
	    "version: 1\ncue: event.AudioTests.Docked\nsounds: [ui/trade-filled.wav]\n"
	    "bus: ui\nvolume: 0.5\n");
	scratch.Put(
	    "defs/sounds/clamp.yaml",
	    "version: 1\ncue: clamp.closed\nsounds: [effects/docked.wav]\nminDistance: 10\n");
	const Audio::Falloff falloff{.minDistance = 10.0f};
	const auto mixed = [&](auto &&play)
	{
		Hall hall{scratch};
		hall.positionOf = [](entt::entity) { return glm::dvec3{10.0, 0.0, 0.0}; };
		play(hall);
		return MixHash(hall.audio, 1.2);
	};
	CHECK(
	    mixed([&](Hall &hall)
	          { hall.Hear(EventOf(TestDocked{entt::entity{1}, entt::entity{2}, 1})); }) ==
	    mixed(
	        [&](Hall &hall)
	        {
		        hall.audio.Play(kDocked, Bus::Effects, {10.0, 0.0, 0.0}, false, falloff);
		        hall.audio.PlayFlat(kFilled, Bus::Ui, false, 0.5f);
	        }));

	// From the entity whose clip it is, from a place given, and from neither, as a sequence's.
	const std::uint64_t placed = mixed(
	    [&](Hall &hall) { hall.audio.Play(kDocked, Bus::Effects, {-10.0, 0.0, 0.0}, false, falloff); });
	CHECK(
	    mixed([](Hall &hall)
	          { hall.Hear({.name = "clamp.closed", .entity = hall.Place({-10.0, 0.0, 0.0})}); }) ==
	    placed);
	CHECK(
	    mixed([](Hall &hall)
	          { hall.Hear({.name = "clamp.closed", .place = glm::dvec3{-10.0, 0.0, 0.0}}); }) ==
	    placed);
	CHECK(
	    mixed([](Hall &hall) { hall.Hear({.name = "clamp.closed"}); }) ==
	    mixed([](Hall &hall) { hall.audio.PlayFlat(kDocked, Bus::Effects); }));
}


TEST_CASE("Audio: an event sound naming what does not exist is refused, naming the definition")
{
	const auto refusal = [](const std::string &contents)
	{
		Scratch scratch;
		scratch.Put("defs/sounds/bad.yaml", "version: 1\n" + contents);
		try
		{
			Hall::Load(scratch);
		}
		catch (const std::runtime_error &error)
		{
			CHECK(Test::Contains(error.what(), "defs/sounds/bad"));
			return std::string(error.what());
		}
		return std::string();
	};
	const std::vector<std::pair<std::string, std::string>> cases{
	    {"cue: event.AudioTests.Dockd\nsounds: [a.wav]", "no event type AudioTests.Dockd"},
	    {"cue: event.AudioTest\nsounds: [a.wav]", "no event type AudioTest is"},
	    {"cue: event.AudioTests\nsounds: [a.wav]\nat: station", "no event type AudioTests is"},
	    {"cue: event.AudioTests.Docked\nsounds: [a.wav]\nat: port", "no entity field port"},
	    {"cue: event.AudioTests.Docked\nsounds: [a.wav]\nat: count", "no entity field count"},
	    {"sounds: [a.wav]", "is one of them"},
	    {"cue: foot\nloop: true\nall: [body]\nsounds: [a.wav]", "is one of them"},
	    {"cue: foot", "names no sound file"},
	    {"cue: foot\nsounds: [a.wav, '']", "names no sound file"},
	    {"cue: foot.\nsounds: [a.wav]", "'foot.' is not a cue's name"},
	    {"cue: foot\nnone: [room..hangar]\nsounds: [a.wav]", "'room..hangar' is not a tag"},
	    {"cue: foot\nswell: {full: 2}\nsounds: [a.wav]", "swells"},
	    {"cue: foot\nswell: {by: speed, full: 0}\nsounds: [a.wav]", "above 0"},
	    {"cue: foot\nswell: {by: speed, least: 2}\nsounds: [a.wav]", "from 0 to 1"},
	    {"loop: true\nnone: [body]\nsounds: [a.wav]", "no tag to hold"},
	    {"loop: true\nall: [body]\nmatch: {surface: mud}\nsounds: [a.wav]", "only a cue has"}};
	for (const auto &[contents, expected] : cases)
	{
		CAPTURE(contents);
		CHECK(refusal(contents).find(expected) != std::string::npos);
	}

	// Every event of a module, by the name above them.
	CHECK(refusal("cue: event.AudioTests\nsounds: [a.wav]").empty());
}


TEST_CASE("Audio: a cue sounds one way or another by the tags its entity and the world hold")
{
	Scratch scratch;
	for (const float level : {0.2f, 0.4f})
		scratch.Put(std::format("{}.wav", level), LevelWav(level));
	scratch.Put(
	    "defs/sounds/landed-hangar.yaml",
	    "version: 1\ncue: dock.landed\nall: [room.hangar]\nnone: [ship.silent]\nsounds: [0.4.wav]\n");
	scratch.Put(
	    "defs/sounds/landed.yaml",
	    "version: 1\ncue: dock.landed\nnone: [room.hangar]\nsounds: [0.2.wav]\n");
	Hall hall{scratch};
	const entt::entity ship = hall.scene.create();
	const auto level = [&]
	{
		hall.Hear({.name = "dock.landed", .entity = ship});
		return MixPeaks(hall.audio, 0.6).left;
	};
	CHECK(level() == doctest::Approx(0.2).epsilon(0.01));
	Cues::HoldTag(hall.scene, entt::null, "room.hangar");
	CHECK(level() == doctest::Approx(0.4).epsilon(0.01));
	Cues::HoldTag(hall.scene, ship, "ship.silent");
	CHECK(level() == 0.0f);
}


TEST_CASE("Audio: a sound that asks for a value is in place of the common one, and swells by another")
{
	Scratch scratch;
	for (const float level : {0.2f, 0.4f})
		scratch.Put(std::format("{}.wav", level), LevelWav(level));
	scratch.Put("defs/sounds/step.yaml", "version: 1\ncue: foot\nsounds: [0.2.wav]\n");
	scratch.Put(
	    "defs/sounds/step-gravel.yaml",
	    "version: 1\ncue: foot\nmatch: {surface: gravel}\nsounds: [0.4.wav]\n"
	    "swell: {by: speed, least: 0.5, full: 4}\n");
	Hall hall{scratch};
	const auto level = [&](std::string_view surface, std::optional<double> speed = {})
	{
		Cues::Cue cue{.name = "foot.left"};
		cue.Add("surface", surface);
		if (speed)
			cue.Add("speed", *speed);
		CHECK(hall.Hear(cue) == 1);
		return MixPeaks(hall.audio, 0.6).left;
	};
	CHECK(level("gravel") == doctest::Approx(0.4).epsilon(0.01));
	CHECK(level("mud") == doctest::Approx(0.2).epsilon(0.01));
	CHECK(level("gravel", 0.0) == doctest::Approx(0.2).epsilon(0.01));
	CHECK(level("gravel", 2.0) == doctest::Approx(0.3).epsilon(0.01));
	CHECK(level("gravel", 9.0) == doctest::Approx(0.4).epsilon(0.01));
	CHECK(level("mud", 0.0) == doctest::Approx(0.2).epsilon(0.01));
}


TEST_CASE("Audio: of a sound's files each is played and none twice running, the same every run")
{
	Scratch scratch;
	for (const float level : {0.1f, 0.2f, 0.3f})
		scratch.Put(std::format("{}.wav", level), LevelWav(level));
	scratch.Put(
	    "defs/sounds/step.yaml", "version: 1\ncue: foot\nsounds: [0.1.wav, 0.2.wav, 0.3.wav]\n");

	// A walk of a minute, two steps a second, each heard out.
	const auto walk = [&]
	{
		Hall hall{scratch};
		std::vector<long> taken;
		for (int step = 0; step < 120; ++step)
		{
			hall.Hear({.name = step % 2 == 0 ? "foot.left" : "foot.right"});
			taken.push_back(std::lround(MixPeaks(hall.audio, 0.6).left * 10.0f));
		}
		return taken;
	};
	const std::vector<long> first = walk();
	CHECK(std::ranges::adjacent_find(first) == first.end());
	for (const long level : {1L, 2L, 3L})
		CHECK(std::ranges::count(first, level) > 20);
	CHECK(walk() == first);
}


TEST_CASE("Audio: a loop plays from what holds its tag while it is held, and flat for the world's")
{
	Scratch scratch;
	scratch.Put("hum.wav", LevelWav(0.4f));
	scratch.Put(
	    "defs/sounds/engine.yaml",
	    "version: 1\nloop: true\nall: [engine]\nnone: [world.paused]\nsounds: [hum.wav]\n"
	    "minDistance: 10\n");
	Hall hall{scratch};
	CHECK(hall.sounds.CueNames().empty());
	CHECK(hall.sounds.Sounds() == 1);
	const auto heard = [&]
	{
		hall.sounds.UpdateLoops(hall.scene, hall.audio);
		hall.audio.Update();
		return MixPeaks(hall.audio, 1.2);
	};
	CHECK(heard().Both() == 0.0f);

	// Longer than its half second, on the ship's side, and following it to the other.
	const entt::entity ship = hall.Place({10.0, 0.0, 0.0});
	hall.Place({0.0, 0.0, 0.0});
	Cues::HoldTag(hall.scene, ship, "engine.idle");
	Peaks peaks = heard();
	CHECK(peaks.right > 1.5f * peaks.left);
	CHECK(hall.audio.Playing() == 1);
	hall.scene.get<Scene::WorldTransformComponent>(ship).matrix[3].x = -10.0;
	heard();
	peaks = heard();
	CHECK(peaks.left > 1.5f * peaks.right);

	// Stopped by the world's tag, started again without it, and stopped as its own is let go.
	Cues::HoldTag(hall.scene, entt::null, "world.paused");
	heard();
	CHECK(hall.audio.Playing() == 0);
	Cues::ReleaseTag(hall.scene, entt::null, "world.paused");
	CHECK(heard().left > 0.0f);
	Cues::ReleaseTag(hall.scene, ship, "engine.idle");
	heard();
	CHECK(heard().Both() == 0.0f);
	CHECK(hall.audio.Playing() == 0);

	// And with its entity; the world's own is heard alike in both ears.
	Cues::HoldTag(hall.scene, ship, "engine");
	heard();
	hall.scene.destroy(ship);
	heard();
	CHECK(hall.audio.Playing() == 0);
	Cues::HoldTag(hall.scene, entt::null, "engine");
	peaks = heard();
	CHECK(peaks.left > 0.0f);
	CHECK(peaks.left == doctest::Approx(peaks.right).epsilon(0.01));
	CHECK(hall.audio.Playing() == 1);
	CHECK(hall.audio.Counters().started[static_cast<std::size_t>(Bus::Effects)] == 4);
	CHECK(hall.audio.Problems() == 0);
}


TEST_CASE("Audio: a presentation entity's sound starts again as its bus or its falloff changes")
{
	Scratch scratch;
	AudioSystem audio(scratch.Files(), NoDevice());
	audio.SetBusVolume(Bus::Ui, 0.0f);
	Audio::SoundSources sources;
	entt::registry registry;
	const entt::entity station = registry.create();
	registry.emplace<Scene::WorldTransformComponent>(station).matrix[3] =
	    glm::dvec4{100.0, 0.0, 0.0, 1.0};
	auto &sound = registry.emplace<Audio::SoundComponent>(station, SoundOf(kDocked));
	const auto started = [&](Bus bus)
	{ return audio.Counters().started[static_cast<std::size_t>(bus)]; };
	const auto peak = [&]
	{
		sources.Update(registry, audio);

		// Past what the mixer had pulled from the sound before.
		MixPeaks(audio, 0.05);
		return MixPeaks(audio, 1.1).Both();
	};
	const float near = peak();
	CHECK(near > 0.1f);

	sound.falloff.minDistance = 1.0f;
	CHECK(peak() < near * 0.1f);
	sound.falloff = {};
	sound.bus = Bus::Ui;
	CHECK(peak() == 0.0f);
	CHECK(started(Bus::Effects) == 2);
	CHECK(started(Bus::Ui) == 1);
	CHECK(audio.Playing() == 1);

	// Its volume is followed, not started again for.
	sound.volume = 0.5f;
	peak();
	CHECK(started(Bus::Ui) == 1);

	// One that cannot be played is tried once, and again as its bus changes.
	sound.sound = "effects/missing.wav";
	peak();
	peak();
	CHECK(audio.Counters().failed == 1);
}


TEST_CASE("Audio: a group's sounds stop as its tree is taken from the scene, and no others do")
{
	Scratch scratch;
	scratch.Put("groups/lamp.yaml", "version: 3\nentities: [{id: post}, {id: hum, parent: post}]\n");
	Jobs::IoWorker worker;
	Resource::ResourceManager resources{
	    scratch.Files(), worker, {.hotReload = false, .pollInterval = {}}};
	Scene::Scene scene{&resources};
	scene.LoadText("version: 3\nentities: [{id: kept, group: groups/lamp.yaml}]\n");
	const entt::entity lamp = scene.AddGroup("lamp", "groups/lamp.yaml");
	entt::registry &registry = scene.Registry();
	Scene::SceneUpdateSystem{}.Update(registry, 0.0f);
	AudioSystem audio(scratch.Files(), NoDevice());
	Audio::SoundSources sources;
	for (const char *id : {"kept/hum", "lamp/hum"})
	{
		Audio::SoundComponent hum = SoundOf(kDocked);
		hum.loop = true;
		registry.emplace<Audio::SoundComponent>(Scene::FindById(registry, id), std::move(hum));
	}
	sources.Update(registry, audio);
	CHECK(audio.Playing() == 2);
	scene.DestroyTree(lamp);
	sources.Update(registry, audio);
	CHECK(audio.Playing() == 1);
}


namespace
{
// A WAV of silence, mono and 16-bit at the mixer's rate.
std::string Silence(double seconds)
{
	const auto bytes = static_cast<std::uint32_t>(seconds * kRate) * 2;
	return "RIFF" + LittleEndian(36 + bytes, 4) + "WAVEfmt " + LittleEndian(16, 4) +
	       LittleEndian(1, 2) + LittleEndian(1, 2) + LittleEndian(48000, 4) + LittleEndian(96000, 4) +
	       LittleEndian(2, 2) + LittleEndian(16, 2) + "data" + LittleEndian(bytes, 4) +
	       std::string(bytes, '\0');
}


// A character with a control rig beside its model, whose clip, talk, raises the channel
// ctrl.CTRL_expressions.jawOpen from 0 to 1 over a second, so the channel's weight is the clip's time;
// run a frame at a time in the shell's order, the device mixing what each frame says it did.
struct Speaker
{
	static constexpr float kFrame = 1.0f / 60.0f;

	// The channel among the face's shapes, and the jaw among its nodes.
	static constexpr std::size_t kChannel = 2;
	static constexpr std::size_t kJaw = 2;

	Scratch scratch;
	Jobs::IoWorker worker;
	Resource::ResourceManager resources{
	    scratch.Files(), worker, {.hotReload = false, .pollInterval = {}}};
	Scene::Scene scene{&resources};
	Scene::SceneUpdateSystem update{&resources};
	AudioSystem audio{scratch.Files(), NoDevice()};
	Audio::SoundSources sources;
	entt::entity face{entt::null};


	Speaker()
	{
		scratch.Put("models/face.gltf", Animation::Fixture::ControlRigModel());
		scratch.Put("models/face.head.rig", Animation::Fixture::WriteControlRig());
		scratch.Put("animations/face.control.yaml", R"(version: 1
layers: [{name: speech, shapes: [ctrl.CTRL_expressions.jaw*]}]
rules: [{layer: speech, voice: true, fade: 0}]
)");
		scratch.Put("voice/talk.wav", Silence(1.0));
		scratch.Put("voice/no-clip.wav", Silence(0.2));
		Animation::RegisterRigLoader(resources);
		Animation::RegisterControlRigLoader(resources);
		Animation::RegisterControlFileLoader(resources);
		scene.LoadText(R"(version: 3
entities:
  - id: face
    mesh:
      model: models/face.gltf
    control: animations/face.control.yaml
)");
		face = Scene::FindById(scene.Registry(), "face");
		for (int pass = 0; pass < 2; ++pass)
		{
			update.Update(scene.Registry(), 0.0f);
			worker.WaitIdle();
			resources.Update();
		}
	}


	void Say(const char *sound)
	{
		Audio::SoundComponent line = SoundOf(sound);
		line.bus = Bus::Voice;
		line.loop = false;
		scene.Registry().emplace_or_replace<Audio::SoundComponent>(face, line);
	}


	void Frame(double mixed)
	{
		sources.UpdateSpeech(scene.Registry(), audio);
		update.Update(scene.Registry(), kFrame);
		sources.Update(scene.Registry(), audio);
		audio.Update();
		std::vector<float> output(2 * static_cast<std::size_t>(std::lround(mixed * kRate)));
		audio.Mix(output);
	}


	const Animation::Pose &Pose() const
	{
		return scene.Registry().get<Animation::SkeletonComponent>(face).pose;
	}


	bool Saying() const
	{
		return scene.Registry().all_of<Audio::SoundComponent>(face);
	}
};
} // namespace


TEST_CASE("Audio: a line's lip sync stays within a frame of its voice through a late start and a stall")
{
	Speaker speaker;
	speaker.Say("voice/talk.wav");
	double heard = 0.0;
	const auto run = [&](int frames, double mixed)
	{
		for (int frame = 0; frame < frames; ++frame)
		{
			speaker.Frame(mixed);
			heard += mixed;
			CAPTURE(heard);
			const float shown = speaker.Pose().weights[0][Speaker::kChannel];
			CHECK(std::abs(shown - heard) <= Speaker::kFrame + 1e-4);

			// The control drives the rig: jawOpen lowers the jaw a centimetre a unit.
			CHECK(
			    speaker.Pose().nodes[Speaker::kJaw].translation.y ==
			    doctest::Approx(0.1f - (0.01f * shown)));
		}
	};

	// The device takes ten frames to start, plays for twenty, stalls for fifteen, then plays on.
	run(10, 0.0);
	CHECK(speaker.Pose().weights[0][Speaker::kChannel] == 0.0f);
	run(20, Speaker::kFrame);
	run(15, 0.0);
	CHECK(speaker.Pose().weights[0][Speaker::kChannel] == doctest::Approx(20.0f / 60.0f));
	run(30, Speaker::kFrame);
	CHECK(speaker.Pose().weights[0][Speaker::kChannel] > 0.8f);
	CHECK(speaker.Saying());

	// Said, it is taken away, and the face is at rest; said again, it starts again.
	for (int frame = 0; frame < 15; ++frame)
		speaker.Frame(Speaker::kFrame);
	CHECK_FALSE(speaker.Saying());
	CHECK(speaker.audio.Playing() == 0);
	CHECK(speaker.Pose().weights[0][Speaker::kChannel] == 0.0f);
	speaker.Say("voice/talk.wav");
	speaker.Frame(0.5);
	speaker.Frame(0.0);
	CHECK(speaker.Pose().weights[0][Speaker::kChannel] == doctest::Approx(0.5f));
	CHECK(speaker.audio.Counters().started[static_cast<std::size_t>(Bus::Voice)] == 2);
}


TEST_CASE("Audio: a line with no lip-sync clip plays its voice with the face at rest, and says nothing")
{
	Speaker speaker;
	const Test::LogCapture log{{}, Core::Severity::Warning};
	speaker.Say("voice/no-clip.wav");
	for (int frame = 0; frame < 10; ++frame)
	{
		speaker.Frame(Speaker::kFrame);
		CHECK(speaker.audio.Playing() == 1);
		CHECK(speaker.Pose().weights[0] == std::vector<float>{0.0f, 0.0f, 0.0f});
	}
	for (int frame = 0; frame < 5; ++frame)
		speaker.Frame(Speaker::kFrame);
	CHECK_FALSE(speaker.Saying());
	CHECK(log.Records().empty());
	CHECK(speaker.audio.Problems() == 0);

	// A voice that cannot be played is reported once, and is no longer said.
	speaker.Say("voice/missing.wav");
	for (int frame = 0; frame < 3; ++frame)
		speaker.Frame(Speaker::kFrame);
	CHECK_FALSE(speaker.Saying());
	CHECK(speaker.audio.Counters().failed == 1);
}


TEST_CASE("Audio: a presentation entity's sound starts, follows it, and stops when it goes")
{
	Scratch scratch;
	AudioSystem audio(scratch.Files(), NoDevice());
	audio.SetListener({0.0, 0.0, 0.0}, glm::dquat{1.0, 0.0, 0.0, 0.0});
	Audio::SoundSources sources;
	entt::registry registry;

	const entt::entity station = registry.create();
	registry.emplace<Audio::SoundComponent>(
	    station, Audio::SoundComponent{kDocked, Bus::Effects, 1.0f, {.minDistance = 10.0f}});
	sources.Update(registry, audio);

	// No transform yet: not placed, so not played.
	CHECK(audio.Playing() == 0);

	auto &world = registry.emplace<Scene::WorldTransformComponent>(station);
	world.matrix[3] = glm::dvec4{10.0, 0.0, 0.0, 1.0};
	sources.Update(registry, audio);
	REQUIRE(audio.Playing() == 1);
	const Peaks right = MixPeaks(audio, 0.6);
	CHECK(right.right > 2.0f * right.left);

	registry.get<Scene::WorldTransformComponent>(station).matrix[3] = glm::dvec4{-10.0, 0.0, 0.0, 1.0};
	sources.Update(registry, audio);
	audio.Update();
	const Peaks left = MixPeaks(audio, 0.6);
	CHECK(left.left > 2.0f * left.right);

	// A looping sound outlasts its length; it stops with its component.
	MixPeaks(audio, 2.0);
	CHECK(audio.Playing() == 1);
	registry.remove<Audio::SoundComponent>(station);
	sources.Update(registry, audio);
	CHECK(audio.Playing() == 0);

	registry.emplace<Audio::SoundComponent>(station, SoundOf(kDocked));
	sources.Update(registry, audio);
	CHECK(audio.Playing() == 1);
	registry.destroy(station);
	sources.Update(registry, audio);
	CHECK(audio.Playing() == 0);

	const entt::entity other = registry.create();
	registry.emplace<Audio::SoundComponent>(other, SoundOf(kDocked));
	registry.emplace<Scene::WorldTransformComponent>(other);
	sources.Update(registry, audio);
	sources.Clear(audio);
	CHECK(audio.Playing() == 0);
	CHECK(audio.Problems() == 0);
}


namespace
{
// A tone at a quarter of full scale, fed as it plays, counting the frames read.
class ToneFeed : public Audio::StreamFeed
{
  public:
	explicit ToneFeed(std::uint32_t channels) : m_channels{channels}
	{
	}


	std::uint32_t Channels() const override
	{
		return m_channels;
	}


	std::uint32_t SampleRate() const override
	{
		return 48000;
	}


	void Read(std::span<float> interleaved) override
	{
		std::ranges::fill(interleaved, 0.25f);
		read += interleaved.size() / m_channels;
	}

	std::size_t read{0};

  private:
	std::uint32_t m_channels;
};
} // namespace


TEST_CASE("Audio: a streamed sound plays what its feed gives, from where it is, until it is stopped")
{
	Scratch scratch;
	AudioSystem audio(scratch.Files(), NoDevice());
	auto pFeed = std::make_shared<ToneFeed>(1);
	const Audio::SourceHandle sound = audio.PlayStream(pFeed, Bus::Effects, glm::dvec3{0.0});
	REQUIRE_FALSE(sound.IsNull());
	CHECK(pFeed.use_count() == 2);

	// It never ends of itself, and the mixer takes from the feed what it plays.
	const Peaks heard = MixPeaks(audio, 1.0);
	CHECK(heard.Both() > 0.1f);
	CHECK(audio.IsPlaying(sound));
	CHECK(pFeed->read >= 48000);

	audio.Stop(sound);
	audio.Update();
	CHECK_FALSE(audio.IsPlaying(sound));
	CHECK(pFeed.use_count() == 1);

	// Past what miniaudio's graph had already read from it, before it stopped.
	MixPeaks(audio, 0.05);
	CHECK(MixPeaks(audio, 0.1).Both() == 0.0f);

	// More channels than two are not played.
	const Test::LogCapture log{"audio", Core::Severity::Warning};
	CHECK(audio.PlayStream(std::make_shared<ToneFeed>(3), Bus::Effects, glm::dvec3{0.0}).IsNull());
	CHECK(log.Messages().size() == 1);
	CHECK(audio.Problems() == 1);
}


namespace
{
// A frame of a game's at 60 a second.
constexpr double kFrameSeconds = 1.0 / 60.0;

const glm::dquat kLevel{1.0, 0.0, 0.0, 0.0};

// Full volume out to a kilometre, so a tone's level is not its distance's.
constexpr Audio::Falloff kNear{.minDistance = 1000.0f, .maxDistance = 1.0e6f, .rolloff = 1.0f};


// A WAV of tones of a whole number of cycles a second, each at the amplitude, mono and 16-bit at the
// mixer's rate, a second long: a loop with no seam, which starts at its peak.
std::string Tones(const std::vector<double> &frequencies, double amplitude)
{
	constexpr std::uint32_t kFrames = 48000;
	std::string wav = "RIFF" + LittleEndian(36 + kFrames * 2, 4) + "WAVEfmt " + LittleEndian(16, 4) +
	                  LittleEndian(1, 2) + LittleEndian(1, 2) + LittleEndian(kFrames, 4) +
	                  LittleEndian(kFrames * 2, 4) + LittleEndian(2, 2) + LittleEndian(16, 2) + "data" +
	                  LittleEndian(kFrames * 2, 4);
	for (std::uint32_t frame = 0; frame < kFrames; ++frame)
	{
		double sample = 0.0;
		for (const double frequency : frequencies)
			sample += amplitude * std::cos(2.0 * std::numbers::pi * frequency * frame / kRate);
		const auto value = static_cast<std::int16_t>(std::lround(sample * 32767.0));
		wav += LittleEndian(static_cast<std::uint16_t>(value), 2);
	}
	return wav;
}


// The left channel over that many frames of a game's, each run by the call given before the mixer's
// update and then mixed.
template <typename Each> std::vector<float> Hear(AudioSystem &audio, int frames, Each &&each)
{
	std::vector<float> left;
	std::vector<float> buffer(std::size_t{2} * 800);
	for (int frame = 0; frame < frames; ++frame)
	{
		each(frame);
		audio.Update();
		REQUIRE(audio.Mix(buffer) == buffer.size() / 2);
		for (std::size_t at = 0; at < buffer.size(); at += 2)
			left.push_back(buffer[at]);
	}
	return left;
}


std::vector<float> Hear(AudioSystem &audio, int frames)
{
	return Hear(audio, frames, [](int) {});
}


// How strongly a frequency sounds, as the amplitude of a sine.
double Level(std::span<const float> samples, double frequency)
{
	double real = 0.0;
	double imaginary = 0.0;
	for (std::size_t index = 0; index < samples.size(); ++index)
	{
		const double phase = 2.0 * std::numbers::pi * frequency * static_cast<double>(index) / kRate;
		real += static_cast<double>(samples[index]) * std::cos(phase);
		imaginary += static_cast<double>(samples[index]) * std::sin(phase);
	}
	return 2.0 * std::hypot(real, imaginary) / static_cast<double>(samples.size());
}


// A lone tone's frequency, from the first of its rises through nothing to the last.
double Frequency(std::span<const float> samples)
{
	double first = -1.0;
	double last = 0.0;
	int cycles = -1;
	for (std::size_t index = 1; index < samples.size(); ++index)
		if (samples[index - 1] < 0.0f && samples[index] >= 0.0f)
		{
			const auto before = static_cast<double>(samples[index - 1]);
			last = static_cast<double>(index) -
			       static_cast<double>(samples[index]) / (static_cast<double>(samples[index]) - before);
			if (cycles++ < 0)
				first = last;
		}
	REQUIRE(cycles > 0);
	return cycles * kRate / (last - first);
}


// The most one sample differs from the one before it: a click is a step no wave of the sound's makes.
float Steepest(std::span<const float> samples)
{
	float most = 0.0f;
	for (std::size_t index = 1; index < samples.size(); ++index)
		most = std::max(most, std::abs(samples[index] - samples[index - 1]));
	return most;
}


// The most a sine of an amplitude moves in a sample.
double SteepestOf(double amplitude, double frequency)
{
	return amplitude * 2.0 * std::numbers::pi * frequency / kRate;
}
} // namespace


TEST_CASE("Audio: a sound's pitch shifts by how fast it and the listener close, an octave at most")
{
	Scratch scratch;
	scratch.Put("tone.wav", Tones({1000.0}, 0.25));
	struct Motion
	{
		const char *what;
		glm::dvec3 source;
		glm::dvec3 listener;
		double pitch;
		float doppler{1.0f};
		float all{1.0f};
	};

	// The sound is 500 m ahead of the listener, along -Z; sound goes at 343 m/s.
	// miniaudio takes a pitch down to a thousandth, two at half the pitch.
	constexpr double kPitchStep = 0.0025;
	const std::vector<Motion> motions{
	    {"coming at 34.3 m/s", {0.0, 0.0, 34.3}, {}, 1.0 / 0.9},
	    {"going at 34.3 m/s", {0.0, 0.0, -34.3}, {}, 1.0 / 1.1},
	    {"the listener going to it", {}, {0.0, 0.0, -34.3}, 1.0 / 0.9},
	    {"both together, at a planet's speed", {3.0e4, 0.0, 34.3}, {3.0e4, 0.0, 34.3}, 1.0},
	    {"across the line between them", {34.3, 0.0, 0.0}, {}, 1.0},
	    {"coming faster than sound", {0.0, 0.0, 2000.0}, {}, 2.0},
	    {"going faster than sound", {0.0, 0.0, -2000.0}, {}, 0.5},
	    {"half as much for the sound", {0.0, 0.0, 68.6}, {}, 1.0 / 0.9, 0.5f},
	    {"none for the sound", {0.0, 0.0, 34.3}, {}, 1.0, 0.0f},
	    {"none for all", {0.0, 0.0, 34.3}, {}, 1.0, 1.0f, 0.0f},
	};
	for (const Motion &motion : motions)
	{
		CAPTURE(motion.what);
		AudioSystem audio(scratch.Files(), NoDevice());
		audio.SetListener({}, kLevel, motion.listener);
		audio.SetDopplerFactor(motion.all);
		const Audio::SourceHandle source =
		    audio.Play("tone.wav", Bus::Effects, {0.0, 0.0, -500.0}, true, kNear);
		audio.SetVelocity(source, motion.source);
		audio.SetDoppler(source, motion.doppler);

		// Past the first few milliseconds, which the mixer had read at the pitch before.
		const auto heard = [&]
		{
			Hear(audio, 2);
			return Frequency(Hear(audio, 30));
		};
		CHECK(heard() == doctest::Approx(1000.0 * motion.pitch).epsilon(kPitchStep));

		// Its own pitch is under the shift, and without a velocity, its own or the listener's, there is
		// none.
		audio.SetPitch(source, 0.5f);
		CHECK(heard() == doctest::Approx(500.0 * motion.pitch).epsilon(kPitchStep));
		audio.SetVelocity(source, std::nullopt);
		CHECK(heard() == doctest::Approx(500.0).epsilon(kPitchStep));
		audio.SetVelocity(source, motion.source);
		audio.SetListener({}, kLevel);
		CHECK(heard() == doctest::Approx(500.0).epsilon(kPitchStep));
		CHECK(audio.Problems() == 0);
	}
}


TEST_CASE("Audio: a sound is pitched as miniaudio's own resampler does it, to the bit")
{
	Math::Random random{182};
	for (const ma_uint32 channels : {1u, 2u})
	{
		std::array<ma_resampler, 2> resamplers{};
		std::array configs{
		    ma_resampler_config_init(
		        ma_format_f32, channels, 48000, 48000, ma_resample_algorithm_linear),
		    Audio::PitchResampler()};
		configs[0].linear.lpfOrder = 0;
		configs[1].channels = channels;
		configs[1].sampleRateIn = configs[1].sampleRateOut = 48000;
		for (std::size_t which = 0; which < 2; ++which)
			REQUIRE(ma_resampler_init(&configs[which], nullptr, &resamplers[which]) == MA_SUCCESS);

		// Given so many frames and asked for so many, none and one among them, at pitches that change
		// and come back to 1.
		for (int block = 0; block < 4000; ++block)
		{
			CAPTURE(block);
			if (block % 7 == 0)
			{
				const float pitch =
				    block % 3 == 0 ? 1.0f : 0.125f * std::exp2(random.NextFloat() * 6.0f);
				for (ma_resampler &resampler : resamplers)
					ma_resampler_set_rate_ratio(&resampler, pitch);
			}
			const auto given = static_cast<ma_uint64>(random.NextFloat() * random.NextFloat() * 40.0f);
			const auto asked = static_cast<ma_uint64>(random.NextFloat() * random.NextFloat() * 40.0f);
			std::vector<float> in(std::size_t{40} * channels);
			for (float &sample : in)
				sample = random.NextFloat() - 0.5f;
			std::array<std::vector<float>, 2> out;
			std::array<ma_uint64, 2> took{given, given};
			std::array<ma_uint64, 2> made{asked, asked};
			std::array<ma_uint64, 2> wants{};
			for (std::size_t which = 0; which < 2; ++which)
			{
				out[which].resize(std::size_t{40} * channels);
				ma_resampler_process_pcm_frames(
				    &resamplers[which], in.data(), &took[which], out[which].data(), &made[which]);
				ma_resampler_get_required_input_frame_count(&resamplers[which], 100, &wants[which]);
			}
			REQUIRE(took[0] == took[1]);
			REQUIRE(made[0] == made[1]);
			REQUIRE(wants[0] == wants[1]);
			REQUIRE(out[0] == out[1]);
		}
		for (ma_resampler &resampler : resamplers)
			ma_resampler_uninit(&resampler, nullptr);
	}
}


TEST_CASE("Audio: a jump of the origin, a teleport and a cut are heard as no speed")
{
	Scratch scratch;
	scratch.Put("tone.wav", Tones({1000.0}, 0.25));
	const glm::dvec3 going{0.0, 0.0, 30.0};

	// The frame's origin moved each half second, under the sound and the listener alike: the same
	// samples as with none, to the bit, near the origin or a hundred million kilometres out.
	const auto heard = [&](const glm::dvec3 &start, double jump)
	{
		AudioSystem audio(scratch.Files(), NoDevice());
		const glm::dvec3 place{40.0, 0.0, -300.0};
		const Audio::SourceHandle source =
		    audio.Play("tone.wav", Bus::Effects, start + place, true, kNear);
		audio.SetVelocity(source, going);
		return Hear(
		    audio, 120,
		    [&](int frame)
		    {
			    const glm::dvec3 origin = start + glm::dvec3{jump * (frame / 30), 0.0, 0.0};
			    audio.SetListener(origin, kLevel, glm::dvec3{0.0});
			    audio.SetPosition(source, origin + place + going * (frame / 64.0));
		    });
	};
	const std::vector<float> still = heard({}, 0.0);
	CHECK(Frequency(still) > 1050.0);
	CHECK(heard({}, 1.0e7) == still);
	CHECK(heard({1.0e11, 0.0, -1.0e11}, 0.0) == still);

	// The sound put elsewhere, and the listener cut to another place, neither of them moving.
	AudioSystem audio(scratch.Files(), NoDevice());
	const Audio::SourceHandle source =
	    audio.Play("tone.wav", Bus::Effects, {0.0, 0.0, -500.0}, true, kNear);
	audio.SetVelocity(source, glm::dvec3{0.0});
	const std::vector<float> jumped = Hear(
	    audio, 120,
	    [&](int frame)
	    {
		    audio.SetPosition(source, {0.0, 0.0, frame < 40 ? -500.0 : -100.0});
		    audio.SetListener({0.0, 0.0, frame < 80 ? 0.0 : 300.0}, kLevel, glm::dvec3{0.0});
	    });
	for (std::size_t at = 0; at < jumped.size(); at += 800)
		CHECK(Frequency(std::span{jumped}.subspan(at, 800)) == doctest::Approx(1000.0).epsilon(0.002));
}


TEST_CASE("Audio: a loop at no volume rests, and plays on at once when it has one")
{
	Scratch scratch;
	scratch.Put("tone.wav", Tones({200.0}, 0.25));
	for (const bool positioned : {true, false})
	{
		CAPTURE(positioned);
		AudioSystem audio(scratch.Files(), NoDevice());
		const Audio::SourceHandle source =
		    positioned ? audio.Play("tone.wav", Bus::Effects, {0.0, 0.0, -10.0}, true, kNear)
		               : audio.PlayFlat("tone.wav", Bus::Effects, true);
		const std::vector<float> full = Hear(audio, 30);
		const double loud = Level(full, 200.0);
		REQUIRE(loud > 0.1);
		std::vector<float> all = full;
		const auto hear = [&](int frames)
		{
			std::vector<float> more = Hear(audio, frames);
			all.insert(all.end(), more.begin(), more.end());
			return more;
		};

		audio.SetVolume(source, 0.0f);
		hear(20);
		CHECK(audio.Counters().resting == 1);
		const double rested = audio.PlayPosition(source);
		const std::vector<float> silence = hear(30);
		CHECK(std::ranges::all_of(silence, [](float sample) { return sample == 0.0f; }));
		CHECK(audio.PlayPosition(source) == doctest::Approx(rested + 0.5));
		CHECK(audio.IsPlaying(source));

		// From the first of the next frame's samples, and as loud as it was when the ease is over.
		audio.SetVolume(source, 1.0f);
		const std::vector<float> back = hear(30);
		CHECK(Steepest(std::span{back}.first(100)) > 0.0f);
		CHECK(audio.Counters().resting == 0);
		CHECK(audio.PlayPosition(source) == doctest::Approx(rested + 1.0));
		CHECK(Level(std::span{back}.last(4800), 200.0) == doctest::Approx(loud).epsilon(0.01));

		// Nothing of it clicked after its start, which had no fade: no step past what the wave itself
		// makes.
		CHECK(Steepest(std::span{all}.subspan(100)) < SteepestOf(loud, 200.0) * 1.05);

		// Rested, it is let go of as it is stopped, a fade or none.
		audio.SetVolume(source, 0.0f);
		hear(20);
		audio.Stop(source, 0.05f);
		CHECK_FALSE(audio.IsPlaying(source));
		CHECK(audio.Counters().resting == 0);
	}
}


TEST_CASE("Audio: a sound past the farthest it falls off to goes smoothly to nothing")
{
	Scratch scratch;
	scratch.Put("tone.wav", Tones({200.0}, 0.25));
	constexpr Audio::Falloff kStep{.minDistance = 10.0f, .maxDistance = 100.0f, .rolloff = 1.0f};
	AudioSystem audio(scratch.Files(), NoDevice());
	const Audio::SourceHandle source =
	    audio.Play("tone.wav", Bus::Effects, {0.0, 0.0, -10.0}, true, kStep);
	const auto levelAt = [&](double distance)
	{
		audio.SetPosition(source, {0.0, 0.0, -distance});
		Hear(audio, 12);
		return Level(Hear(audio, 30), 200.0);
	};
	const double near = levelAt(10.0);

	// To the farthest, 10 / distance; half of what is left half way over the quarter past it; then
	// none.
	CHECK(levelAt(50.0) == doctest::Approx(near / 5.0).epsilon(0.001));
	CHECK(levelAt(100.0) == doctest::Approx(near / 10.0).epsilon(0.001));
	CHECK(levelAt(112.5) == doctest::Approx(near / 20.0).epsilon(0.001));
	CHECK(audio.CanBeHeard(source));
	CHECK(levelAt(125.0) == 0.0);
	CHECK_FALSE(audio.CanBeHeard(source));
	CHECK(audio.Counters().resting == 1);
	CHECK(levelAt(1.0e9) == 0.0);
	CHECK(levelAt(10.0) == doctest::Approx(near).epsilon(0.001));
}


TEST_CASE("Audio: a sound that comes back to be heard is where it would have been, and never clicks")
{
	// A wave of 10 Hz, whose place in it a sample tells to well under 10 ms, twice over: one heard
	// throughout, and one the listener leaves and comes back to.
	constexpr double kTone = 10.0;
	Scratch scratch;
	scratch.Put("wave.wav", Tones({kTone}, 0.5));
	constexpr Audio::Falloff kStep{.minDistance = 10.0f, .maxDistance = 100.0f, .rolloff = 1.0f};
	const auto heard = [&](bool leaves, bool passes, float pitch, std::size_t &rested)
	{
		AudioSystem audio(scratch.Files(), NoDevice());
		const Audio::SourceHandle source =
		    audio.Play("wave.wav", Bus::Effects, {0.0, 0.0, -10.0}, true, kStep);
		audio.SetPitch(source, pitch);
		return Hear(
		    audio, 240,
		    [&](int frame)
		    {
			    // Gone from the first second to the third, at once or at 600 m/s by way of the sound;
			    // its pitch is changed while it is.
			    const double away = !leaves || frame < 60 || frame >= 180 ? 0.0
			                        : passes ? 10.0 * std::min(frame - 60, 180 - frame)
			                                 : 1000.0;
			    audio.SetListener({0.0, 0.0, -away}, kLevel);
			    if (frame == 110)
				    audio.SetPitch(source, pitch * 1.25f);
			    rested = std::max(rested, audio.Counters().resting);
		    });
	};
	for (const float pitch : {1.0f, 0.9f})
		for (const bool passes : {false, true})
		{
			CAPTURE(pitch);
			CAPTURE(passes);
			std::size_t rested = 0;
			const std::vector<float> stayed = heard(false, passes, pitch, rested);
			CHECK(rested == 0);
			const std::vector<float> left = heard(true, passes, pitch, rested);
			CHECK(rested == 1);

			// Once its gain is what the other's is, the two are the same wave to a thousandth of a
			// second.
			const float loudest = std::ranges::max(stayed);
			const double pace = static_cast<double>(pitch) * 1.25;
			for (std::size_t at = 190 * 800; at < stayed.size(); ++at)
				if (std::abs(stayed[at] - left[at]) >
				    0.001 * kRate * SteepestOf(static_cast<double>(loudest), kTone * pace))
					FAIL(at, ": ", stayed[at], " and ", left[at]);

			// What eases in and out adds no step to the wave.
			CHECK(Steepest(std::span{left}.subspan(800)) < 0.01f * loudest);
		}
}


TEST_CASE("Audio: a sound that cannot be heard as it starts rests, and ends when it would have")
{
	Scratch scratch;
	scratch.Put("second.wav", Tones({200.0}, 0.25));
	AudioSystem audio(scratch.Files(), NoDevice());
	const Audio::SourceHandle far =
	    audio.Play("second.wav", Bus::Voice, {0.0, 0.0, -5000.0}, false, {1.0f, 100.0f, 1.0f});
	const Audio::SourceHandle loop = audio.PlayFlat("second.wav", Bus::Effects, true, 0.0f);
	CHECK(audio.Counters().resting == 2);
	std::vector<float> heard = Hear(audio, 30);
	CHECK(std::ranges::all_of(heard, [](float sample) { return sample == 0.0f; }));
	CHECK(audio.IsPlaying(far));
	CHECK(audio.PlayPosition(far) == doctest::Approx(0.5));

	// Come upon half way, never having been mixed, it does not click.
	audio.SetPosition(far, {0.0, 0.0, 0.0});
	heard = Hear(audio, 20);
	CHECK(audio.Counters().resting == 1);
	CHECK(Level(std::span{heard}.last(4800), 200.0) > 0.1);
	CHECK(Steepest(heard) < SteepestOf(0.25, 200.0) * 1.05);
	audio.SetPosition(far, {0.0, 0.0, -5000.0});
	Hear(audio, 9);
	CHECK(audio.IsPlaying(far));
	Hear(audio, 3);
	CHECK_FALSE(audio.IsPlaying(far));
	CHECK(audio.IsPlaying(loop));
	CHECK(audio.Counters().resting == 1);

	// Muted by its bus, or by them all, a sound rests, and is back as they are.
	audio.SetVolume(loop, 1.0f);
	for (const Bus bus : {Bus::Effects, Bus::Master})
	{
		audio.SetBusVolume(bus, 0.0f);
		Hear(audio, 12);
		CHECK(audio.Counters().resting == 1);
		audio.SetBusVolume(bus, 1.0f);
		CHECK(Level(Hear(audio, 12), 200.0) > 0.1);
		CHECK(audio.Counters().resting == 0);
	}
	CHECK(audio.Problems() == 0);
}


TEST_CASE("Audio: a sound too quiet to be heard is back once the room it would ring in is")
{
	// 62 dB under full where it is, and its ring some 14 dB over that.
	Scratch scratch;
	scratch.Put("quiet.wav", Tones({200.0}, 0.05));
	AudioSystem audio(scratch.Files(), NoDevice());
	const Audio::SourceHandle source =
	    audio.Play("quiet.wav", Bus::Effects, {0.0, 0.0, -60.0}, true, {1.0f, 100.0f, 1.0f});
	CHECK(audio.Counters().resting == 1);
	Hear(audio, 20);
	const std::array rooms{Audio::HeardRoom{"hall", {.seconds = 2.0f, .amount = 1.0f}, 1.0f}};
	audio.SetRooms(rooms);
	const std::vector<float> heard = Hear(audio, 60);
	CHECK(audio.Counters().resting == 0);
	CHECK(audio.Counters().ringing == 1);
	CHECK(Level(std::span{heard}.last(9600), 200.0) > 0.001);

	// Its share of the room none, its ring is not what keeps it.
	audio.SetRoomShare(source, 0.0f);
	Hear(audio, 20);
	CHECK(audio.Counters().resting == 1);
	audio.SetRoomShare(source, 1.0f);
	Hear(audio, 16);
	CHECK(audio.Counters().resting == 0);

	// The room left, it rests again.
	Hear(audio, 30, [&](int) { audio.SetRooms({}); });
	CHECK(audio.Counters().resting == 1);
}


TEST_CASE("Audio: a sound back in the mix as its bus is part of the way up does not click")
{
	Scratch scratch;
	scratch.Put("tone.wav", Tones({200.0}, 0.25));
	scratch.Put("silence.wav", Tones({200.0}, 0.0));
	AudioSystem audio(scratch.Files(), NoDevice());
	audio.PlayMusic("silence.wav");
	audio.PlayFlat("tone.wav", Bus::Effects, true);
	Hear(audio, 12);
	audio.SetBusVolume(Bus::Master, 0.0f);
	Hear(audio, 12);
	CHECK(audio.Counters().resting == 1);

	// A device mixes on between the volume and the next update.
	audio.SetBusVolume(Bus::Master, 1.0f);
	std::vector<float> buffer(std::size_t{2} * 800);
	audio.Mix(buffer);
	const std::vector<float> heard = Hear(audio, 20);
	CHECK(audio.Counters().resting == 0);
	CHECK(Level(std::span{heard}.last(9600), 200.0) == doctest::Approx(0.25).epsilon(0.01));
	CHECK(std::abs(heard[0]) < 0.001f);
	CHECK(Steepest(heard) < SteepestOf(0.25, 200.0) * 1.05);
}


TEST_CASE(
    "Audio: a sound that has decayed rests for the rest of it, and one that swells again does not")
{
	Scratch scratch;

	// A second loud, two at 70 dB under full, and then as loud again, or no louder than before.
	const auto put = [&](const char *path, double last)
	{
		std::string wav = "RIFF" + LittleEndian(36 + 4 * 96000, 4) + "WAVEfmt " + LittleEndian(16, 4) +
		                  LittleEndian(1, 2) + LittleEndian(1, 2) + LittleEndian(48000, 4) +
		                  LittleEndian(96000, 4) + LittleEndian(2, 2) + LittleEndian(16, 2) + "data" +
		                  LittleEndian(4 * 96000, 4);
		for (int second = 0; second < 4; ++second)
		{
			const double amplitude = second == 0 ? 0.25 : second == 3 ? last : 0.0003;
			for (int frame = 0; frame < 48000; ++frame)
				wav += LittleEndian(
				    static_cast<std::uint16_t>(static_cast<std::int16_t>(
				        std::lround(32767.0 * amplitude * std::sin(std::numbers::pi * frame / 120.0)))),
				    2);
		}
		scratch.Put(path, wav);
	};
	put("decays.wav", 0.0003);
	put("swells.wav", 0.25);
	for (const bool loops : {false, true})
	{
		CAPTURE(loops);
		AudioSystem audio(scratch.Files(), NoDevice());
		const Audio::SourceHandle decays = audio.PlayFlat("decays.wav", Bus::Effects, loops);
		Hear(audio, 50);
		CHECK(audio.Counters().resting == 0);
		Hear(audio, 40);

		// Not a loop, whose next lap is loud.
		CHECK(audio.Counters().resting == (loops ? 0 : 1));
		Hear(audio, 140);
		CHECK(audio.IsPlaying(decays));
		Hear(audio, 15);
		CHECK(audio.IsPlaying(decays) == loops);
	}
	AudioSystem audio(scratch.Files(), NoDevice());
	audio.PlayFlat("swells.wav", Bus::Effects);
	std::size_t rested = 0;
	const std::vector<float> heard =
	    Hear(audio, 239, [&](int) { rested = std::max(rested, audio.Counters().resting); });
	CHECK(rested == 0);
	CHECK(Level(std::span{heard}.last(40000), 200.0) > 0.1);
}


TEST_CASE("Audio: sounds go out of the mix and come back as the device mixes")
{
	// As the listener's test has it: run under ThreadSanitizer.
	Scratch scratch;
	scratch.Put("tone.wav", Tones({200.0}, 0.25));
	AudioSystem audio(scratch.Files(), {.output = Audio::Output::Null});
	std::vector<Audio::SourceHandle> sounds;
	for (int index = 0; index < 20; ++index)
		sounds.push_back(audio.Play(
		    "tone.wav", Bus::Effects, {static_cast<double>(index) * 100.0, 0.0, 0.0}, index % 2 == 0,
		    {1.0f, 100.0f, 1.0f}));
	std::size_t rested = 0;
	for (int frame = 0; frame < 300; ++frame)
	{
		audio.SetListener({7.0 * frame, 0.0, 0.0}, kLevel);
		if (frame % 40 == 0)
			audio.SetVolume(sounds[0], frame % 80 == 0 ? 0.0f : 1.0f);
		audio.Update();
		rested = std::max(rested, audio.Counters().resting);
		std::this_thread::sleep_for(std::chrono::milliseconds(2));
	}
	CHECK(rested > 10);
	CHECK(audio.Problems() == 0);
}


TEST_CASE(
    "Audio: a sound fades in as it starts, out as it stops, and eases between volumes and pitches")
{
	Scratch scratch;
	scratch.Put("tone.wav", Tones({200.0}, 0.25));
	AudioSystem audio(scratch.Files(), NoDevice());
	const Audio::SourceHandle source =
	    audio.Play("tone.wav", Bus::Effects, {0.0, 0.0, -10.0}, true, kNear, 1.0f, 0.05f);
	const std::vector<float> heard = Hear(
	    audio, 90,
	    [&](int frame)
	    {
		    if (frame % 10 == 5)
			    audio.SetVolume(source, frame % 20 == 5 ? 0.3f : 1.0f);
		    if (frame % 10 == 0)
			    audio.SetPitch(source, frame % 20 == 0 ? 0.7f : 1.4f);
		    if (frame == 80)
			    audio.Stop(source, 0.05f);
	    });
	const auto loudest = static_cast<double>(std::ranges::max(heard));
	CHECK(loudest > 0.1);
	CHECK(Steepest(std::span{heard}.first(10)) < 0.001f);
	CHECK(Steepest(heard) < SteepestOf(loudest, 200.0 * 1.4) * 1.1);
	CHECK(heard.back() == 0.0f);
	CHECK_FALSE(audio.IsPlaying(source));
	CHECK(audio.Playing() == 0);
	CHECK(audio.Problems() == 0);
}


TEST_CASE("Audio: a muffled sound, or a bus, is quieter and duller, eased in and out")
{
	Scratch scratch;
	scratch.Put("tones.wav", Tones({200.0, 6000.0}, 0.2));
	for (const bool bus : {false, true})
	{
		CAPTURE(bus);
		AudioSystem audio(scratch.Files(), NoDevice());
		const Audio::SourceHandle source =
		    audio.Play("tones.wav", Bus::Effects, {0.0, 0.0, -10.0}, true, kNear);
		const auto muffle = [&](float amount)
		{ bus ? audio.SetBusMuffle(Bus::Effects, amount) : audio.SetMuffle(source, amount); };
		const std::vector<float> clear = Hear(audio, 30);
		const double low = Level(clear, 200.0);
		const double high = Level(clear, 6000.0);
		CHECK(high == doctest::Approx(low).epsilon(0.05));

		muffle(1.0f);
		const std::vector<float> easing = Hear(audio, 30);
		const std::vector<float> dull = Hear(audio, 30);
		CHECK(Level(dull, 200.0) == doctest::Approx(low * 0.385).epsilon(0.05));
		CHECK(Level(dull, 6000.0) < high * 0.06);

		// A twentieth of a second in, it is still nearer to clear.
		CHECK(Level(std::span{easing}.first(2400), 6000.0) > high * 0.7);

		muffle(0.0f);
		const std::vector<float> back = Hear(audio, 60);
		CHECK(Level(std::span{back}.last(24000), 6000.0) == doctest::Approx(high).epsilon(0.001));
		const double steepest = SteepestOf(low, 200.0) + SteepestOf(high, 6000.0);
		CHECK(Steepest(easing) < steepest * 1.05);
		CHECK(Steepest(back) < steepest * 1.05);
	}
}


namespace
{
// Two words of 0.3 s with a gap of 0.4 s between, from a second in, then silence for
// good, as a film's stream has: each a hump so slow that no edge of its own could pass for a click.
class WordsFeed : public Audio::StreamFeed
{
  public:
	std::uint32_t Channels() const override
	{
		return 1;
	}


	std::uint32_t SampleRate() const override
	{
		return 48000;
	}


	void Read(std::span<float> interleaved) override
	{
		for (float &sample : interleaved)
		{
			const double at = static_cast<double>(m_read++) / kRate;
			sample = 0.0f;
			for (const double word : {1.0, 1.7})
				if (at >= word && at < word + 0.3)
				{
					const double wave = std::sin(std::numbers::pi * (at - word) / 0.3);
					sample = static_cast<float>(0.25 * wave * wave);
				}
		}
	}

  private:
	std::size_t m_read{0};
};


std::vector<Audio::DuckRule> LoadedRules(const Vfs::FileSystem &files)
{
	Audio::RegisterDuckRules();
	Sim::DefinitionRegistry definitions(files);
	definitions.Load<Audio::DuckRule>(
	    Audio::kDuckRuleDirectory, Serialise::FormatVersion{Audio::kDuckRuleVersion});
	return Audio::DuckRules(definitions);
}


// From one time to another, in seconds.
std::span<const float> Between(const std::vector<float> &samples, double from, double to)
{
	const auto first = static_cast<std::size_t>(std::lround(from * kRate));
	return std::span{samples}.subspan(first, static_cast<std::size_t>(std::lround(to * kRate)) - first);
}


double Lowered(double decibels)
{
	return std::pow(10.0, -decibels / 20.0);
}
} // namespace


TEST_CASE("Audio: speech lowers the music as the test content's rule says, held between its words")
{
	Scratch scratch;
	scratch.Put("music.wav", Tones({200.0}, 0.2));
	scratch.Put("effect.wav", Tones({500.0}, 0.2));
	scratch.Put("ui.wav", Tones({900.0}, 0.2));
	Vfs::FileSystem content;
	content.AddMount({"content", JETTISON_TEST_CONTENT_DIR, false});
	const std::vector<Audio::DuckRule> rules = LoadedRules(content);
	REQUIRE(rules.size() == 1);
	const Audio::DuckRule &rule = rules.front();
	REQUIRE(rule.listen == Bus::Voice);
	REQUIRE(rule.lower == std::vector{Bus::Music, Bus::Effects});

	const auto render = [&]
	{
		AudioSystem audio(scratch.Files(), {.output = Audio::Output::None, .duckRules = rules});
		audio.SetBusVolume(Bus::Music, 0.5f);
		audio.PlayMusic("music.wav");
		audio.PlayFlat("effect.wav", Bus::Effects, true);
		audio.PlayFlat("ui.wav", Bus::Ui, true);
		audio.PlayStream(std::make_shared<WordsFeed>(), Bus::Voice, glm::dvec3{0.0}, kNear);
		return Hear(
		    audio, 270, [&](int) { CHECK(audio.BusVolume(Bus::Music) == doctest::Approx(0.5f)); });
	};
	const std::vector<float> heard = render();
	const double down = Lowered(rule.decibels);

	// A stream that is silent so far lowers nothing.
	CHECK(Level(Between(heard, 0.5, 1.0), 200.0) == doctest::Approx(0.1).epsilon(0.01));
	CHECK(Level(Between(heard, 0.5, 1.0), 500.0) == doctest::Approx(0.2).epsilon(0.01));

	// Down within the attack of the first word being heard, some 0.02 s after it starts, by all the
	// rule says, and not back up between the words or before the hold is over.
	const double lowBy = 1.0 + 0.03 + static_cast<double>(rule.attackSeconds);
	CHECK(Level(Between(heard, 1.08, 1.1), 200.0) > 0.1 * down * 1.2);
	for (double at = lowBy; at < 1.95 + static_cast<double>(rule.holdSeconds); at += 0.05)
	{
		CAPTURE(at);
		CHECK(Level(Between(heard, at, at + 0.05), 200.0) == doctest::Approx(0.1 * down).epsilon(0.02));
		CHECK(Level(Between(heard, at, at + 0.05), 500.0) == doctest::Approx(0.2 * down).epsilon(0.02));
	}

	// Then up over the release, and no sooner.
	const double back = 2.03 + static_cast<double>(rule.holdSeconds + rule.releaseSeconds);
	CHECK(Level(Between(heard, back - 0.3, back - 0.25), 200.0) < 0.08);
	CHECK(Level(Between(heard, back, back + 0.5), 200.0) == doctest::Approx(0.1).epsilon(0.01));
	CHECK(Level(Between(heard, back, back + 0.5), 500.0) == doctest::Approx(0.2).epsilon(0.01));

	// A bus the rule does not name is as it was, and it is all the same every run.
	CHECK(Level(Between(heard, lowBy, 2.0), 900.0) == doctest::Approx(0.2).epsilon(0.01));
	CHECK(render() == heard);

	// Nor is there a click: over a tone so low that a step in its volume is steeper than it ever is.
	scratch.Put("low.wav", Tones({50.0}, 0.2));
	AudioSystem audio(scratch.Files(), {.output = Audio::Output::None, .duckRules = rules});
	audio.PlayMusic("low.wav");
	audio.PlayStream(std::make_shared<WordsFeed>(), Bus::Voice, glm::dvec3{0.0}, kNear);
	CHECK(Steepest(Between(Hear(audio, 270), 0.5, 4.5)) < SteepestOf(0.2, 50.0) * 1.2);
}


TEST_CASE("Audio: a voice the player has muted lowers nothing, and one that is over holds nothing down")
{
	Scratch scratch;
	scratch.Put("music.wav", Tones({200.0}, 0.2));
	const std::vector<Audio::DuckRule> rules{{.lower = {Bus::Music}}};

	// To the bit, what it is with no rule.
	const auto muted = [&](const std::vector<Audio::DuckRule> &given)
	{
		AudioSystem audio(scratch.Files(), {.output = Audio::Output::None, .duckRules = given});
		audio.SetBusVolume(Bus::Voice, 0.0f);
		audio.PlayMusic("music.wav");
		audio.PlayStream(std::make_shared<WordsFeed>(), Bus::Voice, glm::dvec3{0.0}, kNear);
		return Hear(audio, 150);
	};
	CHECK(muted(rules) == muted({}));

	// The rule's time runs on through a silence, so music that starts after it starts at its own level.
	AudioSystem audio(scratch.Files(), {.output = Audio::Output::None, .duckRules = rules});
	const Audio::SourceHandle voice =
	    audio.PlayStream(std::make_shared<ToneFeed>(1), Bus::Voice, glm::dvec3{0.0}, kNear);
	Hear(audio, 30);
	audio.Stop(voice);
	Hear(audio, 120);
	audio.PlayMusic("music.wav");
	CHECK(Level(Hear(audio, 6), 200.0) == doctest::Approx(0.2).epsilon(0.01));
}


TEST_CASE("Audio: of the rules that lower a bus the deepest wins, and no rule sets off another")
{
	Scratch scratch;
	scratch.Put("music.wav", Tones({200.0}, 0.2));
	scratch.Put("ui.wav", Tones({900.0}, 0.2));
	AudioSystem audio(
	    scratch.Files(), {.output = Audio::Output::None,
	                      .duckRules = {
	                          {.listen = Bus::Voice, .lower = {Bus::Music}, .decibels = 6.0f},
	                          {.listen = Bus::Effects, .lower = {Bus::Music}, .decibels = 12.0f},
	                          {.listen = Bus::Music,
	                           .lower = {Bus::Ui},
	                           .decibels = 20.0f,
	                           .thresholdDecibels = -20.0f}}});
	const auto levels = [&]
	{
		Hear(audio, 120);
		const std::vector<float> heard = Hear(audio, 30);
		return std::pair{Level(heard, 200.0), Level(heard, 900.0)};
	};
	audio.PlayMusic("music.wav");
	audio.PlayFlat("ui.wav", Bus::Ui, true);
	CHECK(levels().first == doctest::Approx(0.2).epsilon(0.01));
	audio.PlayStream(std::make_shared<ToneFeed>(1), Bus::Voice, glm::dvec3{0.0}, kNear);
	CHECK(levels().first == doctest::Approx(0.2 * Lowered(6.0)).epsilon(0.01));
	const Audio::SourceHandle effect =
	    audio.PlayStream(std::make_shared<ToneFeed>(1), Bus::Effects, glm::dvec3{0.0}, kNear);

	// The music is now under the last rule's threshold, which hears it as it was before it was lowered.
	const auto [music, ui] = levels();
	CHECK(music == doctest::Approx(0.2 * Lowered(12.0)).epsilon(0.01));
	CHECK(ui == doctest::Approx(0.2 * Lowered(20.0)).epsilon(0.01));
	audio.Stop(effect);
	CHECK(levels().first == doctest::Approx(0.2 * Lowered(6.0)).epsilon(0.01));
}


TEST_CASE("Audio: a duck rule that no mix can follow is refused, naming the definition")
{
	const auto refusal = [](const std::string &text)
	{
		Scratch scratch;
		scratch.Put("defs/duck-rules/bad.yaml", "version: 1\n" + text);
		return Test::Refusal([&] { LoadedRules(scratch.Files()); });
	};
	const std::string music = "lower: [music]\n";
	CHECK(refusal("listen: voice\n") == "defs/duck-rules/bad: lowers no bus");
	CHECK(refusal("listen: master\n" + music).find("listens to master") != std::string::npos);
	CHECK(refusal("listen: music\n" + music).find("the bus it listens to") != std::string::npos);
	CHECK(refusal("lower: [music, master]\n").find("lowers master") != std::string::npos);
	CHECK(
	    refusal(music + "decibels: 0\n").find("decibels: 0 is out of its limits: above 0") !=
	    std::string::npos);
	CHECK(refusal(music + "thresholdDecibels: .nan\n").find("threshold") != std::string::npos);
	CHECK(refusal(music + "attackSeconds: 0\n").find("attack") != std::string::npos);
	CHECK(refusal(music + "releaseSeconds: 0\n").find("release") != std::string::npos);
	CHECK(refusal(music + "holdSeconds: -1\n").find("hold") != std::string::npos);
	CHECK(refusal(music).empty());
}


TEST_CASE("Audio: what stands before a sound muffles it, asked of a few sounds a frame, nearest first")
{
	Scratch scratch;
	scratch.Put("tones.wav", Tones({200.0, 6000.0}, 0.02));
	AudioSystem audio(scratch.Files(), NoDevice());
	audio.SetListener({5.0, 0.0, 0.0}, kLevel);
	std::vector<double> asked;
	audio.SetObstruction(
	    [&](const glm::dvec3 &listener, const glm::dvec3 &sound, entt::entity emitter)
	    {
		    CHECK(listener.x == 5.0);
		    CHECK(emitter == entt::entity{static_cast<std::uint32_t>(-sound.z)});
		    asked.push_back(-sound.z);
		    return std::nullopt;
	    });

	// Ten sounds, the farthest started first; one that nothing occludes, and one at rest.
	const auto play = [&](double distance)
	{
		const Audio::SourceHandle source =
		    audio.Play("tones.wav", Bus::Effects, {5.0, 0.0, -distance}, true, kNear);
		audio.SetOcclusion(source, 1.0f, entt::entity{static_cast<std::uint32_t>(distance)});
		return source;
	};
	for (int index = 10; index > 0; --index)
		play(index * 10.0);
	audio.Play("tones.wav", Bus::Effects, {5.0, 0.0, -1.0}, true, kNear);
	const Audio::SourceHandle resting = play(2.0);
	audio.SetVolume(resting, 0.0f);
	Hear(audio, 20);
	REQUIRE(audio.Counters().obstructionsAsked == asked.size());
	CHECK(asked.size() == 20 * Audio::kObstructionsAnUpdate);

	// Every one in turn, whatever the budget: in as many asks as there are, each once.
	const auto next = [&](std::size_t updates)
	{
		asked.clear();
		for (std::size_t update = 0; update < updates; ++update)
			audio.Update();
		return asked;
	};
	std::vector<double> round = next(5);
	REQUIRE(round.size() == 20);
	std::ranges::sort(round);
	for (std::size_t index = 0; index < round.size(); ++index)
		CHECK(round[index] == 10.0 * static_cast<double>(index / 2 + 1));

	// A new one is asked about at once, however far, and no more often than the rest after.
	play(95.0);
	CHECK(next(1).front() == 95.0);
	CHECK(std::ranges::count(next(11), 95.0) == 4);

	// Another system, whose nearest of six are asked about first.
	AudioSystem few(scratch.Files(), NoDevice());
	bool wall = true;
	asked.clear();
	few.SetObstruction(
	    [&](const glm::dvec3 &, const glm::dvec3 &sound, entt::entity)
	    {
		    asked.push_back(-sound.z);
		    return wall ? std::optional{std::string_view{}} : std::nullopt;
	    });
	std::vector<Audio::SourceHandle> sources;
	for (const double distance : {60.0, 10.0, 50.0, 30.0, 20.0, 40.0})
	{
		sources.push_back(few.Play("tones.wav", Bus::Effects, {0.0, 0.0, -distance}, true, kNear));
		few.SetOcclusion(sources.back(), 1.0f);
	}
	few.Update();
	CHECK(asked == std::vector{10.0, 20.0, 30.0, 40.0});
	for (std::size_t index = 1; index < sources.size(); ++index)
		few.Stop(sources[index]);

	// The one left: muffled while the wall stands, clear once it has gone, and with nothing to ask.
	Hear(few, 30);
	const std::vector<float> behind = Hear(few, 30);
	wall = false;
	Hear(few, 30);
	const std::vector<float> open = Hear(few, 30);
	CHECK(Level(behind, 200.0) == doctest::Approx(Level(open, 200.0) * 0.385).epsilon(0.05));
	CHECK(Level(behind, 6000.0) < Level(open, 6000.0) * 0.06);
	wall = true;
	Hear(few, 30);
	few.SetObstruction({});
	Hear(few, 30);
	CHECK(Level(Hear(few, 30), 6000.0) == doctest::Approx(Level(open, 6000.0)).epsilon(0.001));
}


TEST_CASE("Audio: a driven sound's layers follow its drive, eased, rest when silent and never click")
{
	RegisterTestTypes();
	Scratch scratch;
	scratch.Put("idle.wav", Tones({200.0}, 0.25));
	scratch.Put("drive.wav", Tones({500.0}, 0.25));
	scratch.Put("defs/driven-sounds/engine.yaml", R"(version: 1
minDistance: 1000
easeSeconds: 0.5
layers:
  - {sound: idle.wav, restVolume: 0.8, fullVolume: 0.0}
  - {sound: drive.wav, fullVolume: 1.0, restPitch: 1.0, fullPitch: 2.0}
)");
	Sim::DefinitionRegistry definitions(scratch.Files());
	definitions.Load<Audio::DrivenSound>(
	    Audio::kDrivenSoundDirectory, Serialise::FormatVersion{Audio::kDrivenSoundVersion});
	Audio::DrivenSounds sounds(definitions);
	AudioSystem audio(scratch.Files(), NoDevice());
	entt::registry registry;
	const entt::entity engine = registry.create();
	registry.emplace<Scene::WorldTransformComponent>(engine).matrix[3] = {0.0, 0.0, -10.0, 1.0};
	registry.emplace<Audio::DrivenSoundComponent>(engine).sound = "engine";
	const auto set = [&](float drive)
	{ registry.get<Audio::DrivenSoundComponent>(engine).drive = drive; };
	std::vector<float> all;
	const auto hear = [&](int frames)
	{
		std::vector<float> heard =
		    Hear(audio, frames, [&](int) { sounds.Update(registry, audio, kFrameSeconds); });
		all.insert(all.end(), heard.begin(), heard.end());
		return heard;
	};

	// At rest the idle alone, from silence, and the drive's layer stopped.
	hear(30);
	const std::vector<float> rest = hear(60);
	const double full = Level(rest, 200.0) / 0.8;
	CHECK(full > 0.1);
	CHECK(Level(rest, 500.0) < full * 0.001);
	CHECK(all.front() == doctest::Approx(0.0f).epsilon(0.001));
	CHECK(audio.Playing() == 2);

	// Half way: half of each, the drive's pitch half way to its octave. Stepped to, and reached in half
	// the ease.
	set(0.5f);
	const std::vector<float> rising = hear(6);
	CHECK(Level(rising, 750.0) < full * 0.25);
	hear(30);
	const std::vector<float> half = hear(60);
	CHECK(Level(half, 200.0) == doctest::Approx(full * 0.4).epsilon(0.01));
	CHECK(Level(half, 750.0) == doctest::Approx(full * 0.5).epsilon(0.02));

	// Flat out, held to 1 whatever is asked, and back to rest, where the idle starts again.
	set(7.0f);
	hear(40);
	const std::vector<float> flat = hear(60);
	CHECK(Level(flat, 200.0) < full * 0.001);
	CHECK(Level(flat, 1000.0) == doctest::Approx(full).epsilon(0.02));
	set(0.0f);
	hear(40);
	CHECK(Level(hear(60), 200.0) == doctest::Approx(full * 0.8).epsilon(0.01));

	// Its volume and its muffle are the game's; it goes with its component, faded out.
	registry.get<Audio::DrivenSoundComponent>(engine).muffle = 1.0f;
	hear(30);
	CHECK(Level(hear(60), 200.0) == doctest::Approx(full * 0.8 * 0.385).epsilon(0.05));
	registry.remove<Audio::DrivenSoundComponent>(engine);
	CHECK(hear(12).back() == 0.0f);
	CHECK(audio.Playing() == 0);

	// The steepest of its waves is the drive's at full, over what is left of the idle.
	CHECK(Steepest(all) < (SteepestOf(full, 1000.0) + SteepestOf(full * 0.8, 200.0)) * 1.05);

	// One no definition names is said once, and one torn down leaves nothing playing.
	const Test::LogCapture log{"audio", Core::Severity::Warning};
	registry.emplace<Audio::DrivenSoundComponent>(engine).sound = "warp";
	hear(3);
	CHECK(log.Messages() == std::vector<std::string>{"No driven sound is called 'warp'"});
	registry.get<Audio::DrivenSoundComponent>(engine).sound = "engine";
	hear(3);
	CHECK(audio.Playing() == 2);
	sounds.Clear(audio);
	CHECK(audio.Playing() == 0);
	CHECK(audio.Problems() == 0);
}


TEST_CASE("Audio: a light's sound follows how bright it is, eased with it, and each arc sends its cue")
{
	RegisterTestTypes();
	Scratch scratch;
	scratch.Put("buzz.wav", Tones({200.0}, 0.25));
	scratch.Put("defs/driven-sounds/tube.yaml", R"(version: 1
minDistance: 1000
easeSeconds: 0.02
layers:
  - {sound: buzz.wav, midVolume: 0.8, midDrive: 0.75, fullVolume: 0.1}
)");
	Sim::DefinitionRegistry definitions(scratch.Files());
	definitions.Load<Audio::DrivenSound>(
	    Audio::kDrivenSoundDirectory, Serialise::FormatVersion{Audio::kDrivenSoundVersion});
	Audio::DrivenSounds sounds(definitions);
	AudioSystem audio(scratch.Files(), NoDevice());
	entt::registry registry;
	const entt::entity tube = registry.create();
	registry.emplace<Scene::WorldTransformComponent>(tube).matrix[3] = {0.0, 0.0, -10.0, 1.0};
	registry.emplace<Scene::LightComponent>(tube).sound = "tube";
	const auto show = [&](float share)
	{ registry.emplace_or_replace<Scene::LightLevelComponent>(tube).brightness = share; };
	Cues::CueQueue cues;
	const auto level = [&](float share, bool calm = false)
	{
		show(share);
		const auto frame = [&](int)
		{
			Audio::UpdateLightSounds(registry, cues, {1.0, calm}, 1.0);
			sounds.Update(registry, audio, kFrameSeconds);
		};
		Hear(audio, 30, frame);
		return Level(Hear(audio, 60, frame), 200.0);
	};

	// Loudest at the brightness it flashes at, half way to it half as loud, and faint once it holds.
	const double loudest = level(0.75f);
	CHECK(loudest > 0.05);
	CHECK(level(0.375f) == doctest::Approx(loudest * 0.5).epsilon(0.02));
	CHECK(level(1.0f) == doctest::Approx(loudest * 0.125).epsilon(0.02));
	CHECK(level(0.0f) < loudest * 0.001);

	// Off, by the scene or by its layer, it has none.
	CHECK(level(0.75f) > 0.0);
	registry.emplace<Scene::HiddenComponent>(tube);
	CHECK(level(0.75f) < loudest * 0.001);
	registry.remove<Scene::HiddenComponent>(tube);

	// A flicker of the scene's own: each arc once, from the lamp, with how long ago, at the frame past
	// it; the same where flashing is held down, whose drive goes no quicker than the light.
	registry.remove<Scene::LightLevelComponent>(tube);
	const Math::Flicker failing{.kind = Math::FlickerKind::Tube, .seed = 5, .start = 1.0, .strikes = 9};
	registry.get<Scene::LightComponent>(tube).animation.emplace().flicker = failing;
	std::vector<double> strikes;
	cues.Listen(
	    "tube.strike",
	    [&](const Cues::Cue &cue)
	    {
		    CHECK(cue.entity == tube);
		    const auto *const pAge = cue.Get<double>(Scene::kCueAge);
		    REQUIRE(pAge != nullptr);
		    strikes.push_back(*pAge);
	    });
	for (const bool calm : {false, true})
	{
		CAPTURE(calm);
		strikes.clear();
		std::vector<double> at;
		float quickest = 0.0f;
		float last = 0.0f;
		for (int frame = 1; frame <= 600; ++frame)
		{
			const double now = frame * kFrameSeconds;
			const std::size_t before = strikes.size();
			Audio::UpdateLightSounds(registry, cues, {now, calm}, (frame - 1) * kFrameSeconds);
			cues.Deliver();
			for (std::size_t strike = before; strike < strikes.size(); ++strike)
			{
				CHECK(strikes[strike] < kFrameSeconds + 1e-9);
				at.push_back(now - strikes[strike]);
			}
			const float drive = registry.get<Audio::DrivenSoundComponent>(tube).drive;
			CHECK(
			    drive ==
			    Scene::LightOutputAt(registry.get<Scene::LightComponent>(tube), nullptr, {now, calm})
			        .share);
			quickest = std::max(quickest, std::abs(drive - last));
			last = drive;
		}
		std::vector<double> expected;
		for (const Math::FlickerArc &arc : Math::ArcsBetween(failing, 0.0, 600 * kFrameSeconds))
			if (arc.strike)
				expected.push_back(arc.time);
		REQUIRE(at.size() == expected.size());
		CHECK(at.size() > 5);
		for (std::size_t strike = 0; strike < at.size(); ++strike)
			CHECK(at[strike] == doctest::Approx(expected[strike]).epsilon(1e-6));
		// Eased, it is at its quickest twice as fast as from one level to another in a turn.
		CHECK((quickest < 2.01 * Math::kCalmTurns * kFrameSeconds) == calm);
	}
}


TEST_CASE("Audio: a driven sound that no sound can be is refused, naming the definition")
{
	RegisterTestTypes();
	const auto refusal = [](const std::string &text)
	{
		Scratch scratch;
		scratch.Put("defs/driven-sounds/bad.yaml", "version: 1\n" + text);
		return Test::Refusal(
		    [&]
		    {
			    Sim::DefinitionRegistry definitions(scratch.Files());
			    definitions.Load<Audio::DrivenSound>(
			        Audio::kDrivenSoundDirectory, Serialise::FormatVersion{Audio::kDrivenSoundVersion});
			    Audio::DrivenSounds{definitions};
		    });
	};
	CHECK(refusal("layers: []\n") == "defs/driven-sounds/bad: has no layers");
	CHECK(refusal("layers: [{fullVolume: 1}]\n").find("names no sound") != std::string::npos);
	CHECK(
	    refusal("layers: [{sound: a.wav, restVolume: -1}]\n").find("restVolume") != std::string::npos);
	CHECK(refusal("layers: [{sound: a.wav, fullPitch: 0}]\n").find("fullPitch") != std::string::npos);
	CHECK(refusal("easeSeconds: -1\nlayers: [{sound: a.wav}]\n").find("ease") != std::string::npos);
}


TEST_CASE("Audio: an entity's sound is as fast as the proxy it is under, and a voice is not shifted")
{
	Scratch scratch;
	scratch.Put("tone.wav", Tones({1000.0}, 0.25));
	AudioSystem audio(scratch.Files(), NoDevice());
	audio.SetListener({}, kLevel, glm::dvec3{0.0});
	entt::registry registry;
	const entt::entity ship = registry.create();
	registry.emplace<Scene::SimProxyComponent>(ship, entt::entity{7}).velocity =
	    glm::dvec3{0.0, 0.0, 34.3};
	const entt::entity horn = registry.create();
	registry.emplace<Scene::ParentComponent>(horn, ship);
	registry.emplace<Scene::WorldTransformComponent>(horn).matrix[3] = {0.0, 0.0, -500.0, 1.0};
	auto &sound = registry.emplace<Audio::SoundComponent>(horn, SoundOf("tone.wav"));
	sound.falloff = kNear;
	Audio::SoundSources sources;
	const auto hear = [&] { return Hear(audio, 30, [&](int) { sources.Update(registry, audio); }); };
	hear();
	CHECK(Frequency(hear()) == doctest::Approx(1000.0 / 0.9).epsilon(0.001));

	// The ship's own body is not what stands before its horn.
	entt::entity asked = entt::null;
	audio.SetObstruction(
	    [&](const glm::dvec3 &, const glm::dvec3 &, entt::entity emitter)
	    {
		    asked = emitter;
		    return std::nullopt;
	    });
	sound.bus = Bus::Voice;
	hear();
	CHECK(Frequency(hear()) == doctest::Approx(1000.0).epsilon(0.001));
	CHECK(asked == entt::entity{7});
}


TEST_CASE(
    "Audio: velocities, muffles and drives are set as the device mixes, which reads none unguarded")
{
	// As the listener's case above: a race here is ThreadSanitizer's to report.
	RegisterTestTypes();
	Scratch scratch;
	scratch.Put("tone.wav", Tones({200.0}, 0.25));
	scratch.Put("defs/driven-sounds/engine.yaml", R"(version: 1
easeSeconds: 0.05
layers: [{sound: tone.wav, fullPitch: 2.0}, {sound: tone.wav, restVolume: 1.0, fullVolume: 0.0}]
)");
	Sim::DefinitionRegistry definitions(scratch.Files());
	definitions.Load<Audio::DrivenSound>(
	    Audio::kDrivenSoundDirectory, Serialise::FormatVersion{Audio::kDrivenSoundVersion});
	Audio::DrivenSounds sounds(definitions);
	AudioSystem audio(scratch.Files(), {.output = Audio::Output::Null});
	entt::registry registry;
	const entt::entity ship = registry.create();
	auto &proxy = registry.emplace<Scene::SimProxyComponent>(ship);
	registry.emplace<Scene::WorldTransformComponent>(ship);
	int frame = 0;
	audio.SetObstruction(
	    [&](const glm::dvec3 &, const glm::dvec3 &, entt::entity)
	    { return frame % 20 < 10 ? std::optional{std::string_view{}} : std::nullopt; });
	for (; frame < 200; ++frame)
	{
		// Gone and back, so its sounds are made, faded out and let go of as the device mixes too; and
		// still for long enough at each end for a layer to rest.
		if (frame % 100 == 0)
			registry.emplace_or_replace<Audio::DrivenSoundComponent>(ship).sound = "engine";
		if (frame % 100 == 90)
			registry.remove<Audio::DrivenSoundComponent>(ship);
		if (auto *driven = registry.try_get<Audio::DrivenSoundComponent>(ship))
			driven->drive = frame % 100 < 50 ? 1.0f : 0.0f;
		proxy.velocity = glm::dvec3{0.0, 0.0, 1.0 * (frame % 40)};
		audio.SetListener({0.0, 0.0, 0.1 * frame}, kLevel, glm::dvec3{0.0});
		audio.SetBusMuffle(Bus::Effects, frame % 30 < 15 ? 1.0f : 0.0f);
		sounds.Update(registry, audio, 0.004);
		audio.Update();
		std::this_thread::sleep_for(std::chrono::milliseconds(4));
	}
	CHECK(audio.Counters().obstructionsAsked > 0);
	CHECK(audio.Problems() == 0);
}
