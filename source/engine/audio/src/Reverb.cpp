#include "Reverb.h"

#include <algorithm>
#include <cmath>
#include <numbers>

#include <jettison/core/Assert.h>

namespace Jettison::Audio
{
namespace
{
constexpr double kMetresASecond = 343.0;

// The shortest line is a little under the time sound takes from wall to wall, which is when the first
// echo comes, and the longest three times that, each between a fixed ratio longer than the one before.
// Shorter than 3 ms the lines are a pitch and not a room.
constexpr double kShortestShare = 0.7;
constexpr double kShortestSeconds = 0.003;
constexpr double kLongestRatio = 3.0;

// The lines together are at least this share of the decay, the longest made longer for it, up to a
// length whose repeat would be heard as one. With less, the few pitches the lines hold are heard as a
// metallic ring: at half this the late spectrum of a 2.2 s room varied by 10.7 dB, and by 8.0 at it,
// where a room without end varies by 5.6 (docs/decisions.md, "Audio").
constexpr double kModesShare = 0.3;
constexpr double kLongestSeconds = 0.2;
constexpr double kLengthen = 1.05;

// Where RoomSound::bright is held to, in cycles a second.
constexpr double kBrightHertz = 5000.0;

// A decay is by 60 dB, three tenfolds of amplitude.
constexpr double kDecades = 3.0;

// The diffusers: how long, against the shortest line and at most, each beside the first, the right
// channel's beside the left's, so the two differ, and how much of itself each feeds back.
constexpr double kDiffuserShare = 0.35;
constexpr double kDiffuserSeconds = 0.006;
constexpr std::array kDiffuserLengths{1.0, 0.73, 0.51, 0.37};
constexpr double kRightLonger = 1.07;
constexpr float kDiffusion = 0.6f;

// 120 dB under full scale: a ring under this is over. Stopping there also keeps it from numbers too
// small for the processor to be quick with.
constexpr float kSilence = 1e-6f;

// The loudest that rings, 60 dB over full scale. What is louder, or no number, as a sound file may
// hold, is left out: in the lines it would go round for good.
constexpr float kLoudest = 1000.0f;


// The first prime from there up: lines of prime lengths have no repeat in common.
std::size_t PrimeFrom(std::size_t number)
{
	const auto isPrime = [](std::size_t n)
	{
		for (std::size_t factor = 2; factor * factor <= n; ++factor)
			if (n % factor == 0)
				return false;
		return n > 1;
	};
	while (!isPrime(number))
		++number;
	return number;
}


std::size_t Frames(double seconds)
{
	return static_cast<std::size_t>(seconds * kMixRate);
}


// How much a sound is of itself after that long, falling by 60 dB in decay.
double Left(double seconds, double decay)
{
	return std::pow(10.0, -kDecades * seconds / decay);
}


// What a one-pole low-pass that leaves the lows alone keeps of itself, to leave that share of
// kBrightHertz.
double PoleFor(double share)
{
	if (share >= 1.0)
		return 0.0;
	const double power = share * share;
	const double turn = std::cos(2.0 * std::numbers::pi * kBrightHertz / kMixRate);
	const double across = 1.0 - power * turn;
	return (across - std::sqrt(across * across - (1.0 - power) * (1.0 - power))) / (1.0 - power);
}
} // namespace


void Reverb::Tune(const RoomSound &sound)
{
	const double shortest =
	    std::max(kShortestShare * double{sound.across} / kMetresASecond, kShortestSeconds);
	double longest = shortest * kLongestRatio;
	const auto length = [&](std::size_t line)
	{ return shortest * std::pow(longest / shortest, static_cast<double>(line) / (kLines - 1)); };
	const auto together = [&]
	{
		double seconds = 0.0;
		for (std::size_t line = 0; line < kLines; ++line)
			seconds += length(line);
		return seconds;
	};
	while (longest < kLongestSeconds && together() < kModesShare * double{sound.seconds})
		longest *= kLengthen;

	const double decay = sound.seconds;
	std::size_t last = 0;
	for (std::size_t line = 0; line < kLines; ++line)
	{
		last = PrimeFrom(std::max(Frames(length(line)), last + 1));
		m_lines[line] = {std::vector<float>(last), 0};
		const double seconds = static_cast<double>(last) / kMixRate;
		const double pole = PoleFor(Left(seconds, decay * double{sound.bright}) / Left(seconds, decay));
		m_poles[line] = static_cast<float>(pole);
		m_gains[line] = static_cast<float>(Left(seconds, decay) * (1.0 - pole));
	}
	m_held = {};
	m_longest = last;

	const double diffuser = std::min(kDiffuserShare * shortest, kDiffuserSeconds);
	for (std::size_t channel = 0; channel < kMixChannels; ++channel)
		for (std::size_t index = 0; index < kDiffusers; ++index)
			m_diffusers[channel][index] = {
			    std::vector<float>(PrimeFrom(
			        Frames(diffuser * kDiffuserLengths[index] * (channel == 0 ? 1.0 : kRightLonger)))),
			    0};

	// A ring as strong in all as what comes in, whatever the room, but for the highs it loses: each
	// channel reaches half of the lines, and their mean loss is what is left of them each time round.
	const double kept = Left(together() / kLines, decay);
	m_level = static_cast<float>(sound.amount * std::sqrt((1.0 - kept * kept) / (kLines / 2.0)));
	m_quiet = m_longest;
}


void Reverb::Process(std::span<const float> in, std::span<float> out)
{
	JETTISON_ASSERT(in.size() == out.size());
	const bool nothing = std::ranges::all_of(in, [](float sample) { return sample == 0.0f; });
	if (nothing && m_quiet >= m_longest)
	{
		std::ranges::fill(out, 0.0f);
		return;
	}

	// The matrix below sums sixteen and is made to lose nothing by a quarter.
	static_assert(kLines == 16);
	constexpr float kUnitary = 0.25f;
	float loudest = 0.0f;
	for (std::size_t frame = 0; frame < in.size(); frame += kMixChannels)
	{
		std::array<float, kMixChannels> spread{};
		for (std::size_t channel = 0; channel < kMixChannels; ++channel)
		{
			const float sample = in[frame + channel];
			spread[channel] = std::abs(sample) <= kLoudest ? sample : 0.0f;
			for (Line &diffuser : m_diffusers[channel])
			{
				float &held = diffuser.Next();
				const float before = held;
				held = spread[channel] + kDiffusion * before;
				spread[channel] = before - kDiffusion * held;
			}
		}

		std::array<float, kLines> ring{};
		for (std::size_t line = 0; line < kLines; ++line)
		{
			m_held[line] =
			    m_lines[line].samples[m_lines[line].at] * m_gains[line] + m_poles[line] * m_held[line];
			ring[line] = m_held[line];
		}

		// Even lines to the left and odd to the right, by turns added and taken away, so the two have
		// nothing in common and are as loud summed to one speaker.
		float left = 0.0f;
		float right = 0.0f;
		for (std::size_t line = 0; line < kLines; line += 4)
		{
			left += ring[line] - ring[line + 2];
			right += ring[line + 1] - ring[line + 3];
		}
		out[frame] = left * m_level;
		out[frame + 1] = right * m_level;

		// Hadamard's matrix, by sums and differences.
		for (std::size_t half = 1; half < kLines; half *= 2)
			for (std::size_t block = 0; block < kLines; block += 2 * half)
				for (std::size_t line = block; line < block + half; ++line)
				{
					const float a = ring[line];
					const float b = ring[line + half];
					ring[line] = a + b;
					ring[line + half] = a - b;
				}
		for (std::size_t line = 0; line < kLines; ++line)
		{
			const float written = ring[line] * kUnitary + spread[line % kMixChannels];
			m_lines[line].Next() = written;
			loudest = std::max(loudest, std::abs(written));
		}
	}
	m_quiet = nothing && loudest < kSilence ? m_quiet + in.size() / kMixChannels : 0;
}
} // namespace Jettison::Audio
