#include <jettison/audio/AudioSystem.h>
#include <jettison/audio/MusicPieces.h>

#include <doctest/doctest.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <numbers>
#include <optional>
#include <random>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#include <jettison/core/Bytes.h>
#include <jettison/sim/DefinitionRegistry.h>
#include <jettison/test/Checks.h>
#include <jettison/test/Scratch.h>
#include <jettison/time/MusicClock.h>
#include <jettison/vfs/FileSystem.h>

#include "JackServer.h"

using namespace Jettison;
using Audio::AudioSystem;
using Audio::Output;
using Audio::SourceHandle;
using Time::MusicClock;

namespace
{
using Clock = std::chrono::steady_clock;

constexpr double kRate = Audio::kMixRate;
constexpr double kTempo = 120.0;
constexpr double kFirstBeat = 0.25;
constexpr double kPieceSeconds = 8.0;
constexpr int kBeats = 16;
constexpr double kFrame = 1.0 / 60.0;
constexpr const char *kPiece = "piece.wav";

// The frames that a mix is late by, one for each bus on the way: the music's and master's.
constexpr std::size_t kLate = 2;

// And those of a sound that is no music by a clock: one more, its own, for what has its pitch turned.
constexpr std::size_t kSoundLate = kLate + 1;


Clock::time_point At(double seconds)
{
	return Clock::time_point{
	    std::chrono::round<Clock::duration>(std::chrono::duration<double>{seconds})};
}


// A mono WAV of the mixer's rate, 16-bit.
std::string Wav(const std::vector<float> &samples)
{
	std::vector<std::byte> out;
	const auto add = [&](std::uint32_t value, std::size_t bytes)
	{ Core::AppendLittleEndian(out, value, bytes); };
	const auto text = [&](std::string_view word)
	{
		for (const char letter : word)
			out.push_back(static_cast<std::byte>(letter));
	};
	const auto bytes = static_cast<std::uint32_t>(samples.size() * 2);
	text("RIFF");
	add(36 + bytes, 4);
	text("WAVEfmt ");
	add(16, 4);
	add(1, 2);
	add(1, 2);
	add(Audio::kMixRate, 4);
	add(Audio::kMixRate * 2, 4);
	add(2, 2);
	add(16, 2);
	text("data");
	add(bytes, 4);
	for (const float sample : samples)
		add(static_cast<std::uint16_t>(static_cast<std::int16_t>(std::lround(sample * 32767.0f))), 2);
	return std::string{Core::AsText(out)};
}


// Eight seconds at 120, a loop: a tick on each crotchet from the first at a quarter of a second, over a
// tone.
std::vector<float> Ticks()
{
	constexpr std::size_t kTick = 24;
	std::vector<float> samples(static_cast<std::size_t>(kPieceSeconds * kRate));
	for (std::size_t at = 0; at < samples.size(); ++at)
		samples[at] = 0.1f * static_cast<float>(std::sin(
		                         2.0 * std::numbers::pi * 440.0 * static_cast<double>(at) / kRate));
	for (int beat = 0; beat < kBeats; ++beat)
		for (std::size_t at = 0; at < kTick; ++at)
			samples[static_cast<std::size_t>(std::lround((kFirstBeat + beat * 0.5) * kRate)) + at] +=
			    0.4f - 0.4f * static_cast<float>(
			                      std::cos(2.0 * std::numbers::pi * static_cast<double>(at) / kTick));
	return samples;
}


struct Scratch : Test::Scratch
{
	Scratch() : Test::Scratch{"music-tests"}
	{
		files.AddMount({"scratch", Directory(), false});
	}

	Vfs::FileSystem files;
};


Audio::AudioOptions Told(Output output = Output::None)
{
	return {
	    .output = output,
	    .pieces = {{kPiece, {.sound = kPiece, .tempo = kTempo, .firstBeat = kFirstBeat}}}};
}


// Mixes frame by frame, each with what the clock says as it begins, and has one side of it all.
std::vector<float> Mix(
    AudioSystem &audio, double from, double seconds,
    const std::function<const MusicClock *(double now)> &clock)
{
	std::vector<float> left;
	std::vector<float> out(static_cast<std::size_t>(std::lround(kFrame * kRate)) * 2);
	const int frames = static_cast<int>(std::lround(seconds / kFrame));
	for (int frame = 0; frame < frames; ++frame)
	{
		audio.SetMusicClock(clock(from + frame * kFrame));
		audio.Mix(out);
		audio.Update();
		for (std::size_t at = 0; at < out.size(); at += 2)
			left.push_back(out[at]);
	}
	return left;
}


// When a tick is that should be at that time, in seconds: the middle of what is quicker than a tone, in
// the millisecond and a half either side of where most of that is within 40 ms.
std::optional<double> TickNear(const std::vector<float> &samples, double time)
{
	constexpr std::ptrdiff_t kAbout = 1920;
	constexpr std::ptrdiff_t kTick = 72;
	constexpr double kLeast = 1e-5;
	const auto middle = static_cast<std::ptrdiff_t>(std::lround(time * kRate));
	const auto edge = [&](std::ptrdiff_t at)
	{
		if (at < 2 || at >= std::ssize(samples))
			return 0.0;
		const auto sample = [&](std::ptrdiff_t back)
		{ return static_cast<double>(samples[static_cast<std::size_t>(at - back)]); };
		const double value = sample(0) - 2.0 * sample(1) + sample(2);
		return value * value;
	};
	std::ptrdiff_t most = middle;
	for (std::ptrdiff_t at = middle - kAbout; at < middle + kAbout; ++at)
		most = edge(at) > edge(most) ? at : most;
	if (edge(most) < kLeast)
		return std::nullopt;
	double sum = 0.0;
	double weighted = 0.0;
	for (std::ptrdiff_t at = most - kTick; at <= most + kTick; ++at)
	{
		sum += edge(at);
		weighted += edge(at) * static_cast<double>(at);
	}
	return weighted / sum / kRate;
}

// By how much ticks are off, in milliseconds.
struct Errors
{
	double rms{0.0};
	double worst{0.0};
	int missing{0};
};


// Of the ticks from one crotchet to another, each when it should be, by where the piece's own begin.
Errors Off(
    const std::vector<float> &heard, const std::vector<float> &piece, int from, int to,
    const std::function<double(double place)> &when)
{
	Errors errors;
	for (int beat = from; beat < to; ++beat)
	{
		const double own = kFirstBeat + (beat % kBeats) * 0.5;
		const std::optional<double> at = TickNear(heard, when(beat));
		const std::optional<double> is = TickNear(piece, own);
		if (!at || !is)
		{
			++errors.missing;
			continue;
		}
		const double off = (*at - when(beat + (*is - own) * 2.0) - kLate / kRate) * 1000.0;
		errors.rms += off * off;
		errors.worst = std::max(errors.worst, std::abs(off));
	}
	errors.rms = std::sqrt(errors.rms / std::max(to - from - errors.missing, 1));
	return errors;
}


// Gear that leads: at 120 for four seconds, and then at another tempo, at once or over some seconds,
// with so much jitter in when it says so; and how far off what goes by it may be, at worst and at the
// end.
struct Gear
{
	std::string what;
	double tempo;
	double over;
	double jitter;
	double worst;
	double after;


	// Where the music is at a time, and its tempo.
	std::pair<double, double> At(double time) const
	{
		const double past = std::max(time - 4.0, 0.0);
		const double within = std::min(past, over);
		const double by = (tempo - kTempo) / 60.0;
		const double share = over > 0.0 ? within / over : (past > 0.0 ? 1.0 : 0.0);
		return {
		    time * 2.0 + by * (0.5 * share * within + (past - within)),
		    kTempo + (tempo - kTempo) * share};
	}


	// As one that is followed has it, each frame anew, and nothing before it has happened.
	void Tell(MusicClock &clock, double now, double noise) const
	{
		const auto [place, speed] = At(now);
		clock.Set(::At(now), std::max(place + noise * jitter * speed / 60.0, 0.0), speed);
	}


	double When(double place) const
	{
		double low = 0.0;
		double high = 60.0;
		while (high - low > 1e-7)
		{
			const double middle = 0.5 * (low + high);
			(At(middle).first < place ? low : high) = middle;
		}
		return low;
	}
};


std::vector<Gear> Gears()
{
	return {
	    {"steady", 120.0, 0.0, 0.0, 0.1, 0.1},         {"jitter of 1 ms", 120.0, 0.0, 0.001, 1.0, 1.0},
	    {"at once to 125", 125.0, 0.0, 0.0, 1.0, 0.1}, {"at once to 140", 140.0, 0.0, 0.0, 3.0, 0.1},
	    {"at once to 100", 100.0, 0.0, 0.0, 3.0, 0.1}, {"to 140 in 4 s", 140.0, 4.0, 0.0, 2.5, 0.1},
	    {"to 100 in 16 s", 100.0, 16.0, 0.0, 2.5, 0.1}};
}


// A stretcher as plain as can be, half as loud so that it is told from the engine's own: what it is
// given drawn out or pressed together by straight lines, for which it has to be given one frame ahead
// at the least, as late as it says it is.
struct PlainStretcher final : Audio::MusicStretcher
{
	explicit PlainStretcher(Delay itsDelay) : delay{itsDelay}, late(delay.made + 1)
	{
	}


	Delay Behind() const override
	{
		return delay;
	}


	void Begin(std::span<const float> before, double speed) override
	{
		++begun;
		wrong += before.size() != kLeadIn * 2 ? 1 : 0;
		speeds = {speed, speed};
		std::ranges::copy(before, had.begin());
		std::ranges::fill(late, 0.0f);
	}


	void Make(std::span<const float> given, std::span<float> made) override
	{
		wrong += made.size() > 128 || given.size() > 600 ? 1 : 0;
		std::ranges::copy(given, had.begin() + kLeadIn * 2);
		const double speed = static_cast<double>(given.size()) / static_cast<double>(made.size());
		speeds = {std::min(speeds.first, speed), std::max(speeds.second, speed)};
		for (std::size_t frame = 0; frame < made.size() / 2; ++frame)
		{
			// From as far back in what it had as it is given ahead.
			const double at =
			    static_cast<double>(kLeadIn - delay.given) + speed * static_cast<double>(frame);
			const auto whole = static_cast<std::size_t>(at);
			const float share = static_cast<float>(at - static_cast<double>(whole));
			late[(next + delay.made) % late.size()] =
			    0.5f * std::lerp(had[whole * 2], had[whole * 2 + 2], share);
			made[frame * 2] = made[frame * 2 + 1] = late[next];
			next = (next + 1) % late.size();
		}
		std::shift_left(
		    had.begin(), had.begin() + static_cast<std::ptrdiff_t>(kLeadIn * 2 + given.size()),
		    static_cast<std::ptrdiff_t>(given.size()));
	}

	Delay delay;
	int begun{0};
	int wrong{0};
	std::pair<double, double> speeds;
	std::vector<float> had = std::vector<float>(kLeadIn * 2 + 1024);
	std::vector<float> late;
	std::size_t next{0};
};


// How much of a second of a sound is at a pitch.
double Share(const std::vector<float> &samples, std::size_t from, double hertz)
{
	double cosine = 0.0;
	double sine = 0.0;
	double all = 0.0;
	for (std::size_t at = 0; at < Audio::kMixRate; ++at)
	{
		const double sample = samples[from + at];
		const double turn = 2.0 * std::numbers::pi * hertz * static_cast<double>(at) / kRate;
		cosine += sample * std::cos(turn);
		sine += sample * std::sin(turn);
		all += sample * sample;
	}
	return 2.0 * (cosine * cosine + sine * sine) / kRate / all;
}
} // namespace


TEST_CASE("Music by a clock: with none a piece is its file, to the bit, and other music is as it was")
{
	Scratch scratch;
	const std::vector<float> piece = Ticks();
	scratch.Put(kPiece, Wav(piece));
	scratch.Put("other.wav", Wav(piece));
	AudioSystem audio{scratch.files, Told()};
	const SourceHandle music = audio.PlayMusic(kPiece, false);
	REQUIRE(audio.Music() == music);
	const auto none = [](double) { return nullptr; };
	const std::vector<float> heard = Mix(audio, 0.0, 7.0, none);
	std::size_t apart = 0;
	for (std::size_t at = kLate; at < heard.size(); ++at)
		apart += heard[at] != static_cast<float>(std::lround(piece[at - kLate] * 32767.0f)) / 32768.0f
		             ? 1
		             : 0;
	CHECK(apart == 0);
	CHECK(audio.IsPlaying(music));
	(void)Mix(audio, 7.0, 1.1, none);
	CHECK_FALSE(audio.IsPlaying(music));
	CHECK(audio.Music() == SourceHandle{});
	CHECK(audio.Problems() == 0);

	// Music that says no tempo, under a clock, is what it is with no clock and no pieces.
	const auto other = [&](bool clocked)
	{
		MusicClock clock;
		clock.Set(At(0.0), 0.0, 90.0);
		AudioSystem plain{
		    scratch.files, clocked ? Told() : Audio::AudioOptions{.output = Output::None}};
		plain.PlayMusic("other.wav");
		return Mix(plain, 0.0, 9.0, [&](double) { return clocked ? &clock : nullptr; });
	};
	CHECK(other(true) == other(false));
}


TEST_CASE("Music by a clock: its beats are on the clock's at any tempo, its pitch going with it")
{
	Scratch scratch;
	const std::vector<float> piece = Ticks();
	scratch.Put(kPiece, Wav(piece));
	for (const double speed : {0.5, 0.8, 0.9, 0.98, 1.0, 1.003, 1.02, 1.1, 1.25, 2.0})
	{
		CAPTURE(speed);
		const double tempo = kTempo * speed;

		// It is told ahead, so that it begins to the sample, and goes on past the loop's end.
		constexpr double kBegins = 0.4003;
		MusicClock clock;
		clock.Set(At(kBegins), 0.0, tempo);
		AudioSystem audio{scratch.files, Told()};
		audio.PlayMusic(kPiece);
		const std::vector<float> heard = Mix(audio, 0.0, 12.0, [&](double) { return &clock; });
		const auto when = [&](double place) { return kBegins + place * 60.0 / tempo; };
		const Errors errors =
		    Off(heard, piece, 0, static_cast<int>((11.9 - kBegins) * tempo / 60.0), when);
		MESSAGE(speed, ": ", errors.rms, " ms, at worst ", errors.worst);
		CHECK(errors.missing == 0);
		CHECK(errors.worst < 0.1);
		CHECK(std::abs(audio.Counters().musicLate) < 0.0001);
		CHECK(Share(heard, 3 * std::size_t{Audio::kMixRate}, 440.0 * speed) > 0.5);
		CHECK(*std::ranges::max_element(heard.begin(), heard.begin() + 18000) == 0.0f);
	}
}


TEST_CASE("Music by a clock: jitter, steps and ramps of tempo are taken up with no jump")
{
	Scratch scratch;
	const std::vector<float> piece = Ticks();
	scratch.Put(kPiece, Wav(piece));

	for (const Gear &gear : Gears())
	{
		CAPTURE(gear.what);
		std::mt19937 random{5};
		std::normal_distribution<double> noise{0.0, 1.0};
		MusicClock clock;
		AudioSystem audio{scratch.files, Told()};
		audio.PlayMusic(kPiece);
		const std::vector<float> heard =
		    Mix(audio, 0.0, 28.0,
		        [&](double now)
		        {
			        gear.Tell(clock, now, noise(random));
			        return &clock;
		        });
		const auto when = [&](double place) { return gear.When(place); };
		const int last = static_cast<int>(gear.At(27.5).first);
		const Errors all = Off(heard, piece, 1, last, when);
		const Errors after = Off(heard, piece, last - 6, last, when);
		MESSAGE(gear.what, ": ", all.rms, " ms, at worst ", all.worst, "; at the end ", after.worst);
		CHECK(all.missing == 0);
		CHECK(all.worst < gear.worst);
		CHECK(after.worst < gear.after);
	}
}


TEST_CASE("Music by a clock: it is silent till there is a place, and jumps as the clock does alone")
{
	Scratch scratch;
	const std::vector<float> piece = Ticks();
	scratch.Put(kPiece, Wav(piece));
	AudioSystem audio{scratch.files, Told()};
	const SourceHandle music = audio.PlayMusic(kPiece);
	MusicClock clock;

	// Started at 1, stopped at 3 where it is, continued at 4, sent to the 9th crotchet at 6 as it runs,
	// and begun again at 7.
	const std::vector<std::pair<double, std::pair<double, double>>> said{
	    {1.0, {0.0, 120.0}}, {3.0, {4.0, 0.0}},   {4.0, {4.0, 120.0}},
	    {6.0, {9.0, 120.0}}, {7.0, {0.0, 120.0}}, {8.0, {2.01, 120.0}}};
	std::size_t next = 0;
	const std::vector<float> heard =
	    Mix(audio, 0.0, 10.0,
	        [&](double now)
	        {
		        // A frame late, as what comes in between two frames is.
		        if (next < said.size() && now > said[next].first)
		        {
			        clock.Set(At(said[next].first), said[next].second.first, said[next].second.second);
			        ++next;
		        }
		        return &clock;
	        });
	const auto loudest = [&](double from, double to)
	{
		const auto at = [&](double time)
		{ return heard.begin() + static_cast<std::ptrdiff_t>(time * kRate); };
		return std::abs(*std::ranges::max_element(
		    at(from), at(to), {}, [](float sample) { return std::abs(sample); }));
	};
	CHECK(loudest(0.0, 1.0) == 0.0f);
	CHECK(loudest(1.1, 1.4) > 0.09f);
	CHECK(loudest(3.05, 4.0) == 0.0f);
	CHECK(loudest(4.1, 4.4) > 0.09f);
	const auto off = [&](int from, int to, double begins)
	{
		const Errors errors =
		    Off(heard, piece, from, to, [&](double place) { return begins + place * 0.5; });
		return errors.missing > 0 ? 1000.0 : errors.worst;
	};
	CHECK(off(1, 4, 1.0) < 0.01);
	CHECK(off(5, 8, 2.0) < 0.01);
	CHECK(off(10, 11, 1.5) < 0.01);
	CHECK(off(1, 2, 7.0) < 0.01);

	// 5 ms on is no jump: it is taken up, a hundredth faster at the most.
	CHECK(off(3, 4, 6.995) < 5.0);
	CHECK(off(3, 4, 6.995) > 1.0);

	// None of it clicks: nowhere is it steeper than the tone, but at the ticks.
	std::size_t steep = 0;
	for (std::size_t at = 1; at < heard.size(); ++at)
		steep += std::abs(heard[at] - heard[at - 1]) > 0.12f ? 1 : 0;
	CHECK(steep == 0);

	// Its clock taken away, it goes on from there at its own tempo.
	const double before = audio.Counters().musicLate;
	const std::vector<float> after = Mix(audio, 10.0, 2.0, [](double) { return nullptr; });
	CHECK(std::abs(before) < 0.005);
	CHECK(audio.IsPlaying(music));
	CHECK(Share(after, 0, 440.0) > 0.5);
}


TEST_CASE("Music by a clock: one that does not loop ends by the clock, and a file that fails is let go")
{
	Scratch scratch;
	scratch.Put(kPiece, Wav(Ticks()));
	AudioSystem audio{scratch.files, Told()};
	MusicClock clock;
	clock.Set(At(0.0), 0.0, 240.0);
	const auto told = [&](double) { return &clock; };
	const SourceHandle music = audio.PlayMusic(kPiece, false);
	(void)Mix(audio, 0.0, 3.8, told);
	CHECK(audio.IsPlaying(music));
	(void)Mix(audio, 3.8, 0.2, told);
	CHECK_FALSE(audio.IsPlaying(music));
	CHECK(audio.Problems() == 0);

	// Another fades over it as music does, and one that is not there leaves it be.
	const SourceHandle first = audio.PlayMusic(kPiece);
	const SourceHandle second = audio.PlayMusic(kPiece, true, 0.5f);
	CHECK(audio.Playing() == 2);
	(void)Mix(audio, 4.0, 0.6, told);
	CHECK_FALSE(audio.IsPlaying(first));
	std::filesystem::remove(scratch.Directory() / kPiece);
	CHECK(audio.PlayMusic("missing.wav") == SourceHandle{});
	CHECK(audio.Music() == second);
}


TEST_CASE(
    "Music by a clock: what a piece says of itself is read, and refused by name where it is no good")
{
	Audio::RegisterMusicPieces();
	Scratch scratch;
	const auto read = [&]
	{
		Sim::DefinitionRegistry definitions{scratch.files};
		definitions.Load<Audio::MusicPiece>(
		    Audio::kMusicPieceDirectory, Serialise::FormatVersion{Audio::kMusicPieceVersion});
		return Audio::MusicPiecesOf(definitions);
	};
	scratch.Put("defs/music/a.yaml", "version: 1\nsound: a.flac\ntempo: 96.5\nfirstBeat: 0.2\n");
	const Audio::MusicPieces pieces = read();
	REQUIRE(pieces.size() == 1);
	CHECK(pieces.at("a.flac").tempo == 96.5);
	CHECK(pieces.at("a.flac").firstBeat == 0.2);
	const auto refusal = [&](const char *pText)
	{
		scratch.Put("defs/music/b.yaml", pText);
		return Test::Refusal(read);
	};
	CHECK(refusal("version: 1\ntempo: 90\n") == "defs/music/b: names no sound");
	CHECK(refusal("version: 1\nsound: b.flac\n") == "defs/music/b: says no tempo");
	CHECK(
	    refusal("version: 1\nsound: a.flac\ntempo: 90\n") ==
	    "defs/music/b: another is of 'a.flac' too");
	CHECK_FALSE(refusal("version: 1\nsound: b.flac\ntempo: -3\n").empty());
}


TEST_CASE(
    "Music by a clock: a game's own stretcher is given the piece, and is on the clock however late it "
    "is")
{
	Scratch scratch;
	const std::vector<float> piece = Ticks();
	scratch.Put(kPiece, Wav(piece));
	using Delay = Audio::MusicStretcher::Delay;
	for (const Delay delay : {Delay{1, 0}, Delay{1, 40}, Delay{2880, 4320}, Delay{8192, 8192}})
		for (const double speed : {0.8, 0.98, 1.0, 1.25, 2.0})
		{
			CAPTURE(delay.made);
			CAPTURE(speed);
			MusicClock clock;
			clock.Set(At(0.4003), 0.0, kTempo * speed);
			AudioSystem audio{scratch.files, Told()};
			const auto pStretcher = std::make_shared<PlainStretcher>(delay);
			audio.PlayMusic(kPiece, true, 0.0f, pStretcher);
			const std::vector<float> heard = Mix(audio, 0.0, 12.0, [&](double) { return &clock; });
			const Errors errors =
			    Off(heard, piece, 3, static_cast<int>(11.5 * 2.0 * speed),
			        [&](double place) { return 0.4003 + place * 0.5 / speed; });
			CHECK(errors.missing == 0);
			CHECK(errors.worst < 0.1);
			CHECK(std::abs(audio.Counters().musicLate) < 0.0001);
			CHECK(pStretcher->begun == (speed == 1.0 ? 0 : 1));
			CHECK(pStretcher->wrong == 0);

			// Half as loud where it is the stretcher's.
			const float loudest = *std::max_element(heard.begin() + 96000, heard.end());
			CHECK(loudest == doctest::Approx(speed == 1.0 ? 0.9f : 0.45f).epsilon(0.12));
		}

	// Through a step and a ramp of tempo, back to its own, where it is the file again, and a jump.
	const auto pStretcher = std::make_shared<PlainStretcher>(Delay{2880, 4320});
	AudioSystem audio{scratch.files, Told()};
	audio.PlayMusic(kPiece, true, 0.0f, pStretcher);
	MusicClock clock;
	clock.Set(At(0.0), 0.0, 120.0);
	const std::vector<float> heard =
	    Mix(audio, 0.0, 30.0,
	        [&](double now)
	        {
		        if (std::abs(now - 4.0) < 0.001)
			        clock.SetTempo(At(now), 140.0);
		        if (now > 8.0 && now < 12.0)
			        clock.SetTempo(At(now), 140.0 - 5.0 * (now - 8.0));
		        if (std::abs(now - 12.0) < 0.001)
			        clock.SetTempo(At(now), 120.0);
		        if (std::abs(now - 20.0) < 0.001)
			        clock.Set(At(now), 5.0, 100.0);
		        return &clock;
	        });
	const auto off = [&](int from, int to)
	{
		return Off(
		    heard, piece, from, to,
		    [&](double place)
		    {
			    const auto at = clock.TimeOf(place);
			    return std::chrono::duration<double>{(at ? *at : At(0.0)).time_since_epoch()}.count();
		    });
	};
	const Errors last = off(7, 20);
	MESSAGE("stretched, after a jump: ", last.rms, " ms, at worst ", last.worst);
	CHECK(last.missing == 0);
	CHECK(last.worst < 0.1);
	CHECK(pStretcher->begun == 2);
	CHECK(pStretcher->speeds.first < 0.86);
	CHECK(*std::max_element(heard.begin() + 16 * 48000, heard.begin() + 19 * 48000) > 0.8f);

	CHECK_THROWS_AS(
	    audio.PlayMusic(kPiece, true, 0.0f, std::make_shared<PlainStretcher>(Delay{0, 8193})),
	    std::invalid_argument);
}


TEST_CASE("Music by a clock: JACK's delay is counted, so that it is heard when the clock has it")
{
	Scratch scratch;
	const std::vector<float> piece = Ticks();
	scratch.Put(kPiece, Wav(piece));
	JackServer server;
	constexpr double kDelay = 0.2;
	for (const char *pPort : {"card:playback_1", "card:playback_2"})
		server.jack.Find(pPort)->latency = static_cast<std::uint32_t>(kDelay * kRate);
	AudioSystem audio{scratch.files, Told(Output::Jack)};

	// Decoded before it is played, and shared: these cycles go by faster than the job thread decodes.
	audio.PlayFlat(kPiece, Audio::Bus::Effects, true, 0.0f);
	audio.PlayMusic(kPiece);
	const auto seconds = [](Clock::time_point time)
	{ return std::chrono::duration<double>{time.time_since_epoch()}.count(); };

	// Cycles of 480 frames, 10 ms to the microsecond.
	const double began = seconds(server.at);
	MusicClock clock;
	clock.Set(server.at + std::chrono::seconds{1}, 0.0, kTempo);
	std::vector<float> heard;
	for (int cycle = 0; cycle < 500; ++cycle)
	{
		audio.SetMusicClock(&clock);
		const std::vector<float> more = server.Run(1, 480);
		heard.insert(heard.end(), more.begin(), more.end());
		audio.Update();
	}

	// By when each frame left the card.
	const Errors errors =
	    Off(heard, piece, 0, 6,
	        [&](double place) { return seconds(*clock.TimeOf(place)) - began - kDelay; });
	CHECK(errors.missing == 0);
	CHECK(errors.worst < 0.1);
}


TEST_CASE("Music by a clock: as a device mixes, it is told and changed by another thread")
{
	Scratch scratch;
	scratch.Put(kPiece, Wav(Ticks()));
	AudioSystem audio{scratch.files, Told(Output::Null)};
	MusicClock clock;
	const Clock::time_point start = Clock::now();
	clock.Set(start, 0.0, kTempo);
	for (int turn = 0; turn < 150; ++turn)
	{
		if (turn % 50 == 0)
			audio.PlayMusic(kPiece, true, 0.1f);
		if (turn % 20 == 10)
			clock.SetTempo(Clock::now(), turn % 40 == 10 ? 132.0 : kTempo);
		audio.SetMusicClock(turn % 70 == 69 ? nullptr : &clock);
		audio.Update();
		std::this_thread::sleep_for(std::chrono::milliseconds{5});
	}
	CHECK(audio.Problems() == 0);
	CHECK(audio.IsPlaying(audio.Music()));
}


TEST_CASE("Sounds at a set time: the first sample is the mix's at that time, whatever the blocks")
{
	Scratch scratch;
	std::vector<float> click(480);
	click[0] = 0.5f;
	scratch.Put("click.wav", Wav(click));
	scratch.Put("tone.wav", Wav(Ticks()));
	constexpr std::array kTimes{0.0, 0.25, 0.2501, 0.7071, 1.0 / 3.0, 0.9};
	for (const std::size_t block :
	     {std::size_t{1}, std::size_t{37}, std::size_t{800}, std::size_t{4096}})
	{
		CAPTURE(block);
		AudioSystem audio{scratch.files, Told()};
		std::vector<SourceHandle> waiting;
		for (const double time : kTimes)
			waiting.push_back(audio.PlayFlat(
			    "click.wav", Audio::Bus::Effects, false, 1.0f, Audio::Due{.at = At(time)}));
		CHECK(audio.PlayPosition(waiting[1]) == 0.0);
		CHECK(audio.PlayPositionAt(waiting[1], At(0.0)) == doctest::Approx(-0.25));
		std::vector<float> heard;
		std::vector<float> out(block * 2);
		while (heard.size() < 48000)
		{
			audio.Mix(out);
			audio.Update();
			for (std::size_t at = 0; at < out.size(); at += 2)
				heard.push_back(out[at]);
		}
		for (const double time : kTimes)
		{
			CAPTURE(time);
			const auto at = static_cast<std::size_t>(std::llround(time * kRate)) + kSoundLate;
			CHECK(heard[at] == doctest::Approx(0.5).epsilon(0.001));
			CHECK(std::abs(heard[at - 1]) < 0.001f);
			CHECK(std::abs(heard[at + 1]) < 0.001f);
		}
		CHECK(std::ranges::none_of(waiting, [&](SourceHandle one) { return audio.IsPlaying(one); }));
		CHECK(audio.Problems() == 0);
	}

	// One that waits changes nothing of the rest, to the bit, and nor does one taken back.
	const auto with = [&](bool waits, bool taken)
	{
		AudioSystem audio{scratch.files, Told()};
		audio.PlayFlat("tone.wav", Audio::Bus::Effects);
		const SourceHandle one = waits ? audio.Play(
		                                     "click.wav", Audio::Bus::Effects, {1.0, 0.0, 0.0}, false,
		                                     {}, 1.0f, 0.0f, Audio::Due{.at = At(taken ? 0.5 : 3.0)})
		                               : SourceHandle{};
		std::vector<float> heard = Mix(audio, 0.0, 0.4, [](double) { return nullptr; });
		CHECK(audio.IsPlaying(one) == waits);
		CHECK(audio.Heard().empty());
		if (taken)
			audio.Stop(one, 0.5f);
		CHECK(audio.IsPlaying(one) == (waits && !taken));
		const std::vector<float> after = Mix(audio, 0.4, 1.0, [](double) { return nullptr; });
		heard.insert(heard.end(), after.begin(), after.end());
		return heard;
	};
	const std::vector<float> plain = with(false, false);
	CHECK(with(true, false) == plain);
	CHECK(with(true, true) == plain);
}


TEST_CASE("Sounds at a set time: on the beat of a clock that jitters, steps and ramps")
{
	Scratch scratch;
	std::vector<float> tick;
	for (int at = 0; at < 24; ++at)
		tick.push_back(0.4f - 0.4f * static_cast<float>(std::cos(2.0 * std::numbers::pi * at / 24.0)));
	tick.resize(480);
	scratch.Put("tick.wav", Wav(tick));
	std::vector<float> alone(4800);
	std::ranges::copy(tick, alone.begin() + 2400);
	const double middle = TickNear(alone, 0.05).value() - 0.05;
	for (const Gear &gear : Gears())
	{
		CAPTURE(gear.what);
		std::mt19937 random{5};
		std::normal_distribution<double> noise{0.0, 1.0};
		MusicClock clock;
		AudioSystem audio{scratch.files, Told()};
		int given = 1;
		const std::vector<float> heard =
		    Mix(audio, 0.0, 28.0,
		        [&](double now)
		        {
			        gear.Tell(clock, now, noise(random));

			        // Four crotchets ahead, so each is there for what the tempo does meanwhile.
			        for (; given < gear.At(now).first + 4.0; ++given)
				        audio.PlayFlat(
				            "tick.wav", Audio::Bus::Effects, false, 1.0f,
				            Audio::Due{.at = static_cast<double>(given)});
			        return &clock;
		        });
		Errors errors;
		const int last = static_cast<int>(gear.At(27.5).first);
		for (int beat = 1; beat < last; ++beat)
		{
			const std::optional<double> at = TickNear(heard, gear.When(beat));
			if (!at)
			{
				++errors.missing;
				continue;
			}
			const double off = (*at - gear.When(beat) - middle - kSoundLate / kRate) * 1000.0;
			errors.rms += off * off / (last - 1);
			errors.worst = std::max(errors.worst, std::abs(off));
		}
		MESSAGE("set, ", gear.what, ": ", std::sqrt(errors.rms), " ms, at worst ", errors.worst);
		CHECK(errors.missing == 0);

		// As far off as the clock was when it was last asked, which evens out nothing.
		CHECK(errors.worst < (gear.jitter > 0.0 ? 3.5 : 0.15));
	}
}


TEST_CASE("Sounds at a set time: one is moved, held, late or taken back as the music's clock goes")
{
	Scratch scratch;
	scratch.Put("tick.wav", Wav(std::vector<float>(4800, 0.5f)));
	AudioSystem audio{scratch.files, Told()};
	MusicClock clock;
	const MusicClock *pClock = nullptr;
	double now = 0.0;
	const auto run = [&](double seconds)
	{
		const std::vector<float> heard = Mix(audio, now, seconds, [&](double) { return pClock; });
		now += seconds;
		const auto first = std::ranges::find_if(heard, [](float sample) { return sample > 0.1f; });
		return first == heard.end()
		           ? -1.0
		           : now - seconds + static_cast<double>(first - heard.begin()) / kRate;
	};
	const auto give = [&](double place, bool drops)
	{
		return audio.PlayFlat(
		    "tick.wav", Audio::Bus::Effects, false, 1.0f, Audio::Due{.at = place, .dropsLate = drops});
	};
	const auto near = [](double time) { return doctest::Approx(time).epsilon(0.0005); };

	// With no clock it waits, and then for the place, a stop and a tempo in between.
	const SourceHandle held = give(8.0, true);
	CHECK(run(1.0) == -1.0);
	clock.Set(At(1.0), 0.0, 120.0);
	pClock = &clock;
	CHECK(run(1.0) == -1.0);
	clock.Set(At(2.0), 2.0, 0.0);
	CHECK(run(5.0) == -1.0);
	CHECK(audio.IsPlaying(held));
	clock.Set(At(7.0), 2.0, 240.0);
	CHECK(run(2.0) == near(8.5));
	CHECK_FALSE(audio.IsPlaying(held));

	// Passed by a jump: let go, or at once.
	clock.Set(At(9.0), 10.0, 120.0);
	const SourceHandle drops = give(14.0, true);
	CHECK(run(0.5) == -1.0);
	CHECK(audio.IsPlaying(drops));
	clock.Set(At(9.5), 16.0, 120.0);
	CHECK(run(0.5) == -1.0);
	CHECK_FALSE(audio.IsPlaying(drops));
	give(20.0, false);
	CHECK(run(0.5) == -1.0);
	clock = {};
	clock.Set(At(10.5), 24.0, 120.0);
	CHECK(run(0.5) == near(10.5));

	// Given late by a time.
	CHECK(
	    audio.PlayFlat(
	        "tick.wav", Audio::Bus::Effects, false, 1.0f,
	        Audio::Due{.at = At(10.9), .dropsLate = true}) == SourceHandle{});
	audio.PlayFlat("tick.wav", Audio::Bus::Effects, false, 1.0f, Audio::Due{.at = At(10.9)});
	CHECK(run(0.5) == near(11.0));

	// Taken back; and one that has begun is stopped as any other.
	audio.Stop(give(27.0, false));
	const SourceHandle begun = give(28.0, false);
	CHECK(run(1.05) == near(12.5));
	CHECK(audio.IsPlaying(begun));
	audio.Stop(begun, 0.01f);
	(void)run(0.05);
	CHECK_FALSE(audio.IsPlaying(begun));
	CHECK(audio.Playing() == 0);
	CHECK(audio.Problems() == 0);
}


TEST_CASE(
    "Sounds at a set time: JACK's delay is counted, and a device's mix is not met as one is moved")
{
	Scratch scratch;
	std::vector<float> click(480);
	click[0] = 0.5f;
	scratch.Put("click.wav", Wav(click));
	{
		JackServer server;
		for (const char *pPort : {"card:playback_1", "card:playback_2"})
			server.jack.Find(pPort)->latency = 9600;
		AudioSystem audio{scratch.files, Told(Output::Jack)};
		const Clock::time_point began = server.at;
		(void)server.Run(1, 480);
		audio.PlayFlat(
		    "click.wav", Audio::Bus::Effects, false, 1.0f,
		    Audio::Due{.at = began + std::chrono::seconds{1}});
		std::vector<float> heard(480);
		for (int cycle = 0; cycle < 100; ++cycle)
		{
			audio.Update();
			const std::vector<float> more = server.Run(1, 480);
			heard.insert(heard.end(), more.begin(), more.end());
		}

		// 0.2 s before it is to be heard it left for the card.
		const auto most = std::ranges::max_element(heard) - heard.begin();
		CHECK(std::abs(static_cast<double>(most) - 0.8 * kRate - kSoundLate) <= 1.0);
	}
	AudioSystem audio{scratch.files, Told(Output::Null)};
	MusicClock clock;
	clock.Set(Clock::now(), 0.0, 600.0);
	std::vector<SourceHandle> given;
	for (int turn = 0; turn < 200; ++turn)
	{
		clock.SetTempo(Clock::now(), turn % 2 == 0 ? 640.0 : 560.0);
		given.push_back(audio.PlayFlat(
		    "click.wav", Audio::Bus::Effects, false, 1.0f,
		    Audio::Due{.at = *clock.PlaceAt(Clock::now()) + turn % 5, .dropsLate = turn % 3 == 0}));
		if (turn % 7 == 0)
			audio.Stop(given[given.size() / 2]);
		audio.SetMusicClock(&clock);
		audio.Update();
		std::this_thread::sleep_for(std::chrono::milliseconds{3});
	}
	CHECK(audio.Problems() == 0);
}


TEST_CASE("Music benchmark: a piece by a clock, and beside it 40 sounds" * doctest::skip())
{
	Scratch scratch;
	scratch.Put(kPiece, Wav(Ticks()));
	constexpr int kBlocks = 2000;
	const auto cost = [&](bool told, double speed, int sounds)
	{
		AudioSystem audio{scratch.files, told ? Told() : Audio::AudioOptions{.output = Output::None}};
		if (speed > 0.0)
			audio.PlayMusic(kPiece);
		for (int sound = 0; sound < sounds; ++sound)
			audio.Play(kPiece, Audio::Bus::Effects, {1.0, 0.0, 0.1 * sound}, true);
		MusicClock clock;
		clock.Set(At(0.0), 0.0, kTempo * std::max(speed, 1.0));
		std::vector<float> out(960);
		std::vector<double> took;
		for (int block = 0; block < kBlocks; ++block)
		{
			audio.SetMusicClock(told ? &clock : nullptr);
			audio.Update();
			const Clock::time_point before = Clock::now();
			audio.Mix(out);
			took.push_back(std::chrono::duration<double, std::micro>{Clock::now() - before}.count());
		}
		std::ranges::sort(took);
		return std::pair{took[kBlocks / 2], took[kBlocks * 99 / 100]};
	};
	const auto say = [](const char *pWhat, std::pair<double, double> micros)
	{
		MESSAGE(
		    std::string{pWhat}, ": ", micros.first, " us for each 10 ms, 99 in 100 under ",
		    micros.second);
	};
	say("nothing", cost(false, 0.0, 0));
	say("40 sounds", cost(false, 0.0, 40));
	say("the piece, as it is", cost(false, 1.0, 0));
	say("by a clock at its own tempo", cost(true, 1.0, 0));
	say("by a clock a tenth faster", cost(true, 1.1, 0));
}
