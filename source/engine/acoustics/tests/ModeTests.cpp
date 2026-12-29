#include <doctest/doctest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <numbers>
#include <span>
#include <vector>

#include <jettison/acoustics/Modes.h>
#include <jettison/acoustics/Reverb.h>

using namespace Jettison;
using Acoustics::Mode;
using Acoustics::Modes;

namespace
{
constexpr double kRate = Acoustics::kRate;


std::vector<float> Tone(double hertz, std::size_t frames)
{
	std::vector<float> samples(frames);
	for (std::size_t frame = 0; frame < frames; ++frame)
		samples[frame] = static_cast<float>(
		    std::sin(2.0 * std::numbers::pi * hertz * static_cast<double>(frame) / kRate));
	return samples;
}


// How loud a note held for two seconds is made, in decibels over itself, over the last tenth of one.
double Made(float below, std::span<const Mode> modes, double hertz)
{
	Modes made;
	made.Tune(below, modes);
	const std::vector<float> in = Tone(hertz, 96000);
	std::vector<float> out(in.size());
	CHECK(made.Process(in, out));
	double energy = 0.0;
	for (const float sample : std::span{out}.last(4800))
		energy += double{sample} * double{sample};
	return 10.0 * std::log10(energy / 2400.0);
}
} // namespace


TEST_CASE("Modes: a held note of one is as loud as it says, and rings away in the time it says")
{
	for (const Mode mode :
	     {Mode{48.0f, 0.9f, 6.0f}, Mode{117.0f, 0.4f, -3.0f}, Mode{1150.0f, 0.03f, 0.0f}})
	{
		CAPTURE(mode.hertz);
		CHECK(std::abs(Made(0.0f, std::array{mode}, double{mode.hertz}) - double{mode.decibels}) < 0.1);

		// Three octaves off there is next to nothing of it.
		CHECK(Made(0.0f, std::array{mode}, 8.0 * double{mode.hertz}) < double{mode.decibels} - 15.0);

		Modes rings;
		rings.Tune(0.0f, std::array{mode});
		std::vector<float> in = Tone(double{mode.hertz}, 144000);
		std::ranges::fill(std::span{in}.subspan(96000), 0.0f);
		std::vector<float> out(in.size());
		CHECK(rings.Process(in, out));
		const auto loudest = [&](std::size_t from)
		{
			// Over a wave.
			const auto wave = static_cast<std::size_t>(kRate / double{mode.hertz});
			float most = 0.0f;
			for (const float sample : std::span{out}.subspan(96000 + from, wave))
				most = std::max(most, std::abs(sample));
			return double{most};
		};
		const auto half = static_cast<std::size_t>(0.5 * double{mode.seconds} * kRate);
		CHECK(20.0 * std::log10(loudest(0) / loudest(half)) == doctest::Approx(30.0).epsilon(0.03));
	}
}


TEST_CASE("Modes: what is under the mark goes through, and over it falls by 12 dB an octave")
{
	CHECK(std::abs(Made(250.0f, {}, 30.0)) < 0.2);
	CHECK(Made(250.0f, {}, 1000.0) - Made(250.0f, {}, 2000.0) == doctest::Approx(12.0).epsilon(0.05));
	CHECK(Made(250.0f, {}, 1000.0) < -22.0);
}


TEST_CASE("Modes: once all has rung away there is silence, to the bit, however it is cut into blocks")
{
	const std::array modes{Mode{60.0f, 0.2f, 3.0f}, Mode{300.0f, 0.1f, 0.0f}};
	std::vector<float> in(48000);
	in[0] = 1.0f;
	std::vector<float> whole(in.size());
	std::vector<float> cut(in.size());
	Modes one;
	one.Tune(200.0f, modes);
	CHECK(one.Process(in, whole));
	Modes many;
	many.Tune(200.0f, modes);
	bool sounds = true;
	for (std::size_t from = 0; from < in.size(); from += 100)
		sounds = many.Process(std::span{in}.subspan(from, 100), std::span{cut}.subspan(from, 100));
	CHECK(!sounds);
	CHECK(cut.back() == 0.0f);
	CHECK(std::ranges::equal(std::span{whole}.first(9600), std::span{cut}.first(9600)));
	CHECK(!many.Process(std::span{in}.last(100), std::span{cut}.first(100)));
}
