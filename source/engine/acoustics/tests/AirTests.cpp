#include <doctest/doctest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>
#include <span>
#include <vector>

#include <jettison/acoustics/Air.h>

using namespace Jettison;
using Acoustics::AirFilter;
using Acoustics::AirLoss;
using Acoustics::AirLosses;
using Acoustics::AirState;

namespace
{
// A tone in both channels, the right half as loud.
std::vector<float> Tone(double hertz, std::size_t frames)
{
	std::vector<float> samples(2 * frames);
	for (std::size_t frame = 0; frame < frames; ++frame)
	{
		samples[2 * frame] = static_cast<float>(
		    std::sin(2.0 * std::numbers::pi * hertz * static_cast<double>(frame) / Acoustics::kRate));
		samples[2 * frame + 1] = 0.5f * samples[2 * frame];
	}
	return samples;
}


double Energy(std::span<const float> samples)
{
	double energy = 0.0;
	for (const float sample : samples)
		energy += double{sample} * double{sample};
	return energy;
}
} // namespace


TEST_CASE("Air: its loss is ISO 9613's by its warmth and its water, and sound's speed by its warmth")
{
	// Decibels a kilometre at 1, 2, 4 and 8 kHz (ISO 9613-2:1996, table 2).
	struct Row
	{
		AirState air;
		std::array<double, 4> losses;
	};
	const std::array rows{
	    Row{{10.0f, 0.7f}, {3.7, 9.7, 32.8, 117.0}}, Row{{20.0f, 0.7f}, {5.0, 9.0, 22.9, 76.6}},
	    Row{{30.0f, 0.7f}, {7.4, 12.7, 23.1, 59.3}}, Row{{15.0f, 0.2f}, {8.2, 28.2, 88.8, 202.0}}};
	for (const Row &row : rows)
		for (std::size_t octave = 0; octave < row.losses.size(); ++octave)
		{
			CAPTURE(row.air.celsius);
			CAPTURE(octave);
			CHECK(
			    1000.0 * AirLoss(row.air, 1000.0 * std::exp2(octave)) ==
			    doctest::Approx(row.losses[octave]).epsilon(0.02));
		}
	CHECK(Acoustics::SpeedOfSound({}) == doctest::Approx(343.2).epsilon(0.001));
}


TEST_CASE("Air: what comes through it is within 1 dB of its loss at any distance, whatever the block")
{
	for (const AirState &air : {AirState{}, AirState{-10.0f, 0.8f}, AirState{35.0f, 0.15f}})
	{
		const AirLosses losses{air};
		for (const float metres : {10.0f, 50.0f, 100.0f, 170.0f, 300.0f})
			for (const double hertz : {1000.0, 2000.0, 3000.0, 4000.0, 6000.0, 8000.0})
			{
				const double loss = AirLoss(air, hertz) * double{metres};
				if (loss > 40.0)
					continue;
				CAPTURE(air.celsius);
				CAPTURE(metres);
				CAPTURE(hertz);
				const std::vector<float> in = Tone(hertz, 4800);
				std::vector<float> out(in.size());
				AirFilter filter;
				for (std::size_t from = 0; from < in.size(); from += 674)
				{
					const std::size_t samples = std::min<std::size_t>(674, in.size() - from);
					filter.Process(
					    std::span{in}.subspan(from, samples), std::span{out}.subspan(from, samples),
					    &losses, metres);
				}
				const double left = 10.0 * std::log10(
				                               Energy(std::span{out}.subspan(960)) /
				                               Energy(std::span{in}.subspan(960)));
				CHECK(std::abs(left + loss) < 1.0);
			}
	}
}


TEST_CASE(
    "Air: with none, or near, a sound is as it was, the first distance is at once and the rest eased")
{
	const AirLosses losses{AirState{}};
	const std::vector<float> in = Tone(200.0, 4800);
	std::vector<float> out(in.size());
	AirFilter near;
	near.Process(in, out, &losses, 7.0f);
	CHECK(out == in);
	near.Process(in, out, nullptr, 300.0f);
	CHECK(out == in);
	CHECK(near.Idle());

	// A click far off has none of its edge from the first sample.
	AirFilter far;
	std::vector<float> click(256);
	click[0] = 1.0f;
	std::vector<float> dull(click.size());
	far.Process(click, dull, &losses, 300.0f);
	CHECK(*std::ranges::max_element(dull) < 0.3f);

	// Off, back and out of the air again as a low tone plays: no step.
	AirFilter filter;
	std::vector<float> heard;
	std::size_t at = 0;
	const std::vector<float> tone = Tone(200.0, 48000);
	for (const float metres : {0.0f, 100.0f, 101.0f, 1000.0f, 5.0f, 2.0f, 300.0f, 300.0f})
	{
		std::vector<float> block(960);
		filter.Process(std::span{tone}.subspan(at, 960), block, at < 5760 ? &losses : nullptr, metres);
		heard.insert(heard.end(), block.begin(), block.end());
		at += block.size();
	}
	float roughest = 0.0f;
	float steady = 0.0f;
	for (std::size_t sample = 4; sample < heard.size(); ++sample)
	{
		const auto bend = [sample](const std::vector<float> &of)
		{ return std::abs(of[sample] - 2.0f * of[sample - 2] + of[sample - 4]); };
		roughest = std::max(roughest, bend(heard));
		steady = std::max(steady, bend(tone));
	}
	CHECK(steady < 0.001f);
	CHECK(roughest < 0.005f);
	CHECK(filter.Idle());
}
