#include <jettison/acoustics/Ears.h>
#include <jettison/core/File.h>

#include <doctest/doctest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <numbers>
#include <span>
#include <stdexcept>
#include <vector>

using namespace Jettison;
using namespace Jettison::Acoustics;

namespace
{
constexpr double kPi = std::numbers::pi;
constexpr Toward kAhead{0.0f, 0.0f, 1.0f};
constexpr Toward kBehind{0.0f, 0.0f, -1.0f};
constexpr Toward kLeft{-1.0f, 0.0f, 0.0f};
constexpr Toward kRight{1.0f, 0.0f, 0.0f};


std::vector<std::byte> File()
{
	return Core::ReadFile(JETTISON_ASSET_SOURCE_DIR "/audio/ears.bin");
}


// How loud a filter has a pitch, as a power.
double PowerAt(const std::array<float, Ears::kTaps> &taps, double hertz)
{
	double cosine = 0.0;
	double sine = 0.0;
	for (std::size_t tap = 0; tap < taps.size(); ++tap)
	{
		const double turn = 2.0 * kPi * hertz * static_cast<double>(tap) / kRate;
		cosine += double{taps[tap]} * std::cos(turn);
		sine += double{taps[tap]} * std::sin(turn);
	}
	return cosine * cosine + sine * sine;
}


double Decibels(double power)
{
	return 10.0 * std::log10(power);
}


// How loud an ear hears a tenth of the pitches between two, together.
double Band(const std::array<float, Ears::kTaps> &taps, double from, double to)
{
	double power = 0.0;
	for (int at = 0; at < 10; ++at)
		power += PowerAt(taps, from + (to - from) * at / 9.0) / 10.0;
	return Decibels(power);
}


std::vector<float> Tone(double hertz, std::size_t frames)
{
	std::vector<float> stereo(frames * kChannels);
	for (std::size_t frame = 0; frame < frames; ++frame)
		stereo[frame * kChannels] = stereo[frame * kChannels + 1] =
		    static_cast<float>(0.2 * std::sin(2.0 * kPi * hertz * static_cast<double>(frame) / kRate));
	return stereo;
}


Toward Round(double turn)
{
	return {static_cast<float>(std::sin(turn)), 0.0f, static_cast<float>(std::cos(turn))};
}
} // namespace


TEST_CASE("Ears: a sound from a side is sooner and louder in that ear, and the two sides are mirrored")
{
	const Ears ears{File()};
	const Ears::Side left = ears.From(kLeft);
	const Ears::Side right = ears.From(kRight);
	for (std::size_t ear = 0; ear < kChannels; ++ear)
	{
		CHECK(left.taps[ear] == right.taps[1 - ear]);
		CHECK(left.delays[ear] == right.delays[1 - ear]);
	}

	// A head's width later, as every study of it has: 0.6 to 0.8 ms.
	const float later = (left.delays[1] - left.delays[0]) / kRate * 1000.0f;
	CHECK(later > 0.6f);
	CHECK(later < 0.8f);
	CHECK(Band(left.taps[0], 4000.0, 8000.0) - Band(left.taps[1], 4000.0, 8000.0) > 12.0);

	const Ears::Side ahead = ears.From(kAhead);
	CHECK(ahead.taps[0] == ahead.taps[1]);
	CHECK(ahead.delays[0] == ahead.delays[1]);
}


TEST_CASE("Ears: what is behind is duller than what is ahead, and what is above is neither")
{
	const Ears ears{File()};
	const auto highs = [&](const Toward &toward)
	{ return Band(ears.From(toward).taps[0], 9000.0, 14000.0); };
	const auto lows = [&](const Toward &toward)
	{ return Band(ears.From(toward).taps[0], 100.0, 400.0); };
	CHECK(highs(kAhead) - highs(kBehind) > 3.0);
	CHECK(lows(kAhead) == doctest::Approx(lows(kBehind)).epsilon(0.2));
	CHECK(std::abs(highs(kAhead) - highs({0.0f, 1.0f, 0.0f})) > 1.0);
	CHECK(std::abs(highs(kBehind) - highs({0.0f, 1.0f, 0.0f})) > 1.0);
}


TEST_CASE("Ears: from all sides together a sound is as loud as it is, at any pitch")
{
	const Ears ears{File()};
	for (const double hertz : {100.0, 300.0, 1000.0, 3000.0, 6000.0, 10000.0, 15000.0})
	{
		CAPTURE(hertz);
		double power = 0.0;
		double weight = 0.0;
		for (int up = -8; up <= 8; ++up)
			for (int round = 0; round < 36; ++round)
			{
				const double height = up * kPi / 18.0;
				const double turn = round * kPi / 18.0;
				const auto side = ears.From(
				    {static_cast<float>(std::cos(height) * std::sin(turn)),
				     static_cast<float>(std::sin(height)),
				     static_cast<float>(std::cos(height) * std::cos(turn))});
				power += std::cos(height) * PowerAt(side.taps[0], hertz);
				weight += std::cos(height);
			}
		CHECK(std::abs(Decibels(power / weight)) < 1.5);
	}
}


TEST_CASE("Ears: no side is far from the next, right round, over the top and down to the head's middle")
{
	const Ears ears{File()};
	const auto apart = [](const Ears::Side &a, const Ears::Side &b)
	{
		float most = 0.0f;
		for (std::size_t ear = 0; ear < kChannels; ++ear)
		{
			most = std::max(most, 0.02f * std::abs(a.delays[ear] - b.delays[ear]));
			for (std::size_t tap = 0; tap < Ears::kTaps; ++tap)
				most = std::max(most, std::abs(a.taps[ear][tap] - b.taps[ear][tap]));
		}
		return most;
	};
	constexpr int kSteps = 1440;
	float most = 0.0f;
	for (int step = 0; step < kSteps; ++step)
	{
		const double turn = 2.0 * kPi * step / kSteps;
		const double next = 2.0 * kPi * (step + 1) / kSteps;
		most = std::max(most, apart(ears.From(Round(turn)), ears.From(Round(next))));
		const auto over = [&](double at)
		{
			return ears.From(
			    {0.3f, static_cast<float>(std::sin(at)), static_cast<float>(std::cos(at))});
		};
		most = std::max(most, apart(over(turn), over(next)));
	}
	CHECK(most < 0.08f);

	const Ears::Side within = ears.From({});
	CHECK(within.taps[0] == within.taps[1]);
	CHECK(within.taps[0][0] == 1.0f);
	CHECK(std::count(within.taps[0].begin(), within.taps[0].end(), 0.0f) == Ears::kTaps - 1);
	CHECK(within.delays[0] == within.delays[1]);
	CHECK(apart(within, ears.From({0.001f, 0.0f, 0.0f})) < 0.01f);
}


TEST_CASE("Ears: a file of another length, or an ear that hears too soon or too late, is refused")
{
	std::vector<std::byte> bytes = File();
	CHECK_THROWS_AS(Ears{std::span{bytes}.first(bytes.size() - 2)}, std::runtime_error);
	CHECK_THROWS_AS(Ears{{}}, std::runtime_error);
	const std::byte before = bytes[1];
	for (const std::byte high : {std::byte{0x7f}, std::byte{0x80}, std::byte{0}})
	{
		bytes[1] = high;
		CHECK_THROWS_AS(Ears{bytes}, std::runtime_error);
	}
	bytes[1] = before;
	CHECK_NOTHROW(Ears{bytes});
}


TEST_CASE("Ear filter: with no ears a sound is as it was, to the bit, before them and after")
{
	const Ears ears{File()};
	const std::vector<float> tone = Tone(440.0, 4800);
	std::vector<float> heard = tone;
	EarFilter filter;
	filter.Process(heard, nullptr, kLeft);
	CHECK(heard == tone);
	filter.Process(heard, &ears, kLeft);
	CHECK(heard != tone);
	heard = tone;
	filter.Process(heard, nullptr, kLeft);
	CHECK(heard != tone);
	heard = tone;
	filter.Process(heard, nullptr, kLeft);
	CHECK(heard == tone);
}


TEST_CASE("Ear filter: a click comes to each ear as its side says, however the mix is cut up")
{
	const Ears ears{File()};
	const Toward toward = Round(0.7);
	const Ears::Side side = ears.From(toward);
	for (const std::size_t cut : {std::size_t{480}, std::size_t{128}, std::size_t{37}, std::size_t{1}})
	{
		CAPTURE(cut);
		EarFilter filter;
		std::vector<float> stereo(480 * kChannels);
		stereo[0] = stereo[1] = 1.0f;
		for (std::size_t from = 0; from < 480; from += cut)
			filter.Process(
			    std::span{stereo}.subspan(from * kChannels, std::min(cut, 480 - from) * kChannels),
			    &ears, toward);
		for (std::size_t ear = 0; ear < kChannels; ++ear)
		{
			const auto late = static_cast<std::size_t>(std::lround(side.delays[ear]));
			for (std::size_t frame = 0; frame < 480; ++frame)
			{
				const std::size_t tap = frame - late;
				const float expected = frame >= late && tap < Ears::kTaps ? side.taps[ear][tap] : 0.0f;
				REQUIRE(stereo[frame * kChannels + ear] == doctest::Approx(expected).epsilon(1e-5));
			}
		}
	}
}


TEST_CASE(
    "Ear filter: no step as a head turns, slowly or fast, looks elsewhere, or takes them on and off")
{
	const Ears ears{File()};
	constexpr std::size_t kFrame = 800;

	// The greatest second difference: a step is one as high as itself, and a low tone's next to none.
	// Four times what the tone has is where a fade begins or ends, two thousandths of the tone.
	const auto roughest = [&](double hertz, auto towardAt, auto earsAt)
	{
		std::vector<float> heard = Tone(hertz, kFrame * 120);
		EarFilter filter;
		for (std::size_t frame = 0; frame < 120; ++frame)
			filter.Process(
			    std::span{heard}.subspan(frame * kFrame * kChannels, kFrame * kChannels),
			    earsAt(frame) ? &ears : nullptr, towardAt(frame));
		float most = 0.0f;
		for (std::size_t at = kFrame * kChannels; at < heard.size(); ++at)
			most = std::max(most, std::abs(heard[at] - 2.0f * heard[at - 2] + heard[at - 4]));
		return most;
	};
	const auto always = [](std::size_t) { return true; };
	for (const double hertz : {150.0, 1000.0})
	{
		CAPTURE(hertz);
		float steady = 0.0f;
		for (int turn = 0; turn < 24; ++turn)
			steady = std::max(
			    steady, roughest(hertz, [&](std::size_t) { return Round(turn * kPi / 12.0); }, always));
		for (const double degrees : {0.3, 1.5, 6.0, 20.0})
		{
			CAPTURE(degrees);
			CHECK(
			    roughest(
			        hertz, [&](std::size_t frame)
			        { return Round(static_cast<double>(frame) * degrees * kPi / 180.0); },
			        always) < 1.3f * steady);
		}
		CHECK(
		    roughest(
		        hertz, [](std::size_t frame) { return frame / 20 % 2 == 0 ? kLeft : kRight; }, always) <
		    4.0f * steady);
		CHECK(
		    roughest(
		        hertz, [](std::size_t) { return kLeft; },
		        [](std::size_t frame) { return frame / 20 % 2 == 0; }) < 4.0f * steady);
	}
}
