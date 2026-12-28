#include <jettison/acoustics/Reflections.h>

#include <algorithm>
#include <cmath>
#include <numbers>

#include <jettison/core/Assert.h>

namespace Jettison::Acoustics
{
namespace
{
// Between the pitches a surface's bands are said at, 125 Hz, 1 kHz and 5 kHz. Placed so, one filter for
// each leaves every surface of docs/audio.md's within 0.6 dB at all three, but grass, 1.2 at the
// highest.
constexpr double kLowHertz = 350.0;
constexpr double kHighHertz = 1800.0;

// How long a copy takes for two thirds of the way to where it is aimed. At a walk the picture's frames
// move an aim by some 10 samples, which must not be heard as a flutter.
constexpr float kFollowFrames = 0.015f * kRate;

// How far it may be from there and still go: 10 ms, a wall that comes 1.7 m nearer. What runs at 10 m/s
// is 2 behind.
constexpr float kFarFrames = 0.01f * kRate;

// The least two delays and two gains are told apart by.
constexpr float kLeastDelay = 1e-3f;
constexpr float kLeastGain = 1e-4f;

// What the filters hold under this is nothing, before it is too small for the processor to be quick
// with; and what is louder than the most, or no number, is left out: it would stay in them for good.
constexpr float kSilence = 1e-9f;
constexpr float kLoudest = 1000.0f;


float Follow(float now, float to, float share, float least)
{
	const float next = now + share * (to - now);
	return std::abs(to - next) < least ? to : next;
}


float ShareEachFrame(double hertz)
{
	return static_cast<float>(1.0 - std::exp(-2.0 * std::numbers::pi * hertz / kRate));
}
} // namespace


Reflections::Reflections()
    : m_lowShare{ShareEachFrame(kLowHertz)}, m_middleShare{ShareEachFrame(kHighHertz)}
{
	m_lines.fill(std::vector<float>(2 * kLineFrames));
}


void Reflections::Begin(const Each &aims)
{
	for (std::vector<float> &line : m_lines)
		std::ranges::fill(line, 0.0f);
	m_at = 0;
	m_low = 0.0f;
	m_middle = 0.0f;
	m_quiet = kLineFrames;
	for (std::size_t index = 0; index < kCount; ++index)
	{
		const Reflection &aim = aims[index];
		m_copies[index] = {aim.delay, aim.delay, aim.sides, aim.low, aim.high};
	}
}


std::size_t Reflections::Longest() const
{
	float longest = 0.0f;
	for (const Copy &copy : m_copies)
		if (copy.sides != std::array<float, kChannels>{})
			longest = std::max(longest, copy.delay);
	return static_cast<std::size_t>(longest) + 1;
}


void Reflections::Process(std::span<const float> in, std::span<float> out, const Each &aims)
{
	JETTISON_ASSERT(in.size() * kChannels == out.size());
	while (!in.empty())
	{
		const std::size_t frames = std::min({kBlock, in.size(), kLineFrames - m_at});
		const std::span<const float> block = in.first(frames);
		const bool nothing = std::ranges::all_of(block, [](float sample) { return sample == 0.0f; });
		m_quiet = nothing ? std::min(m_quiet + frames, kLineFrames) : 0;
		if (m_quiet == kLineFrames)
			Begin(aims);
		else
		{
			Take(block);
			m_given = {};
			const float share = 1.0f - std::exp(-static_cast<float>(frames) / kFollowFrames);
			for (std::size_t index = 0; index < kCount; ++index)
				Give(m_copies[index], aims[index], frames, share);
			for (std::size_t frame = 0; frame < frames; ++frame)
				for (std::size_t channel = 0; channel < kChannels; ++channel)
					out[frame * kChannels + channel] += m_given[channel][frame];
			m_at = (m_at + frames) % kLineFrames;
		}
		in = in.subspan(frames);
		out = out.subspan(frames * kChannels);
	}
}


void Reflections::Take(std::span<const float> in)
{
	for (std::size_t frame = 0; frame < in.size(); ++frame)
	{
		const float sample = std::abs(in[frame]) <= kLoudest ? in[frame] : 0.0f;
		m_low += m_lowShare * (sample - m_low);
		m_middle += m_middleShare * (sample - m_middle);
		const std::array<float, kBands> bands{sample, m_low, sample - m_middle};
		for (std::size_t band = 0; band < kBands; ++band)
			m_lines[band][m_at + frame] = m_lines[band][m_at + frame + kLineFrames] = bands[band];
	}
	for (float *pHeld : {&m_low, &m_middle})
		if (std::abs(*pHeld) < kSilence)
			*pHeld = 0.0f;
}


void Reflections::Give(Copy &copy, const Reflection &aim, std::size_t frames, float share)
{
	const float aimed = std::clamp(aim.delay, 0.0f, static_cast<float>(kMostDelay));
	bool far = std::abs(aimed - copy.followed) > kFarFrames;
	if (far && copy.sides == std::array<float, kChannels>{})
	{
		copy = {.delay = aimed, .followed = aimed, .low = aim.low, .high = aim.high};
		far = false;
	}
	const float from = copy.delay;
	const std::array<float, kChannels> before = copy.sides;
	for (std::size_t channel = 0; channel < kChannels; ++channel)
		copy.sides[channel] =
		    Follow(before[channel], far ? 0.0f : aim.sides[channel], share, kLeastGain);
	if (!far)
	{
		copy.followed = Follow(copy.followed, aimed, share, kLeastDelay);
		copy.delay = Follow(from, copy.followed, share, kLeastDelay);
		copy.low = Follow(copy.low, aim.low, share, kLeastGain);
		copy.high = Follow(copy.high, aim.high, share, kLeastGain);
	}
	if (before == std::array<float, kChannels>{} && copy.sides == before)
		return;

	const float over = 1.0f / static_cast<float>(frames);
	const float step = (copy.delay - from) * over;
	const float leftStep = (copy.sides[0] - before[0]) * over;
	const float rightStep = (copy.sides[1] - before[1]) * over;
	const float low = copy.low - 1.0f;
	const float high = copy.high - 1.0f;
	for (std::size_t done = 0; done < frames;)
	{
		// As many frames as lie between the same two samples of the line, one further on each frame.
		const float delay = std::max(from + step * static_cast<float>(done + 1), 0.0f);
		const auto whole = static_cast<std::size_t>(delay);
		const float past = delay - static_cast<float>(whole);
		auto left = static_cast<float>(frames - done);
		if (step > 0.0f)
			left = std::min(left, std::ceil((1.0f - past) / step));
		else if (step < 0.0f)
			left = std::min(left, std::floor(past / -step) + 1.0f);
		const std::size_t run = std::max(static_cast<std::size_t>(left), std::size_t{1});

		const std::size_t at = m_at + kLineFrames + done - whole;
		const float *pWhole = &m_lines[0][at];
		const float *pLow = &m_lines[1][at];
		const float *pHigh = &m_lines[2][at];
		const float *pWholeBefore = pWhole - 1;
		const float *pLowBefore = pLow - 1;
		const float *pHighBefore = pHigh - 1;
		float *pLeft = &m_given[0][done];
		float *pRight = &m_given[1][done];
		const float leftFrom = before[0] + leftStep * static_cast<float>(done);
		const float rightFrom = before[1] + rightStep * static_cast<float>(done);
		for (std::size_t each = 0; each < run; ++each)
		{
			const auto along = static_cast<float>(static_cast<std::int32_t>(each));
			const float later = past + step * along;
			const float now = pWhole[each] + low * pLow[each] + high * pHigh[each];
			const float then = pWholeBefore[each] + low * pLowBefore[each] + high * pHighBefore[each];
			const float sample = now + later * (then - now);
			pLeft[each] += sample * (leftFrom + leftStep * along);
			pRight[each] += sample * (rightFrom + rightStep * along);
		}
		done += run;
	}
}
} // namespace Jettison::Acoustics
