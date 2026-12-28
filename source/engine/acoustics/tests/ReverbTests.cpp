#include <jettison/acoustics/Reverb.h>

#include <doctest/doctest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <complex>
#include <cstddef>
#include <limits>
#include <numbers>
#include <span>
#include <vector>

using namespace Jettison;
using Acoustics::kChannels;
using Acoustics::kRate;
using Acoustics::Reverb;
using Acoustics::RoomSound;

namespace
{
constexpr std::array kSizes{Reverb::Lines::Eight, Reverb::Lines::Sixteen};

// Worked out from their surfaces (docs/environmental-audio.md, "Rooms' numbers without labour").
constexpr RoomSound kTunnel{
    .seconds = 2.305f, .bright = 0.472f, .low = 1.222f, .amount = 1.0f, .across = 5.3f};
constexpr RoomSound kHangar{
    .seconds = 5.373f, .bright = 0.360f, .low = 0.629f, .amount = 1.0f, .across = 8.8f};
constexpr std::array kRooms{kTunnel, kHangar};


// What the ring is of what comes in, given to it so many frames at a time.
std::vector<float> Ring(Reverb &reverb, const std::vector<float> &in, std::size_t frames = 480)
{
	std::vector<float> out(in.size());
	for (std::size_t from = 0; from < in.size(); from += frames * kChannels)
	{
		const std::size_t count = std::min(frames * kChannels, in.size() - from);
		reverb.Process(std::span{in}.subspan(from, count), std::span{out}.subspan(from, count));
	}
	return out;
}


std::vector<float> Clap(double seconds)
{
	std::vector<float> samples(static_cast<std::size_t>(seconds * kRate) * kChannels);
	samples[0] = samples[1] = 1.0f;
	return samples;
}


std::vector<float> RingOf(const RoomSound &room, Reverb::Lines lines, double seconds)
{
	Reverb reverb;
	reverb.Tune(room, lines);
	return Ring(reverb, Clap(seconds));
}


double Energy(std::span<const float> samples)
{
	double energy = 0.0;
	for (const float sample : samples)
		energy += double{sample} * double{sample};
	return energy;
}


std::vector<double> Channel(const std::vector<float> &samples, std::size_t channel)
{
	std::vector<double> one(samples.size() / kChannels);
	for (std::size_t frame = 0; frame < one.size(); ++frame)
		one[frame] = double{samples[frame * kChannels + channel]};
	return one;
}


// How long a channel takes to fall by 60 dB in the octave about a pitch, from how it falls from 5 to 30
// dB down: through two band-passes in turn, then what energy is left from each moment on.
double DecayAt(std::vector<double> samples, double hertz)
{
	const double turn = 2.0 * std::numbers::pi * hertz / kRate;
	const double width = std::sin(turn) / (2.0 * 2.0);
	for (int pass = 0; pass < 2; ++pass)
	{
		std::array<double, 4> past{};
		for (double &sample : samples)
		{
			const double out = (width * (sample - past[1]) + 2.0 * std::cos(turn) * past[2] -
			                    (1.0 - width) * past[3]) /
			                   (1.0 + width);
			past = {sample, past[0], out, past[2]};
			sample = out;
		}
	}
	for (double &sample : samples)
		sample *= sample;
	for (std::size_t at = samples.size() - 1; at-- > 0;)
		samples[at] += samples[at + 1];
	const auto fallenTo = [&](double decibels)
	{
		const double level = samples.front() * std::pow(10.0, decibels / 10.0);
		return static_cast<double>(
		    std::ranges::find_if(samples, [&](double left) { return left < level; }) - samples.begin());
	};
	return (fallenTo(-30.0) - fallenTo(-5.0)) / kRate * 60.0 / 25.0;
}


void Transform(std::vector<std::complex<double>> &values)
{
	const std::size_t size = values.size();
	for (std::size_t at = 1, turned = 0; at < size; ++at)
	{
		std::size_t bit = size / 2;
		for (; (turned & bit) != 0; bit /= 2)
			turned ^= bit;
		turned ^= bit;
		if (at < turned)
			std::swap(values[at], values[turned]);
	}
	for (std::size_t half = 1; half < size; half *= 2)
		for (std::size_t part = 0; part < half; ++part)
		{
			const auto turn = std::polar(
			    1.0, -std::numbers::pi * static_cast<double>(part) / static_cast<double>(half));
			for (std::size_t at = part; at < size; at += 2 * half)
			{
				const std::complex<double> other = values[at + half] * turn;
				values[at + half] = values[at] - other;
				values[at] += other;
			}
		}
}


// How far the late ring's spectrum strays from its own run from 200 to 4,000 Hz, in decibels: 5.5 for a
// room without end, and more the more a few pitches outlast the rest, which is heard as metal. From
// 0.15 to 0.5 of the decay, held level.
double Unevenness(const std::vector<double> &ring, double decay)
{
	const auto from = static_cast<std::size_t>(0.15 * decay * kRate);
	const auto count = static_cast<std::size_t>(0.35 * decay * kRate);
	std::size_t size = 1;
	while (size < count)
		size *= 2;
	std::vector<std::complex<double>> values(size);
	for (std::size_t at = 0; at < count; ++at)
	{
		const double along = static_cast<double>(at) / static_cast<double>(count);
		values[at] = ring[from + at] * std::pow(10.0, 3.0 * along * 0.35) *
		             (0.5 - 0.5 * std::cos(2.0 * std::numbers::pi * along));
	}
	Transform(values);
	const auto binOf = [&](double hertz)
	{ return static_cast<std::size_t>(hertz * static_cast<double>(size) / kRate); };
	std::vector<double> levels;
	for (std::size_t bin = binOf(200.0); bin < binOf(4000.0); ++bin)
		levels.push_back(20.0 * std::log10(std::abs(values[bin]) + 1e-12));
	const std::size_t reach = binOf(70.0);
	double sum = 0.0;
	double squares = 0.0;
	const std::size_t bins = levels.size() - 2 * reach;
	for (std::size_t bin = reach; bin < levels.size() - reach; ++bin)
	{
		double run = 0.0;
		for (std::size_t near = bin - reach; near <= bin + reach; ++near)
			run += levels[near];
		const double strays = levels[bin] - run / static_cast<double>(2 * reach + 1);
		sum += strays;
		squares += strays * strays;
	}
	const double mean = sum / static_cast<double>(bins);
	return std::sqrt(squares / static_cast<double>(bins) - mean * mean);
}


// When the echoes run together, in seconds: the first 20 ms in which as many samples stand out of them
// as in noise, nine tenths as many (Abel and Huang's echo density).
double DenseFrom(const std::vector<double> &ring)
{
	constexpr std::size_t kWindow = kRate / 50;
	constexpr double kOfNoise = 0.3173;
	for (std::size_t from = 0; from + kWindow < ring.size(); from += kWindow / 10)
	{
		const auto window = std::span{ring}.subspan(from, kWindow);
		double energy = 0.0;
		for (const double sample : window)
			energy += sample * sample;
		const double usual = std::sqrt(energy / kWindow);
		const auto above =
		    std::ranges::count_if(window, [&](double sample) { return std::abs(sample) > usual; });
		if (static_cast<double>(above) / kWindow > 0.9 * kOfNoise)
			return static_cast<double>(from + kWindow / 2) / kRate;
	}
	return static_cast<double>(ring.size()) / kRate;
}
} // namespace


TEST_CASE("Reverb: each octave of a clap dies away in its own time, from 125 Hz up")
{
	// As the surfaces have it, octave by octave: the ring is told three of them.
	constexpr std::array kOctaves{125.0, 250.0, 500.0, 1000.0, 2000.0, 4000.0, 8000.0};
	constexpr std::array kDecays{
	    std::array{2.82, 2.41, 2.37, 2.31, 1.93, 1.25, 0.81},
	    std::array{3.38, 4.17, 5.13, 5.37, 4.31, 2.43, 1.19}};
	for (const Reverb::Lines lines : kSizes)
		for (std::size_t room = 0; room < kRooms.size(); ++room)
		{
			const std::vector<float> ring = RingOf(kRooms[room], lines, 7.0);
			for (std::size_t octave = 0; octave < kOctaves.size(); ++octave)
			{
				CAPTURE(static_cast<int>(lines));
				CAPTURE(room);
				CAPTURE(kOctaves[octave]);
				const double decay = (DecayAt(Channel(ring, 0), kOctaves[octave]) +
				                      DecayAt(Channel(ring, 1), kOctaves[octave])) /
				                     2.0;
				CHECK(decay == doctest::Approx(kDecays[room][octave]).epsilon(0.15));
			}
		}
}


TEST_CASE("Reverb: no pitch outlasts the rest, and a clap's echoes soon run together")
{
	for (const Reverb::Lines lines : kSizes)
		for (const RoomSound &room : kRooms)
			for (std::size_t channel = 0; channel < kChannels; ++channel)
			{
				CAPTURE(static_cast<int>(lines));
				CAPTURE(room.seconds);
				const std::vector<double> ring =
				    Channel(RingOf(room, lines, double{room.seconds}), channel);
				CHECK(Unevenness(ring, double{room.seconds}) < 7.5);
				CHECK(DenseFrom(ring) < 0.075);
			}
}


TEST_CASE("Reverb: left and right have nothing in common, and the ring is as strong as it is asked")
{
	for (const Reverb::Lines lines : kSizes)
		for (const RoomSound &room : kRooms)
		{
			const std::vector<float> ring = RingOf(room, lines, double{room.seconds} * 1.5);
			double shared = 0.0;
			for (std::size_t at = 0; at < ring.size(); at += kChannels)
				shared += double{ring[at]} * double{ring[at + 1]};
			CHECK(std::abs(shared) / (Energy(ring) / 2.0) < 0.1);

			// The clap's own is 2, half of it over 12 kHz, where a room has next to no ring.
			CHECK(Energy(ring) / 2.0 > 0.15);
			CHECK(Energy(ring) / 2.0 < 1.1);

			RoomSound quieter = room;
			quieter.amount = 0.5f;
			CHECK(
			    Energy(RingOf(quieter, lines, double{room.seconds} * 1.5)) / Energy(ring) ==
			    doctest::Approx(0.25));
		}
}


TEST_CASE("Reverb: however few frames it is given at a time the ring is the same")
{
	for (const Reverb::Lines lines : kSizes)
	{
		const std::vector<float> whole = RingOf(kTunnel, lines, 1.0);
		for (const std::size_t frames : {std::size_t{1}, std::size_t{37}, std::size_t{4096}})
		{
			Reverb reverb;
			reverb.Tune(kTunnel, lines);
			std::vector<float> parts = Ring(reverb, Clap(1.0), frames);
			for (std::size_t at = 0; at < parts.size(); ++at)
				parts[at] -= whole[at];

			// The matrix is turned along a line within each part, and not along the circle.
			CHECK(Energy(parts) < 1e-4 * Energy(whole));
		}
	}
}


TEST_CASE("Reverb: it is over once it is too quiet to hear, whatever came in, and the longest is too")
{
	for (const Reverb::Lines lines : kSizes)
	{
		Reverb reverb;
		reverb.Tune({.seconds = 0.5f, .across = 3.0f}, lines);
		std::vector<float> in = Clap(3.0);
		in[100] = std::numeric_limits<float>::quiet_NaN();
		in[102] = std::numeric_limits<float>::infinity();
		in[104] = 1e30f;
		const std::vector<float> ring = Ring(reverb, in);
		CHECK(std::ranges::all_of(ring, [](float sample) { return std::isfinite(sample); }));
		CHECK(Energy(ring) > 0.0);
		CHECK(Energy(std::span{ring}.last(kRate)) == 0.0);

		// The most a definition may ask, in the shortest lines.
		const std::vector<float> longest = RingOf(
		    {.seconds = 30.0f, .bright = 1.0f, .low = 4.0f, .amount = 1.0f, .across = 0.5f}, lines,
		    12.0);
		const auto second = [&](std::size_t at)
		{ return Energy(std::span{longest}.subspan(at * kRate * kChannels, kRate * kChannels)); };
		CHECK(second(5) < second(1));
		CHECK(second(11) < second(5));
	}
}
