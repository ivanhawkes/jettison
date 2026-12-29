#include <jettison/acoustics/Ears.h>
#include <jettison/core/File.h>

#include <doctest/doctest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <complex>
#include <cstddef>
#include <format>
#include <numbers>
#include <span>
#include <stdexcept>
#include <string_view>
#include <utility>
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


constexpr std::array kHeads{"dummy", "small", "middle", "large"};


std::vector<std::byte> File(std::string_view head = "dummy")
{
	return Core::ReadFile(std::format("{}/audio/ears/{}.bin", JETTISON_ASSET_SOURCE_DIR, head));
}


std::complex<double> At(std::span<const float> taps, double hertz)
{
	std::complex<double> sum;
	for (std::size_t tap = 0; tap < taps.size(); ++tap)
		sum +=
		    double{taps[tap]} * std::polar(1.0, -2.0 * kPi * hertz * static_cast<double>(tap) / kRate);
	return sum;
}


// How loud a filter has a pitch, as a power.
double PowerAt(std::span<const float> taps, double hertz)
{
	return std::norm(At(taps, hertz));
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


// What each ear hears of a click from there.
std::array<std::vector<float>, kChannels> Click(const Ears &ears, const Toward &toward)
{
	std::vector<float> stereo(256 * kChannels);
	stereo[0] = stereo[1] = 1.0f;
	EarFilter filter;
	filter.Process(stereo, &ears, toward);
	std::array<std::vector<float>, kChannels> heard;
	for (std::size_t at = 0; at < stereo.size(); ++at)
		heard[at % kChannels].push_back(stereo[at]);
	return heard;
}


// How many microseconds later the far ear has a sound than the near one, by the lows a side is told by:
// where the two are most alike. scripts/make-ears.py measures it so.
double Later(std::span<const float> near, std::span<const float> far)
{
	std::vector<std::pair<double, std::complex<double>>> alike;
	for (double hertz = 200.0; hertz < 1000.0; hertz += 25.0)
		alike.emplace_back(hertz, At(far, hertz) * std::conj(At(near, hertz)));
	double most = 0.0;
	double later = 0.0;
	for (double micros = -200.0; micros < 1400.0; micros += 2.0)
	{
		double sum = 0.0;
		for (const auto &[hertz, both] : alike)
			sum += (both * std::polar(1.0, 2.0 * kPi * hertz * micros * 1e-6)).real();
		if (sum > most)
		{
			most = sum;
			later = micros;
		}
	}
	return later;
}


// How much louder the near ear has the pitches between two, in decibels.
double Louder(std::span<const float> near, std::span<const float> far, double from, double to)
{
	double nears = 0.0;
	double fars = 0.0;
	for (double hertz = from; hertz < to; hertz += 25.0)
	{
		nears += PowerAt(near, hertz);
		fars += PowerAt(far, hertz);
	}
	return Decibels(nears / fars);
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


TEST_CASE("Ears: the dummy's two are as far apart, in time and by band, as was measured of it")
{
	// Of the database's own responses for subject D1, the mean of the two sides, by degrees from ahead:
	// microseconds, and decibels from 250 Hz an octave each. Those that are no fives lie between two
	// sides of the file.
	struct Measured
	{
		double degrees;
		double later;
		std::array<double, 5> louder;
	};
	const Ears ears{File()};
	for (const Measured &measured : std::array<Measured, 9>{
	         {{30.0, 400.0, {2.6, 7.1, 6.6, 10.7, 11.8}},
	          {32.0, 428.0, {2.7, 7.4, 7.1, 11.2, 12.4}},
	          {60.0, 742.0, {3.8, 6.8, 14.0, 13.0, 19.0}},
	          {63.0, 760.0, {3.8, 6.6, 12.9, 14.3, 19.5}},
	          {88.0, 832.0, {4.0, 6.0, 7.7, 8.8, 25.0}},
	          {90.0, 832.0, {4.0, 6.0, 7.8, 9.1, 26.2}},
	          {92.0, 832.0, {4.0, 6.0, 8.0, 9.8, 25.5}},
	          {118.0, 734.0, {4.2, 7.5, 15.6, 7.1, 19.6}},
	          {120.0, 717.0, {4.2, 7.7, 15.3, 7.2, 18.7}}}})
		for (const double side : {-1.0, 1.0})
		{
			CAPTURE(measured.degrees * side);
			const auto heard = Click(ears, Round(measured.degrees * side * kPi / 180.0));
			const std::vector<float> &near = heard[side > 0.0 ? 1 : 0];
			const std::vector<float> &far = heard[side > 0.0 ? 0 : 1];
			CHECK(std::abs(Later(near, far) - measured.later) < 10.0);
			double from = 250.0;
			for (const double louder : measured.louder)
			{
				CAPTURE(from);
				CHECK(std::abs(Louder(near, far, from, 2.0 * from) - louder) < 1.0);
				from *= 2.0;
			}
		}
}


TEST_CASE(
    "Ears: a head's size is how far apart its ears hear, and its shadow how much quieter the far one")
{
	for (const std::string_view head : kHeads)
	{
		CAPTURE(head);
		const Ears measured{File(head)};
		for (const double degrees : {30.0, 60.0, 90.0, 120.0})
		{
			CAPTURE(degrees);
			const Toward toward = Round(-degrees * kPi / 180.0);
			const Ears::Side as = measured.From(toward);
			const auto was = Click(measured, toward);
			const double later = Later(was[0], was[1]);
			for (const float size : {0.8f, 1.2f})
			{
				const Ears fit{File(head), {.size = size}};
				CHECK(fit.From(toward).taps == as.taps);
				const auto is = Click(fit, toward);
				CHECK(std::abs(Later(is[0], is[1]) - double{size} * later) < 20.0);
			}
			for (const float shadow : {0.5f, 1.5f})
			{
				const Ears fit{File(head), {.shadow = shadow}};
				const Ears::Side side = fit.From(toward);
				CHECK(side.taps[0] == as.taps[0]);
				for (const double hertz : {400.0, 1000.0, 2500.0, 6000.0})
				{
					CAPTURE(hertz);
					const double were =
					    Decibels(PowerAt(as.taps[0], hertz) / PowerAt(as.taps[1], hertz));
					const double are =
					    Decibels(PowerAt(side.taps[0], hertz) / PowerAt(side.taps[1], hertz));
					CHECK(std::abs(are - double{shadow} * were) < 2.0);
				}
				const auto is = Click(fit, toward);
				CHECK(std::abs(Later(is[0], is[1]) - later) < 40.0);
			}
		}

		// The most of both, and the least, keep within what a filter keeps of a sound.
		for (const float size : {kLeastFit.size, kMostFit.size})
			for (const float shadow : {kLeastFit.shadow, kMostFit.shadow})
			{
				const Ears fit{File(head), {size, shadow}};
				for (int degrees = 0; degrees < 360; degrees += 5)
					for (const float up : {-0.7f, 0.0f, 0.7f})
					{
						Toward toward = Round(degrees * kPi / 180.0);
						toward.up = up;
						const Ears::Side side = fit.From(toward);
						CHECK(std::ranges::min(side.delays) >= 1.0f);
						CHECK(std::ranges::max(side.delays) < float{Ears::kMostDelay});
						CHECK(
						    std::ranges::all_of(
						        side.taps[0], [](float tap) { return std::abs(tap) < 4.0f; }));
					}
			}
	}
}


TEST_CASE("Ears: a side told roughly is as late as it is, and as loud by lows, middle and highs")
{
	const Ears ears{File()};
	for (int degrees = 0; degrees < 360; degrees += 15)
	{
		CAPTURE(degrees);
		const Toward toward = Round(degrees * kPi / 180.0);
		const Ears::Side side = ears.From(toward);
		const auto rough = ears.RoughlyFrom(toward);
		for (std::size_t ear = 0; ear < kChannels; ++ear)
		{
			CHECK(rough[ear].delay == side.delays[ear]);
			const std::array<std::pair<double, double>, 3> bands{
			    {{100.0, 350.0}, {400.0, 1600.0}, {2000.0, 7500.0}}};
			for (std::size_t band = 0; band < bands.size(); ++band)
				CHECK(
				    std::abs(
				        20.0 * std::log10(rough[ear].bands[band]) -
				        Band(side.taps[ear], bands[band].first, bands[band].second)) < 2.0);
		}
	}
	const auto within = ears.RoughlyFrom({});
	CHECK(within[0].bands == std::array{1.0f, 1.0f, 1.0f});
	CHECK(within[0].delay == within[1].delay);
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
	for (const std::string_view head : kHeads)
		for (const double hertz : {100.0, 300.0, 1000.0, 3000.0, 6000.0, 10000.0, 15000.0})
		{
			CAPTURE(head);
			const Ears ears{File(head)};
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


TEST_CASE("Ears: a file of another length, or an ear too soon or too late or with no start, is refused")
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
	bytes[2] = bytes[3] = std::byte{0};
	CHECK_THROWS_AS(Ears{bytes}, std::runtime_error);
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
			// The nearer ear on a whole frame, and the far one by the cubic between two.
			const float sooner = std::ranges::min(side.delays);
			const float late = std::round(sooner) + side.delays[ear] - sooner;
			const auto whole = static_cast<std::ptrdiff_t>(late);
			const float past = late - static_cast<float>(whole);
			CHECK((past == 0.0f) == (side.delays[ear] == sooner));
			const auto tap = [&](std::ptrdiff_t at)
			{
				return at >= 0 && at < std::ptrdiff_t{Ears::kTaps}
				           ? side.taps[ear][static_cast<std::size_t>(at)]
				           : 0.0f;
			};
			for (std::size_t frame = 0; frame < 480; ++frame)
			{
				const std::ptrdiff_t at = static_cast<std::ptrdiff_t>(frame) - whole;
				const float expected =
				    std::lerp(tap(at), tap(at - 1), past) -
				    0.5f * past * (1.0f - past) *
				        ((1.0f - past) * (tap(at + 1) - 2.0f * tap(at) + tap(at - 1)) +
				         past * (tap(at) - 2.0f * tap(at - 1) + tap(at - 2)));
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


TEST_CASE("Ear filter: another head is gone over to where a sound stands, with no step")
{
	const Ears ears{File()};
	const Ears others{File("small"), {.size = 0.8f, .shadow = 0.6f}};
	constexpr std::size_t kFrame = 800;
	std::vector<float> heard = Tone(200.0, kFrame * 60);
	std::vector<float> steady = heard;
	EarFilter filter;
	EarFilter one;
	EarFilter other;
	std::vector<float> then = heard;
	for (std::size_t frame = 0; frame < 60; ++frame)
	{
		const auto part = [frame](std::vector<float> &all)
		{ return std::span{all}.subspan(frame * kFrame * kChannels, kFrame * kChannels); };
		filter.Process(part(heard), frame / 20 % 2 == 0 ? &ears : &others, kLeft);
		one.Process(part(steady), &ears, kLeft);
		other.Process(part(then), &others, kLeft);
	}
	const auto roughest = [](const std::vector<float> &all)
	{
		float most = 0.0f;
		for (std::size_t at = kFrame * kChannels; at < all.size(); ++at)
			most = std::max(most, std::abs(all[at] - 2.0f * all[at - 2] + all[at - 4]));
		return most;
	};
	CHECK(roughest(heard) < 4.0f * std::max(roughest(steady), roughest(then)));
	const auto alike = [](const std::vector<float> &a, const std::vector<float> &b, std::size_t frame)
	{
		for (std::size_t at = frame * kFrame * kChannels; at < (frame + 1) * kFrame * kChannels; ++at)
			if (std::abs(a[at] - b[at]) > 1e-4f)
				return false;
		return true;
	};
	CHECK(alike(heard, steady, 15));
	CHECK_FALSE(alike(steady, then, 35));
	CHECK(alike(heard, then, 35));
	CHECK(alike(heard, steady, 55));
}
