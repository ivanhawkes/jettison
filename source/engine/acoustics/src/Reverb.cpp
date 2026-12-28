#include <jettison/acoustics/Reverb.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <numbers>

#include <jettison/core/Assert.h>

namespace Jettison::Acoustics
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

// Where RoomSound::bright is held to, in cycles a second, and what the lows are under.
constexpr double kBrightHertz = 5000.0;
constexpr double kLowHertz = 250.0;

// Where RoomSound::seconds is held to: the low-pass takes a little there already, which is given back,
// up to this much longer a decay, so that no line ever gives more than it is given.
constexpr double kMiddleHertz = 1000.0;
constexpr double kMostGivenBack = 1.25;

// A decay is by 60 dB, three tenfolds of amplitude.
constexpr double kDecades = 3.0;

// The diffusers: how long, against the shortest line and at most, each beside the first, the right
// channel's beside the left's, so the two differ, and how much of itself each feeds back.
constexpr double kDiffuserShare = 0.35;
constexpr double kDiffuserSeconds = 0.006;
constexpr std::array kDiffuserLengths{1.0, 0.73, 0.51, 0.37, 0.27, 0.19};
constexpr double kRightLonger = 1.07;
constexpr float kDiffusion = 0.6f;

// 120 dB under full scale: a ring under this is over. Stopping there also keeps it from numbers too
// small for the processor to be quick with.
constexpr float kSilence = 1e-6f;

// The loudest that rings, 60 dB over full scale. What is louder, or no number, as a sound file may
// hold, is left out: in the lines it would go round for good.
constexpr float kLoudest = 1000.0f;

// How fast the pairs of lines are turned into one another, in turns a second: the fewer the lines, the
// fewer the pitches they hold and the faster it must be for none to outlast the rest. A note held at
// 440 Hz strays by 0.2 Hz of the one and by 1.3 of the other, a twentieth of a semitone at most. Each
// pair has a rate of its own about that, by the golden ratio, which repeats nothing.
constexpr double kTurnsOfSixteen = 0.1;
constexpr double kTurnsOfEight = 0.4;
constexpr double kLeastTurn = 0.4;
constexpr double kMoreTurn = 1.2;
constexpr double kGolden = 0.618034;

// Four frames of a line, or a frame of four lines.
constexpr std::size_t kLanes = 4;
using Four = float __attribute__((vector_size(kLanes * sizeof(float))));


Four Load(const float *pFrom)
{
	Four four;
	std::memcpy(&four, pFrom, sizeof(four));
	return four;
}


void Store(Four four, float *pTo)
{
	std::memcpy(pTo, &four, sizeof(four));
}


// Four frames of each of four lines to four lines of each of four frames, and back.
void Transpose(Four &a, Four &b, Four &c, Four &d)
{
	const Four ab = __builtin_shufflevector(a, b, 0, 4, 1, 5);
	const Four cd = __builtin_shufflevector(c, d, 0, 4, 1, 5);
	const Four abAfter = __builtin_shufflevector(a, b, 2, 6, 3, 7);
	const Four cdAfter = __builtin_shufflevector(c, d, 2, 6, 3, 7);
	a = __builtin_shufflevector(ab, cd, 0, 1, 4, 5);
	b = __builtin_shufflevector(ab, cd, 2, 3, 6, 7);
	c = __builtin_shufflevector(abAfter, cdAfter, 0, 1, 4, 5);
	d = __builtin_shufflevector(abAfter, cdAfter, 2, 3, 6, 7);
}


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
	return static_cast<std::size_t>(seconds * kRate);
}


// How much a sound is of itself after that long, falling by 60 dB in decay.
double Left(double seconds, double decay)
{
	return std::pow(10.0, -kDecades * seconds / decay);
}


double CosineAt(double hertz)
{
	return std::cos(2.0 * std::numbers::pi * hertz / kRate);
}


// What a one-pole low-pass that leaves the lows alone keeps of itself, to leave that share of
// kBrightHertz.
double PoleFor(double share)
{
	if (share >= 1.0)
		return 0.0;
	const double power = share * share;
	const double across = 1.0 - power * CosineAt(kBrightHertz);
	return (across - std::sqrt(across * across - (1.0 - power) * (1.0 - power))) / (1.0 - power);
}


// How much of a pitch that low-pass lets through.
double PassedAt(double hertz, double pole)
{
	return (1.0 - pole) / std::sqrt(1.0 + pole * pole - 2.0 * pole * CosineAt(hertz));
}
} // namespace


void Reverb::Tune(const RoomSound &sound, Lines lines)
{
	static_assert(kBlock < kShortestSeconds * kRate);
	m_count = static_cast<std::size_t>(lines);
	const auto count = static_cast<double>(m_count);
	const double shortest =
	    std::max(kShortestShare * double{sound.across} / kMetresASecond, kShortestSeconds);
	double longest = shortest * kLongestRatio;
	const auto length = [&](std::size_t line)
	{ return shortest * std::pow(longest / shortest, static_cast<double>(line) / (count - 1.0)); };
	const auto together = [&]
	{
		double seconds = 0.0;
		for (std::size_t line = 0; line < m_count; ++line)
			seconds += length(line);
		return seconds;
	};
	while (longest < kLongestSeconds && together() < kModesShare * double{sound.seconds})
		longest *= kLengthen;

	const double decay = sound.seconds;
	std::size_t last = 0;
	for (std::size_t line = 0; line < m_count; ++line)
	{
		last = PrimeFrom(std::max(Frames(length(line)), last + 1));
		m_lines[line] = {std::vector<float>(last), 0};
		const double seconds = static_cast<double>(last) / kRate;
		// The low-pass takes a little of the middle too, and is told of what is given back for it.
		const double asked = Left(seconds, decay);
		const double highs = Left(seconds, decay * double{sound.bright});
		const double left = std::min(
		    asked / PassedAt(kMiddleHertz, PoleFor(highs / asked)),
		    Left(seconds, decay * kMostGivenBack));
		const double pole = PoleFor(highs / left);
		m_poles[line] = static_cast<float>(pole);
		m_gains[line] = static_cast<float>(left * (1.0 - pole));
		m_lowGains[line] =
		    static_cast<float>((Left(seconds, decay * double{sound.low}) - left) * (1.0 - pole));
	}
	m_lows = {};
	m_held = {};
	m_longest = last;

	const double turns = lines == Lines::Sixteen ? kTurnsOfSixteen : kTurnsOfEight;
	for (std::size_t pair = 0; pair < m_count / 2; ++pair)
	{
		double whole = 0.0;
		const double part = std::modf(static_cast<double>(pair) * kGolden, &whole);
		const double turn = 2.0 * std::numbers::pi * part;
		m_cosines[pair] = static_cast<float>(std::cos(turn));
		m_sines[pair] = static_cast<float>(std::sin(turn));
		const double rate = turns * (kLeastTurn + kMoreTurn * part) * (pair % 2 == 0 ? 1.0 : -1.0);
		m_turns[pair] = static_cast<float>(2.0 * std::numbers::pi * rate / kRate);
	}

	const double diffuser = std::min(kDiffuserShare * shortest, kDiffuserSeconds);
	for (std::size_t channel = 0; channel < kChannels; ++channel)
		for (std::size_t index = 0; index < kDiffusers; ++index)
			m_diffusers[channel][index] = {
			    std::vector<float>(PrimeFrom(
			        Frames(diffuser * kDiffuserLengths[index] * (channel == 0 ? 1.0 : kRightLonger)))),
			    0};

	// A ring as strong in all as what comes in, whatever the room, but for the bands it loses sooner:
	// each channel reaches half of the lines, and their mean loss is what is left of them each time
	// round.
	const double kept = Left(together() / count, decay);
	m_level = static_cast<float>(sound.amount * std::sqrt((1.0 - kept * kept) / (count / 2.0)));
	m_quiet = m_longest;
}


void Reverb::Process(std::span<const float> in, std::span<float> out)
{
	JETTISON_ASSERT(in.size() == out.size());
	for (std::size_t from = 0; from < in.size(); from += kBlock * kChannels)
	{
		const std::size_t samples = std::min(kBlock * kChannels, in.size() - from);
		const std::span<const float> block = in.subspan(from, samples);
		const std::span<float> ring = out.subspan(from, samples);
		const bool nothing = std::ranges::all_of(block, [](float sample) { return sample == 0.0f; });
		if (nothing && m_quiet >= m_longest)
		{
			std::ranges::fill(ring, 0.0f);
			continue;
		}
		const bool silent = m_count == kMostLines ? ProcessBlock<kMostLines>(block, ring)
		                                          : ProcessBlock<kMostLines / 2>(block, ring);
		m_quiet = nothing && silent ? m_quiet + samples / kChannels : 0;
	}
}


template <std::size_t kLines> bool Reverb::ProcessBlock(std::span<const float> in, std::span<float> out)
{
	const std::size_t frames = in.size() / kChannels;
	alignas(Four) std::array<Block, kChannels> spread{};
	for (std::size_t frame = 0; frame < frames; ++frame)
		for (std::size_t channel = 0; channel < kChannels; ++channel)
		{
			const float sample = in[frame * kChannels + channel];
			spread[channel][frame] = std::abs(sample) <= kLoudest ? sample : 0.0f;
		}
	for (std::size_t channel = 0; channel < kChannels; ++channel)
		for (Line &diffuser : m_diffusers[channel])
			Diffuse(diffuser, std::span{spread[channel]}.first(frames));

	// What comes out of each line over the block, and then what goes back in.
	alignas(Four) std::array<Block, kLines> rung{};
	for (std::size_t line = 0; line < kLines; ++line)
	{
		const Line &from = m_lines[line];
		const std::size_t first = std::min(frames, from.samples.size() - from.at);
		std::copy_n(from.samples.data() + from.at, first, rung[line].data());
		std::copy_n(from.samples.data(), frames - first, rung[line].data() + first);
	}

	constexpr std::size_t kPairs = kLines / 2;
	std::array<Four, kPairs> cosines;
	std::array<Four, kPairs> sines;
	std::array<Four, kPairs> cosineSteps;
	std::array<Four, kPairs> sineSteps;
	for (std::size_t pair = 0; pair < kPairs; ++pair)
	{
		// So small a turn that a step along the tangent is one along the circle.
		constexpr Four kFrames{0.0f, 1.0f, 2.0f, 3.0f};
		const float cosine = m_cosines[pair];
		const float sine = m_sines[pair];
		cosines[pair] = cosine - sine * m_turns[pair] * kFrames;
		sines[pair] = sine + cosine * m_turns[pair] * kFrames;
		cosineSteps[pair] = Four{} - sine * m_turns[pair] * static_cast<float>(kLanes);
		sineSteps[pair] = Four{} + cosine * m_turns[pair] * static_cast<float>(kLanes);
		const float turn = m_turns[pair] * static_cast<float>(frames);
		const float cosineAfter = cosine - sine * turn;
		const float sineAfter = sine + cosine * turn;
		const float length = std::sqrt(cosineAfter * cosineAfter + sineAfter * sineAfter);
		m_cosines[pair] = cosineAfter / length;
		m_sines[pair] = sineAfter / length;
	}

	const auto lowTake =
	    static_cast<float>(1.0 - std::exp(-2.0 * std::numbers::pi * kLowHertz / kRate));
	const float unitary = 1.0f / std::sqrt(static_cast<float>(kLines));
	for (std::size_t from = 0; from < frames; from += kLanes)
	{
		std::array<Four, kLines> ring;
		for (std::size_t line = 0; line < kLines; ++line)
			ring[line] = Load(&rung[line][from]);

		// The filters go frame by frame, so four lines of each at once.
		const std::size_t count = std::min(kLanes, frames - from);
		for (std::size_t line = 0; line < kLines; line += kLanes)
		{
			Transpose(ring[line], ring[line + 1], ring[line + 2], ring[line + 3]);
			const Four gain = Load(&m_gains[line]);
			const Four lowGain = Load(&m_lowGains[line]);
			const Four pole = Load(&m_poles[line]);
			Four low = Load(&m_lows[line]);
			Four held = Load(&m_held[line]);
			for (std::size_t frame = 0; frame < count; ++frame)
			{
				Four &sample = ring[line + frame];
				low = low * (1.0f - lowTake) + sample * lowTake;
				held = held * pole + (sample * gain + low * lowGain);
				sample = held;
			}
			Store(low, &m_lows[line]);
			Store(held, &m_held[line]);
			Transpose(ring[line], ring[line + 1], ring[line + 2], ring[line + 3]);
		}

		// Even lines to the left and odd to the right, by turns added and taken away, so the two have
		// nothing in common and are as loud summed to one speaker.
		Four left{};
		Four right{};
		for (std::size_t line = 0; line < kLines; line += 4)
		{
			left += ring[line] - ring[line + 2];
			right += ring[line + 1] - ring[line + 3];
		}
		for (std::size_t frame = 0; frame < count; ++frame)
		{
			out[(from + frame) * kChannels] = left[frame] * m_level;
			out[(from + frame) * kChannels + 1] = right[frame] * m_level;
		}

		for (std::size_t pair = 0; pair < kPairs; ++pair)
		{
			const Four a = ring[pair];
			const Four b = ring[pair + kPairs];
			ring[pair] = cosines[pair] * a - sines[pair] * b;
			ring[pair + kPairs] = sines[pair] * a + cosines[pair] * b;
			cosines[pair] += cosineSteps[pair];
			sines[pair] += sineSteps[pair];
		}

		// Hadamard's matrix, by sums and differences.
		for (std::size_t half = 1; half < kLines; half *= 2)
			for (std::size_t block = 0; block < kLines; block += 2 * half)
				for (std::size_t line = block; line < block + half; ++line)
				{
					const Four a = ring[line];
					const Four b = ring[line + half];
					ring[line] = a + b;
					ring[line + half] = a - b;
				}
		for (std::size_t line = 0; line < kLines; ++line)
			Store(ring[line] * unitary + Load(&spread[line % kChannels][from]), &rung[line][from]);
	}

	bool silent = true;
	for (std::size_t line = 0; line < kLines; ++line)
	{
		Line &to = m_lines[line];
		const std::size_t first = std::min(frames, to.samples.size() - to.at);
		const std::span<const float> back = std::span{rung[line]}.first(frames);
		std::copy_n(back.data(), first, to.samples.data() + to.at);
		std::copy_n(back.data() + first, frames - first, to.samples.data());
		to.at = (to.at + frames) % to.samples.size();
		silent = silent && std::ranges::all_of(back, [](float s) { return std::abs(s) < kSilence; });
	}
	return silent;
}


// An all-pass, over as many frames at once as it is long.
void Reverb::Diffuse(Line &diffuser, std::span<float> samples)
{
	while (!samples.empty())
	{
		const std::size_t count = std::min(samples.size(), diffuser.samples.size() - diffuser.at);
		float *pHeld = diffuser.samples.data() + diffuser.at;
		for (std::size_t frame = 0; frame < count; ++frame)
		{
			const float before = pHeld[frame];
			const float held = samples[frame] + kDiffusion * before;
			pHeld[frame] = held;
			samples[frame] = before - kDiffusion * held;
		}
		diffuser.at = (diffuser.at + count) % diffuser.samples.size();
		samples = samples.subspan(count);
	}
}
} // namespace Jettison::Acoustics
