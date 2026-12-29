#include <jettison/audio/AudioSystem.h>

#include <doctest/doctest.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <thread>
#include <vector>

#include <jettison/vfs/FileSystem.h>

#include "../src/MixClock.h"

using namespace Jettison;
using namespace std::chrono_literals;
using Audio::AudioSystem;
using Audio::Bus;
using Audio::MixClock;
using Audio::SourceHandle;

namespace
{
using Clock = std::chrono::steady_clock;

constexpr const char *kFilled = "ui/trade-filled.wav";


Vfs::FileSystem Sounds()
{
	Vfs::FileSystem files;
	files.AddMount({"sounds", std::filesystem::path(JETTISON_TEST_CONTENT_DIR) / "audio", false});
	return files;
}


Clock::duration Seconds(double seconds)
{
	return std::chrono::round<Clock::duration>(std::chrono::duration<double>{seconds});
}


void Mix(AudioSystem &audio, double seconds)
{
	std::vector<float> out(static_cast<std::size_t>(seconds * Audio::kMixRate) * Audio::kMixChannels);
	audio.Mix(out);
}
} // namespace


TEST_CASE("Mixer's clock: blocks asked for in bursts, late and by another crystal are evened out")
{
	// As a sound server asks: every 1024 frames of its own, by blocks of 480, from a card 100 parts in
	// a million fast, and up to 3 ms late.
	const Clock::time_point start{5000s};
	MixClock clock{Audio::kMixRate};
	std::uint64_t mixed = 0;
	double worst = 0.0;
	for (int burst = 0; burst < 3000; ++burst)
	{
		const double due = burst * 1024 / (Audio::kMixRate * 1.0001);
		const double late = 0.003 * (burst * 7 % 11) / 10.0;
		while (mixed < static_cast<std::uint64_t>(burst + 1) * 1024)
		{
			clock.Begin(mixed, start + Seconds(due + late));
			clock.End();
			mixed += 480;
		}
		if (burst < 300)
			continue;

		// What it says is steady to a fraction of a millisecond, and has a constant part, the bursts'.
		const double said = clock.FrameAt(start + Seconds(due)) / Audio::kMixRate;
		const double is = burst * 1024 / static_cast<double>(Audio::kMixRate);
		static double constant = said - is;
		worst = std::max(worst, std::abs(said - is - constant));
	}
	MESSAGE("steady to " << worst * 1000.0 << " ms, of blocks out by " << clock.Spread() * 1000.0);
	CHECK(worst < 0.0005);
	CHECK(clock.Spread() > 0.002);

	// The device stood still for a second, and the clock goes on from there at once.
	const double before = clock.FrameAt(start + 100s);
	clock.Begin(mixed, start + Seconds(3000 * 1024 / 48000.0 + 1.0));
	clock.End();
	CHECK(before - clock.FrameAt(start + 100s) == doctest::Approx(48000.0).epsilon(0.05));
}


TEST_CASE("Audio: where a sound was at a time is by that time, between blocks and ahead")
{
	const Vfs::FileSystem files = Sounds();
	AudioSystem audio(files, {.output = Audio::Output::None});
	Mix(audio, 0.25);
	const SourceHandle sound = audio.PlayFlat(kFilled, Bus::Effects, true);
	REQUIRE(audio.IsPlaying(sound));
	Mix(audio, 0.5);

	// The mixer began at the clock's epoch, and the sound a quarter of a second after.
	for (const double at : {0.25, 0.3, 0.3333, 0.75, 2.0})
	{
		CAPTURE(at);
		CHECK(
		    audio.PlayPositionAt(sound, Clock::time_point{Seconds(at)}) ==
		    doctest::Approx(at - 0.25).epsilon(1e-6));
	}
	CHECK(audio.PlayPositionAt(sound, Clock::time_point{}) == doctest::Approx(-0.25));
	CHECK(audio.PlayPosition(sound) == doctest::Approx(0.5));

	// One that rests, as nobody hears it, is where it would have been.
	audio.SetVolume(sound, 0.0f);
	for (int frame = 0; frame < 60; ++frame)
	{
		audio.Update();
		Mix(audio, 1.0 / 60.0);
	}
	REQUIRE(audio.Counters().resting == 1);
	CHECK(
	    audio.PlayPositionAt(sound, Clock::time_point{Seconds(1.5)}) ==
	    doctest::Approx(1.25).epsilon(1e-6));
	audio.Stop(sound);
	CHECK(audio.PlayPositionAt(sound, Clock::time_point{Seconds(1.5)}) == 0.0);
}


TEST_CASE("Audio: where a sound was at a time is the same whenever it is asked, as a device mixes")
{
	const Vfs::FileSystem files = Sounds();
	AudioSystem audio(files, {.output = Audio::Output::Null});
	const SourceHandle first = audio.PlayFlat(kFilled, Bus::Effects, true);
	std::this_thread::sleep_for(50ms);
	const SourceHandle second = audio.PlayFlat(kFilled, Bus::Effects, true);
	std::this_thread::sleep_for(50ms);
	const Clock::time_point struck = Clock::now();
	const auto apart = [&]
	{ return audio.PlayPositionAt(first, struck) - audio.PlayPositionAt(second, struck); };
	const double were = apart();
	CHECK(were > 0.02);
	int asked = 0;
	int wrong = 0;
	double least = audio.PlayPositionAt(first, struck);
	double most = least;
	while (Clock::now() < struck + 1s)
	{
		++asked;

		// Out by half a block or more, where the two were read on either side of one.
		wrong += std::abs(apart() - were) > 0.004 ? 1 : 0;
		const double place = audio.PlayPositionAt(first, struck);
		least = std::min(least, place);
		most = std::max(most, place);
	}
	audio.Update();
	MESSAGE(
	    asked << " asked; the place of one time went " << (most - least) * 1000.0
	          << " ms, of blocks out by " << audio.Counters().clockSpread * 1000.0);

	// One may fall where the device was held up, and its clock began anew.
	CHECK(wrong <= 2);
}
