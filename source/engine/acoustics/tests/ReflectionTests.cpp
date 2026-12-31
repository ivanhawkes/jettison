#include <doctest/doctest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <limits>
#include <numbers>
#include <span>
#include <vector>

#include <jettison/acoustics/Linings.h>
#include <jettison/acoustics/Reflections.h>

using namespace Jettison;
using Acoustics::Reflection;
using Acoustics::Reflections;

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


// What comes back of a sound, so many frames at a time, each aimed as it is said to be by then.
template <typename Aims>
std::vector<float> Back(std::span<const float> in, std::size_t block, const Aims &aimsAt)
{
	Reflections reflections;
	reflections.Begin(aimsAt(std::size_t{0}));
	std::vector<float> out(2 * in.size());
	for (std::size_t from = 0; from < in.size(); from += block)
	{
		const std::size_t frames = std::min(block, in.size() - from);
		reflections.Process(
		    in.subspan(from, frames), std::span{out}.subspan(2 * from, 2 * frames), aimsAt(from));
	}
	return out;
}


// How strongly a frequency sounds in the left, as the amplitude of a sine.
double Level(std::span<const float> stereo, double hertz)
{
	double real = 0.0;
	double imaginary = 0.0;
	for (std::size_t at = 0; at < stereo.size(); at += 2)
	{
		const double phase = std::numbers::pi * hertz * static_cast<double>(at) / kRate;
		real += double{stereo[at]} * std::cos(phase);
		imaginary += double{stereo[at]} * std::sin(phase);
	}
	return 4.0 * std::hypot(real, imaginary) / static_cast<double>(stereo.size());
}


// The greatest second difference of either channel, past the first 40 ms.
float Roughest(const std::vector<float> &stereo)
{
	float roughest = 0.0f;
	for (std::size_t at = 4000; at < stereo.size(); ++at)
		roughest = std::max(roughest, std::abs(stereo[at] - 2.0f * stereo[at - 2] + stereo[at - 4]));
	return roughest;
}
} // namespace


TEST_CASE("Reflections: each comes back when and as loud as it is aimed, whatever the block")
{
	const Reflections::Each aims{
	    {{0.0f, {0.1f, 0.2f}},
	     {7.0f, {0.3f, 0.0f}},
	     {100.25f, {0.4f, 0.4f}},
	     {129.0f, {0.0f, 0.5f}},
	     {5000.0f, {0.6f, 0.1f}},
	     {static_cast<float>(Reflections::kMostDelay), {0.7f, 0.7f}}}};
	std::vector<float> click(20000);
	click[300] = 1.0f;
	std::vector<float> expected(2 * click.size());
	for (const Reflection &aim : aims)
	{
		const auto whole = static_cast<std::size_t>(aim.delay);
		const float past = aim.delay - static_cast<float>(whole);
		for (std::size_t channel = 0; channel < 2; ++channel)
		{
			expected[2 * (300 + whole) + channel] += aim.sides[channel] * (1.0f - past);
			expected[2 * (301 + whole) + channel] += aim.sides[channel] * past;
		}
	}
	for (const std::size_t block : std::array<std::size_t, 5>{1, 37, 128, 480, 5000})
	{
		CAPTURE(block);
		const std::vector<float> back = Back(click, block, [&](std::size_t) { return aims; });
		float worst = 0.0f;
		for (std::size_t at = 0; at < back.size(); ++at)
			worst = std::max(worst, std::abs(back[at] - expected[at]));
		CHECK(worst < 1e-6f);
	}
}


TEST_CASE("Reflections: a wall silent past the line comes nearer and is read within it")
{
	const std::vector<float> tone = Tone(200.0, 960);
	const std::vector<float> nothing(3 * 8192);

	// What a click and a silence and a sound give, the wall first silent so far off, then heard.
	const auto back = [&](float far, bool silence)
	{
		Reflections::Each silent;
		silent[0] = {far, {0.0f, 0.0f}};
		Reflections::Each near;
		near[0] = {8000.0f, {1.0f, 1.0f}};
		Reflections reflections;
		reflections.Begin(silent);
		std::vector<float> out(2 * tone.size());
		if (silence)
		{
			reflections.Process(tone, out, silent);
			std::vector<float> quiet(2 * nothing.size());
			reflections.Process(nothing, quiet, silent);
		}
		std::ranges::fill(out, 0.0f);
		reflections.Process(tone, out, near);
		return out;
	};
	constexpr auto kMost = static_cast<float>(Reflections::kMostDelay);
	for (const bool silence : {false, true})
	{
		CAPTURE(silence);
		CHECK(back(8300.0f, silence) == back(kMost, silence));
	}
}


TEST_CASE("Reflections: a wall gives back the lows, the middle and the highs as it is said to")
{
	// Trodden earth, grass and sheet metal, by what they take (docs/audio.md, "What a room is of").
	for (const Acoustics::Absorption &wall :
	     {Acoustics::Absorption{0.15f, 0.25f, 0.45f}, {0.1f, 0.5f, 0.8f}, {0.2f, 0.08f, 0.05f}})
	{
		Reflections::Each aims;
		aims[0] = {
		    50.0f,
		    {0.5f, 0.0f},
		    std::sqrt((1.0f - wall.low) / (1.0f - wall.middle)),
		    std::sqrt((1.0f - wall.high) / (1.0f - wall.middle))};
		for (const auto &[hertz, beside] :
		     {std::pair{125.0, aims[0].low}, std::pair{1000.0, 1.0f}, std::pair{5000.0, aims[0].high}})
		{
			CAPTURE(wall.middle);
			CAPTURE(hertz);
			const std::vector<float> back =
			    Back(Tone(hertz, 14400), 480, [&](std::size_t) { return aims; });
			const double level = Level(std::span{back}.subspan(9600), hertz);
			CHECK(std::abs(20.0 * std::log10(level / (0.5 * double{beside}))) < 1.3);
		}
	}
}


TEST_CASE("Reflections: a wall walked by is heard with no step, and one that is suddenly far with none")
{
	constexpr std::size_t kFrame = 800;
	const std::vector<float> tone = Tone(200.0, 120 * kFrame);
	const auto by = [&](double metresASecond)
	{
		return [=](std::size_t frame)
		{
			// Aimed anew sixty times a second, as the picture's frames are.
			const double seconds = static_cast<double>(frame / kFrame) / 60.0;
			Reflections::Each aims;
			aims[0] = {
			    static_cast<float>(300.0 + 2.0 * metresASecond * seconds / 343.0 * kRate),
			    {1.0f, 1.0f}};
			return aims;
		};
	};
	const float still = Roughest(Back(tone, 160, by(0.0)));
	const float walked = Roughest(Back(tone, 160, by(1.5)));
	const float run = Roughest(Back(tone, 160, by(10.0)));
	MESSAGE("beside a wall stood by: walked by ", walked / still, ", run by ", run / still);
	CHECK(walked < 1.5f * still);
	CHECK(run < 1.5f * still);

	// How far the pitch wavers as it is run by, the aims being sixty steps a second: the tone's frames
	// from one zero to the next, once it is under way.
	const std::vector<float> back = Back(tone, 160, by(10.0));
	double last = 0.0;
	double least = 1e9;
	double most = 0.0;
	for (std::size_t frame = 24000; frame + 1 < tone.size(); ++frame)
		if (back[2 * frame] < 0.0f && back[2 * frame + 2] >= 0.0f)
		{
			const double zero = static_cast<double>(frame) +
			                    double{back[2 * frame]} / double{back[2 * frame] - back[2 * frame + 2]};
			if (last > 0.0)
			{
				least = std::min(least, zero - last);
				most = std::max(most, zero - last);
			}
			last = zero;
		}
	MESSAGE("a period of 240 frames, run from at 10 m/s: ", least, " to ", most);
	const double period = 240.0 / (1.0 - 20.0 / 343.0);
	CHECK(least > 0.99 * period);
	CHECK(most < 1.01 * period);

	// A cut: it fades where it was and comes up where it is, there to the sample. A step would be some
	// thousand times as rough.
	const auto cut = [](std::size_t frame)
	{
		Reflections::Each aims;
		aims[0] = {frame < 24000 ? 300.0f : 4000.5f, {1.0f, 1.0f}};
		return aims;
	};
	CHECK(Roughest(Back(tone, 160, cut)) < 4.0f * still);
	std::vector<float> click(60000);
	click[50000] = 1.0f;
	const std::vector<float> after = Back(click, 160, cut);
	CHECK(after[2 * 54000] == doctest::Approx(0.5f));
	CHECK(after[2 * 54001] == doctest::Approx(0.5f));
}


TEST_CASE("Reflections: once all has come back there is nothing, and no number gets no further")
{
	Reflections::Each aims;
	aims[0] = {200.0f, {1.0f, 1.0f}, 0.5f, 0.5f};
	std::vector<float> bad(40000);
	bad[10] = std::numeric_limits<float>::infinity();
	bad[20] = std::numeric_limits<float>::quiet_NaN();
	bad[30] = 0.5f;
	const std::vector<float> back = Back(bad, 480, [&](std::size_t) { return aims; });
	CHECK(std::ranges::all_of(back, [](float sample) { return std::isfinite(sample); }));
	CHECK(std::ranges::any_of(back, [](float sample) { return sample != 0.0f; }));
	CHECK(
	    std::ranges::all_of(
	        std::span{back}.subspan(30000), [](float sample) { return sample == 0.0f; }));
}
