#include <jettison/acoustics/Ears.h>
#include <jettison/audio/AudioSystem.h>
#include <jettison/core/File.h>
#include <jettison/test/LogCapture.h>
#include <jettison/test/Scratch.h>
#include <jettison/vfs/FileSystem.h>

#include <doctest/doctest.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <format>
#include <functional>
#include <limits>
#include <memory>
#include <numbers>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <thread>
#include <tuple>
#include <utility>
#include <vector>

// How a head and its ears change a sound is held in the acoustics suite; here, which sounds they do.
using namespace Jettison;
using Audio::AudioSystem;
using Audio::Bus;

namespace
{
// A frame's sound at 60 a second.
constexpr std::size_t kFrame = 800;

constexpr Audio::Falloff kNear{.minDistance = 1.0f, .maxDistance = 1000.0f};
constexpr glm::dquat kFacing{1.0, 0.0, 0.0, 0.0};
constexpr glm::dvec3 kAhead{0.0, 0.0, -2.0};
constexpr glm::dvec3 kBehind{0.0, 0.0, 2.0};
constexpr glm::dvec3 kLeft{-2.0, 0.0, 0.0};

const Audio::HelmetSound kHelmet{
    .shellDecibels = 10.0f,
    .shellMuffle = 0.5f,
    .amount = 0.8f,
    .modes = {{.hertz = 600.0f, .seconds = 0.04f}}};


// A mono sound worked out as it plays, by its frame.
class Feed : public Audio::StreamFeed
{
  public:
	explicit Feed(std::function<float(std::uint64_t)> sample) : m_sample{std::move(sample)}
	{
	}


	std::uint32_t Channels() const override
	{
		return 1;
	}


	std::uint32_t SampleRate() const override
	{
		return Audio::kMixRate;
	}


	void Read(std::span<float> interleaved) override
	{
		for (float &sample : interleaved)
			sample = m_sample(m_frame++);
	}

  private:
	std::function<float(std::uint64_t)> m_sample;
	std::uint64_t m_frame{0};
};


std::shared_ptr<Feed> Tone(double hertz)
{
	return std::make_shared<Feed>(
	    [hertz](std::uint64_t frame)
	    {
		    return static_cast<float>(
		        0.2 * std::sin(
		                  2.0 * std::numbers::pi * hertz * static_cast<double>(frame) /
		                  double{Audio::kMixRate}));
	    });
}


std::shared_ptr<Feed> Click()
{
	return std::make_shared<Feed>([](std::uint64_t frame) { return frame == 0 ? 1.0f : 0.0f; });
}


struct System
{
	explicit System(Audio::Output output = Audio::Output::None)
	{
		files.AddMount({"assets", JETTISON_ASSET_SOURCE_DIR, false});
		files.AddMount({"base", JETTISON_TEST_CONTENT_DIR, false});
		audio.emplace(files, Audio::AudioOptions{.output = output, .helmets = {{"closed", kHelmet}}});
		audio->SetListener(glm::dvec3{0.0}, kFacing);
	}


	// What is mixed over that many frames of 60 a second, each after what is done before it.
	std::vector<float> Hear(int frames, const std::function<void(int)> &before = {})
	{
		std::vector<float> heard(Audio::kMixChannels * kFrame * static_cast<std::size_t>(frames));
		for (int frame = 0; frame < frames; ++frame)
		{
			if (before)
				before(frame);
			audio->Update();
			REQUIRE(
			    audio->Mix(
			        std::span{heard}.subspan(
			            Audio::kMixChannels * kFrame * static_cast<std::size_t>(frame),
			            Audio::kMixChannels * kFrame)) == kFrame);
		}
		return heard;
	}

	Vfs::FileSystem files;
	std::optional<AudioSystem> audio;
};


glm::dquat Turned(double radians)
{
	return glm::angleAxis(radians, glm::dvec3{0.0, 1.0, 0.0});
}


float Roughest(std::span<const float> samples)
{
	float roughest = 0.0f;
	for (std::size_t at = 4; at < samples.size(); ++at)
		roughest = std::max(roughest, std::abs(samples[at] - 2.0f * samples[at - 2] + samples[at - 4]));
	return roughest;
}


// How loud the left is beside the right, in decibels.
double LeftOver(std::span<const float> samples)
{
	double left = 0.0;
	double right = 0.0;
	for (std::size_t at = 0; at < samples.size(); at += 2)
	{
		left += double{samples[at]} * double{samples[at]};
		right += double{samples[at + 1]} * double{samples[at + 1]};
	}
	return 10.0 * std::log10(left / right);
}


double Energy(std::span<const float> samples)
{
	double energy = 0.0;
	for (const float sample : samples)
		energy += double{sample} * double{sample};
	return energy;
}


// In the middle of a room of 8 m by 4 by 10, whose walls each give back as they are given, all alike if
// one.
void StandInRoom(
    AudioSystem &audio,
    const std::array<Acoustics::Absorption, Acoustics::Reflections::kWalls> &absorbs = {
        {{0.1f, 0.1f, 0.2f},
         {0.1f, 0.1f, 0.2f},
         {0.1f, 0.1f, 0.2f},
         {0.1f, 0.1f, 0.2f},
         {0.1f, 0.1f, 0.2f},
         {0.1f, 0.1f, 0.2f}}})
{
	const std::array rooms{Audio::HeardRoom{
	    .name = "room",
	    .sound = {.seconds = 0.6f},
	    .share = 1.0f,
	    .id = 1,
	    .walls = Audio::RoomWalls{.half = {4.0, 2.0, 5.0}, .absorbs = absorbs}}};
	audio.SetRooms(rooms);
	audio.SetRoomWays([](const glm::dvec3 &sound, std::uint64_t)
	                  { return Audio::RoomWay{.metres = glm::length(sound), .within = 1.0f}; });
}


std::vector<float> HearClick(const glm::dvec3 &from, bool headphones)
{
	System system;
	system.audio->SetHeadphones(headphones);
	system.audio->PlayStream(Click(), Bus::Effects, from, kNear);
	return system.Hear(2);
}
} // namespace


TEST_CASE("Headphones: off, the mix of a room of sounds is to the bit what it is with none")
{
	// Every way a sound is heard by: itself, its ring, its walls, an echo, a door, a helmet, and flat.
	const auto play = [](System &system, bool wears)
	{
		AudioSystem &audio = *system.audio;
		Audio::RoomWalls walls{.half = {4.0, 2.0, 5.0}};
		walls.absorbs.fill({0.1f, 0.1f, 0.2f});
		const std::array rooms{Audio::HeardRoom{
		    .name = "room", .sound = {.seconds = 0.6f}, .share = 0.7f, .id = 1, .walls = walls}};
		audio.SetRooms(rooms);
		audio.SetAir(Acoustics::AirState{});
		audio.SetSoundWays(
		    [](const glm::dvec3 &sound) -> std::optional<Audio::SoundWay>
		    {
			    if (sound.x < 2.5)
				    return std::nullopt;
			    return Audio::SoundWay{
			        .toward = {0.0, 0.0, -1.0}, .metres = 6.0, .turn = 0.5, .open = 1.0};
		    });
		audio.PlayStream(Tone(300.0), Bus::Effects, kBehind, kNear);
		audio.PlayStream(Tone(410.0), Bus::Voice, {3.0, 0.0, 1.0}, kNear);
		const Audio::SourceHandle walks =
		    audio.PlayStream(Tone(520.0), Bus::Effects, {-1.0, 0.0, 0.0}, kNear);
		const Audio::SourceHandle own =
		    audio.PlayStream(Tone(130.0), Bus::Voice, {0.0, 0.0, -0.1}, kNear);
		audio.SetInHelmet(own, true);
		audio.PlayFlat("audio/effects/tube-hum.wav", Bus::Effects, true);
		if (wears)
			audio.SetHeadphones(true);
		const std::vector<float> first = system.Hear(20);
		audio.SetHeadphones(false);
		system.Hear(20);
		const std::vector<float> then = system.Hear(
		    60,
		    [&](int frame)
		    {
			    audio.SetPosition(walks, {-1.0, 0.0, 0.05 * frame});
			    audio.SetListener({0.0, 0.0, 0.01 * frame}, Turned(0.02 * frame));
			    if (frame % 20 == 0)
				    audio.SetHelmet(frame % 40 == 0 ? "closed" : "");
		    });
		CHECK(audio.Problems() == 0);
		return std::pair{first, then};
	};
	System never;
	System once;
	const auto without = play(never, false);
	const auto with = play(once, true);
	CHECK(without.first != with.first);
	CHECK(without.second == with.second);
}


TEST_CASE("Headphones: a sound is heard from its side, and one behind is not one ahead")
{
	// By the two speakers there is no telling them apart.
	CHECK(HearClick(kAhead, false) == HearClick(kBehind, false));
	const std::vector<float> ahead = HearClick(kAhead, true);
	const std::vector<float> behind = HearClick(kBehind, true);
	CHECK(ahead != behind);
	CHECK(std::abs(LeftOver(ahead)) < 0.1);
	CHECK(std::abs(LeftOver(behind)) < 0.1);
	CHECK(LeftOver(HearClick(kLeft, true)) > 6.0);
	CHECK(LeftOver(HearClick(-kLeft, true)) < -6.0);

	// About as loud as it is by the speakers, wherever it is: a click is mostly highs, the least of
	// which come from behind.
	for (const glm::dvec3 from : {kAhead, kBehind, kLeft, glm::dvec3{0.0, 2.0, 0.0}})
	{
		CAPTURE(from.x);
		CAPTURE(from.y);
		CAPTURE(from.z);
		const double louder =
		    10.0 * std::log10(Energy(HearClick(from, true)) / Energy(HearClick(from, false)));
		CHECK(std::abs(louder) < 6.0);
	}

	// Of one who has turned about, it is the other way round.
	System turned;
	turned.audio->SetHeadphones(true);
	turned.audio->SetListener(glm::dvec3{0.0}, Turned(std::numbers::pi));
	turned.audio->PlayStream(Click(), Bus::Effects, kLeft, kNear);
	CHECK(LeftOver(turned.Hear(2)) < -6.0);
}


TEST_CASE(
    "Headphones: from every side a sound is as loud as the ears there have it, and no speaker's pan")
{
	const Acoustics::Ears ears{Core::ReadFile(JETTISON_ASSET_SOURCE_DIR "/audio/ears/dummy.bin")};
	const auto energies = [](std::span<const float> samples)
	{
		std::array<double, 2> energy{};
		for (std::size_t at = 0; at < samples.size(); ++at)
			energy[at % 2] += double{samples[at]} * double{samples[at]};
		return energy;
	};
	for (const double degrees : {0.0, 30.0, 60.0, 90.0, 120.0, 180.0, 270.0})
	{
		CAPTURE(degrees);
		const double turn = degrees * std::numbers::pi / 180.0;
		const auto heard =
		    energies(HearClick({2.0 * std::sin(turn), 0.0, -2.0 * std::cos(turn)}, true));
		const Acoustics::Ears::Side side =
		    ears.From({static_cast<float>(std::sin(turn)), 0.0f, static_cast<float>(std::cos(turn))});

		// Half of it by its distance and half on the mean of the speakers.
		for (std::size_t ear = 0; ear < 2; ++ear)
			CHECK(
			    std::sqrt(heard[ear]) ==
			    doctest::Approx(0.25 * std::sqrt(Energy(side.taps[ear]))).epsilon(0.02));
	}
}


TEST_CASE("Headphones: what a wall gives back comes to each ear from the wall's side")
{
	// A click ahead, and one wall that gives anything back, 4 m to the left.
	const auto back = [](bool headphones)
	{
		const auto hear = [&](std::size_t reflected)
		{
			System system;
			AudioSystem &audio = *system.audio;
			audio.SetHeadphones(headphones);
			audio.SetReflected(reflected);
			std::array<Acoustics::Absorption, Acoustics::Reflections::kWalls> absorbs;
			absorbs.fill({1.0f, 1.0f, 1.0f});
			absorbs[0] = {0.1f, 0.1f, 0.1f};
			StandInRoom(audio, absorbs);
			audio.PlayStream(Click(), Bus::Effects, {0.0, 0.0, -1.0}, kNear);
			std::vector<float> heard = system.Hear(3);
			CHECK(audio.Counters().reflected == std::min<std::size_t>(reflected, 1));
			return heard;
		};
		std::vector<float> with = hear(8);
		const std::vector<float> without = hear(0);
		for (std::size_t at = 0; at < with.size(); ++at)
			with[at] -= without[at];

		// When each ear has the loudest of it, past the first 10 ms, and how loud that is.
		std::array<std::pair<float, std::size_t>, 2> loudest{};
		for (std::size_t at = 960; at < with.size(); ++at)
			loudest[at % 2] = std::max(loudest[at % 2], std::pair{std::abs(with[at]), at / 2});
		return loudest;
	};
	const auto speakers = back(false);
	CHECK(speakers[0].second == speakers[1].second);
	const auto ears = back(true);
	const auto later = static_cast<double>(ears[1].second) - static_cast<double>(ears[0].second);
	CHECK(later > 28.0);
	CHECK(later < 40.0);
	CHECK(ears[0].first > 3.0f * ears[1].first);
}


TEST_CASE("Headphones: another head is heard at once and kept while they are off, and none is refused")
{
	System system;
	AudioSystem &audio = *system.audio;
	CHECK(audio.HeardByHead() == Audio::Head{});
	audio.SetHead({"small", {2.0f, 0.0f}});
	CHECK(audio.HeardByHead() == Audio::Head{"small", {1.3f, 0.5f}});
	audio.SetHead({"small", {std::numeric_limits<float>::quiet_NaN(), 1.0f}});
	CHECK(audio.HeardByHead().fit.size == 1.3f);
	CHECK_THROWS_AS(audio.SetHead({"nobody", {}}), std::invalid_argument);
	audio.SetHead({});
	audio.SetHeadphones(true);
	audio.PlayStream(Tone(700.0), Bus::Effects, kLeft, kNear);
	system.Hear(20);
	const std::vector<float> dummy = system.Hear(6);
	audio.SetHead({"large", {1.0f, 1.5f}});
	system.Hear(20);
	CHECK(LeftOver(system.Hear(6)) > LeftOver(dummy) + 2.0);
	audio.SetHead({});
	system.Hear(20);
	CHECK(LeftOver(system.Hear(6)) == doctest::Approx(LeftOver(dummy)).epsilon(0.01));
	CHECK(audio.Problems() == 0);
}


TEST_CASE("Headphones: a voice in the next room is heard from its door, and one at the ear from none")
{
	System system;
	system.audio->SetHeadphones(true);
	system.audio->SetSoundWays(
	    [](const glm::dvec3 &)
	    {
		    return std::optional{
		        Audio::SoundWay{.toward = {-1.0, 0.0, 0.0}, .metres = 4.0, .turn = 0.0, .open = 1.0}};
	    });
	system.audio->PlayStream(Click(), Bus::Voice, {3.0, 0.0, 0.0}, kNear);
	CHECK(LeftOver(system.Hear(2)) > 6.0);

	const std::vector<float> within = HearClick({-0.05, 0.0, 0.0}, true);
	CHECK(LeftOver(within) == doctest::Approx(0.0));
	CHECK(std::ranges::count_if(within, [](float sample) { return sample != 0.0f; }) == 2);
}


TEST_CASE("Headphones: a flat sound and the wearer's own in their helmet are as they were")
{
	const auto play = [](bool headphones, bool flat)
	{
		System system;
		system.audio->SetHeadphones(headphones);
		system.audio->SetHelmet("closed");
		if (flat)
			system.audio->PlayFlat("audio/effects/tube-hum.wav", Bus::Effects, true);
		else
			system.audio->SetInHelmet(
			    system.audio->PlayStream(Tone(300.0), Bus::Voice, {0.5, 0.0, 0.0}, kNear), true);
		system.Hear(10);
		return system.Hear(10);
	};
	for (const bool flat : {false, true})
	{
		CAPTURE(flat);
		CHECK(play(true, flat) == play(false, flat));
	}
}


TEST_CASE("Headphones: no step as the listener turns and walks, a sound goes by, or they go on and off")
{
	System system;
	AudioSystem &audio = *system.audio;
	audio.SetHeadphones(true);
	const Audio::SourceHandle tone = audio.PlayStream(Tone(200.0), Bus::Effects, kLeft, kNear);
	audio.SetDopplerFactor(0.0f);
	system.Hear(20);
	const float steady = Roughest(system.Hear(20));
	const auto rough = [&](const std::function<void(int)> &before)
	{ return Roughest(system.Hear(120, before)); };
	for (const double turns : {0.05, 0.5, 2.0})
	{
		CAPTURE(turns);
		CHECK(
		    rough(
		        [&](int frame)
		        {
			        audio.SetListener(
			            glm::dvec3{0.0}, Turned(2.0 * std::numbers::pi * turns * frame / 60.0));
		        }) < 1.5f * steady);
	}
	audio.SetListener(glm::dvec3{0.0}, kFacing);
	CHECK(
	    rough([&](int frame) { audio.SetPosition(tone, {-1.0, 0.0, 0.1 * (frame - 60)}); }) <
	    3.0f * steady);
	audio.SetPosition(tone, kLeft);
	system.Hear(20);

	// What is left is where a fade begins and ends.
	constexpr float kBend = 0.002f * 0.2f;
	CHECK(rough([&](int frame) { audio.SetHeadphones(frame / 10 % 2 == 0); }) < kBend);
	audio.SetHeadphones(true);
	CHECK(
	    rough(
	        [&](int frame)
	        {
		        const float fit = frame / 10 % 2 == 0 ? 0.8f : 1.2f;
		        audio.SetHead({frame / 20 % 2 == 0 ? "dummy" : "small", {fit, fit}});
	        }) < kBend);
	audio.SetHead({});
	CHECK(
	    rough([&](int frame) { audio.SetPosition(tone, frame / 15 % 2 == 0 ? kLeft : -kLeft); }) <
	    kBend);
}


TEST_CASE(
    "Headphones: with their ears missing or damaged it goes on by speakers, and one warning says so")
{
	const Test::Scratch scratch{"headphone-tests"};
	Vfs::FileSystem files;
	files.AddMount({"scratch", scratch.Directory(), false});
	AudioSystem audio{files, {.output = Audio::Output::None}};
	audio.PlayStream(Click(), Bus::Effects, kLeft, kNear);
	const Test::LogCapture log{"audio", Core::Severity::Warning};
	audio.SetHeadphones(true);
	CHECK_FALSE(audio.Headphones());
	CHECK(log.Messages().size() == 1);
	CHECK(log.Contains("audio/ears/dummy.bin"));
	scratch.Put("audio/ears/dummy.bin", "not a head");
	audio.SetHeadphones(true);
	CHECK_FALSE(audio.Headphones());
	CHECK(log.Messages().size() == 2);

	std::vector<float> heard(Audio::kMixChannels * kFrame);
	audio.Update();
	audio.Mix(heard);
	std::vector<float> speakers = HearClick(kLeft, false);
	speakers.resize(heard.size());
	CHECK(heard == speakers);
}


TEST_CASE("Headphones: they go on and off, and sounds come and go, as a device's thread mixes")
{
	System system{Audio::Output::Null};
	AudioSystem &audio = *system.audio;
	StandInRoom(audio);
	std::vector<Audio::SourceHandle> tones;
	for (int frame = 0; frame < 150; ++frame)
	{
		if (frame % 10 == 0)
			audio.SetHeadphones(frame % 20 == 0);
		const float fit = 0.7f + 0.004f * static_cast<float>(frame);
		audio.SetHead({frame / 25 % 2 == 0 ? "dummy" : "large", {fit, fit}});
		audio.SetListener(glm::dvec3{0.0}, Turned(0.1 * frame));
		tones.push_back(
		    audio.PlayStream(Tone(200.0), Bus::Effects, {std::sin(frame), 0.5, 1.0}, kNear));
		if (tones.size() > 8)
		{
			audio.Stop(tones.front(), frame % 2 == 0 ? 0.02f : 0.0f);
			tones.erase(tones.begin());
		}
		audio.Update();
		std::this_thread::sleep_for(std::chrono::milliseconds(4));
	}
	CHECK(audio.Problems() == 0);
}


TEST_CASE("Headphones benchmark: 40 sounds, by speakers and by the ears" * doctest::skip())
{
	std::printf("%-28s %10s %14s\n", "", "update us", "mix 10 ms us");
	for (const auto &[headphones, turns, walled] :
	     {std::tuple{false, false, false}, std::tuple{false, true, false},
	      std::tuple{true, false, false}, std::tuple{true, true, false}, std::tuple{false, false, true},
	      std::tuple{true, false, true}, std::tuple{true, true, true}})
	{
		System system;
		AudioSystem &audio = *system.audio;
		audio.SetHeadphones(headphones);
		if (walled)
			StandInRoom(audio);
		for (int sound = 0; sound < 40; ++sound)
			audio.PlayStream(
			    std::make_shared<Feed>([](std::uint64_t frame)
			                           { return frame % 100 < 50 ? 0.01f : -0.01f; }),
			    Bus::Effects, {std::sin(sound) * 3.0, 0.0, std::cos(sound) * 5.0}, kNear);
		std::vector<float> buffer(std::size_t{2} * Audio::kMixRate / 100);
		double update = std::numeric_limits<double>::max();
		double mix = std::numeric_limits<double>::max();
		for (int run = 0; run < 3000; ++run)
		{
			using Clock = std::chrono::steady_clock;
			using Microseconds = std::chrono::duration<double, std::micro>;
			audio.SetListener(glm::dvec3{0.0}, Turned(turns ? 0.05 * run : 0.0));
			const Clock::time_point begin = Clock::now();
			audio.Update();
			const Clock::time_point updated = Clock::now();
			audio.Mix(buffer);
			const Clock::time_point mixed = Clock::now();
			update = std::min(update, Microseconds{updated - begin}.count());
			mix = std::min(mix, Microseconds{mixed - updated}.count());
		}
		std::printf(
		    "%-10s %-17s %10.1f %14.1f\n", headphones ? "headphones" : "speakers",
		    std::format("{}{}", turns ? "turning" : "still", walled ? ", in a room" : "").c_str(),
		    update, mix);
	}
}
