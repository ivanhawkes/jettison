#include <jettison/acoustics/Ears.h>

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdint>
#include <numbers>
#include <stdexcept>
#include <utility>

#include <jettison/core/Assert.h>
#include <jettison/core/Bytes.h>

#include "Follow.h"
#include "Four.h"

namespace Jettison::Acoustics
{
namespace
{
// As scripts/make-ears.py writes them: a side each 5 degrees round and 15 up, by which a side between
// is within 1 dB of what was measured there, rms by thirds of an octave; and each number's units.
constexpr std::size_t kAzimuths = 72;
constexpr std::size_t kElevations = 13;
constexpr float kTapScale = 1.0f / 16384.0f;
constexpr float kDelayScale = 1.0f / 512.0f;
constexpr std::size_t kNumbers = 1 + Ears::kTaps;
constexpr std::size_t kFileBytes = kElevations * kAzimuths * kNumbers * sizeof(std::int16_t);

// How far a sound goes about the head before it is taken to be on another side, squared: half a degree,
// under what an ear can tell.
constexpr float kLeastTurn = 0.0087f * 0.0087f;

// How many frames one side takes to go over to the next: most of a frame of the picture, so that a head
// that turns is heard to, and not in steps.
constexpr std::size_t kCrossFrames = 512;

// How long an ear takes for two thirds of the way to how late it is to be, and the least two times are
// told apart by.
constexpr float kFollowFrames = 0.005f * kRate;
constexpr float kLeastDelay = 1e-3f;

// From none of a sound by the ears to all of it: 20 ms.
constexpr float kShareStep = 1.0f / (0.02f * kRate);

// Fours summed side by side, so that none waits for the sum before it.
constexpr std::size_t kFours = 4;
constexpr std::size_t kSummed = kFours * kLanes;


// The frames before the first lie just before pIn. Writes whole fours of fours, past the end if need
// be.
void Convolve(
    const float *pIn, std::size_t frames, const std::array<float, Ears::kTaps> &taps, float *pOut)
{
	for (std::size_t at = 0; at < frames; at += kSummed)
	{
		std::array<Four, kFours> sums{};
		for (std::size_t tap = 0; tap < taps.size(); ++tap)
			for (std::size_t four = 0; four < kFours; ++four)
				sums[four] += taps[tap] * Load(pIn + at + four * kLanes - tap);
		for (std::size_t four = 0; four < kFours; ++four)
			Store(sums[four], pOut + at + four * kLanes);
	}
}
} // namespace


Ears::Ears(std::span<const std::byte> bytes) : m_heard(kElevations * kAzimuths)
{
	if (bytes.size() != kFileBytes)
		throw std::runtime_error("not the ears of a head: it is of another length");
	const auto next = [&bytes]
	{
		const auto number =
		    static_cast<std::int16_t>(Core::LoadLittleEndian(bytes, sizeof(std::int16_t)));
		bytes = bytes.subspan(sizeof(std::int16_t));
		return static_cast<float>(number);
	};
	for (Heard &heard : m_heard)
	{
		heard.delay = next() * kDelayScale;
		if (heard.delay < 1.0f || heard.delay > float{kMostDelay})
			throw std::runtime_error("not the ears of a head: one hears too soon or too late");
		for (float &tap : heard.taps)
			tap = next() * kTapScale;
	}
}


Ears::Side Ears::From(const Toward &toward) const
{
	const float length = std::hypot(toward.right, toward.up, toward.ahead);
	const float near = length > 0.0f ? std::min(length, 1.0f) : 0.0f;
	Side side;
	for (std::size_t ear = 0; ear < kChannels; ++ear)
	{
		// One within the head is heard by both as it is, as late as one ahead.
		side.taps[ear][0] = 1.0f - near;
		side.delays[ear] = (1.0f - near) * m_heard[kElevations / 2 * kAzimuths].delay;
	}
	if (near == 0.0f)
		return side;

	constexpr float kTurn = 2.0f * std::numbers::pi_v<float>;
	const float height = std::asin(std::clamp(toward.up / length, -1.0f, 1.0f));
	const float row = (height / std::numbers::pi_v<float> + 0.5f) * float{kElevations - 1};
	const std::size_t under = std::min(static_cast<std::size_t>(row), kElevations - 2);
	const float over = row - static_cast<float>(under);
	for (std::size_t ear = 0; ear < kChannels; ++ear)
	{
		const float left = ear == 0 ? -toward.right : toward.right;
		const float round = std::atan2(left, toward.ahead) / kTurn;
		const float column = (round < 0.0f ? round + 1.0f : round) * float{kAzimuths};
		const auto before = static_cast<std::size_t>(column);
		const float past = column - static_cast<float>(before);
		for (const auto &[at, up] : {std::pair{under, 1.0f - over}, std::pair{under + 1, over}})
			for (const auto &[along, share] :
			     {std::pair{before, 1.0f - past}, std::pair{before + 1, past}})
			{
				const Heard &heard = m_heard[at * kAzimuths + along % kAzimuths];
				const float weight = near * up * share;
				side.delays[ear] += weight * heard.delay;
				for (std::size_t tap = 0; tap < kTaps; ++tap)
					side.taps[ear][tap] += weight * heard.taps[tap];
			}
	}
	return side;
}


void EarFilter::Process(std::span<float> stereo, const Ears *pEars, const Toward &toward)
{
	const bool first = !std::exchange(m_begun, true);
	if (m_share == 0.0f)
	{
		if (pEars == nullptr)
			return;
		Begin();
		m_now = pEars->From(toward);
		m_toward = toward;
		for (std::size_t ear = 0; ear < kChannels; ++ear)
			m_late[ear] = m_followed[ear] = std::round(m_now.delays[ear]);
		if (first)
			m_share = 1.0f;
	}
	for (std::size_t from = 0; from < stereo.size() && (pEars != nullptr || m_share > 0.0f);
	     from += kBlock * kChannels)
	{
		if (pEars != nullptr && m_crossed == 0)
			Aim(*pEars, toward);
		Hear(
		    stereo.subspan(from, std::min(kBlock * kChannels, stereo.size() - from)), pEars != nullptr);
	}
}


void EarFilter::Begin()
{
	m_crossed = 0;
	m_sound = {};
	m_past = {};
}


void EarFilter::Aim(const Ears &ears, const Toward &toward)
{
	const float right = toward.right - m_toward.right;
	const float up = toward.up - m_toward.up;
	const float ahead = toward.ahead - m_toward.ahead;
	if (right * right + up * up + ahead * ahead < kLeastTurn)
		return;
	m_next = ears.From(toward);
	m_toward = toward;
	m_crossed = 1;
}


void EarFilter::Hear(std::span<float> stereo, bool on)
{
	const std::size_t frames = stereo.size() / kChannels;
	std::array<float, kKept + kBlock> sound;
	std::ranges::copy(m_sound, sound.begin());
	for (std::size_t frame = 0; frame < frames; ++frame)
		sound[kKept + frame] = 0.5f * (stereo[frame * kChannels] + stereo[frame * kChannels + 1]);
	std::copy_n(sound.begin() + static_cast<std::ptrdiff_t>(frames), kKept, m_sound.begin());

	const bool crosses = m_crossed != 0;
	constexpr float kCrossStep = 1.0f / float{kCrossFrames};
	const float crossed = static_cast<float>(m_crossed) * kCrossStep;
	std::array<std::array<float, kBlock + kSummed>, kChannels> heard;
	std::array<float, kBlock + kSummed> next;
	for (std::size_t ear = 0; ear < kChannels; ++ear)
	{
		constexpr auto kPast = static_cast<std::ptrdiff_t>(Ears::kTaps);
		std::array<float, Ears::kTaps + kBlock + kSummed> come{};
		std::ranges::copy(m_past[ear], come.begin());
		Delay(ear, sound.data() + kKept, std::span{come}.subspan(Ears::kTaps, frames));
		std::copy_n(come.begin() + static_cast<std::ptrdiff_t>(frames), kPast, m_past[ear].begin());
		Convolve(come.data() + kPast, frames, m_now.taps[ear], heard[ear].data());
		if (!crosses)
			continue;
		Convolve(come.data() + kPast, frames, m_next.taps[ear], next.data());
		for (std::size_t frame = 0; frame < frames; ++frame)
		{
			const auto along = static_cast<float>(static_cast<std::int32_t>(frame));
			heard[ear][frame] +=
			    std::min(crossed + along * kCrossStep, 1.0f) * (next[frame] - heard[ear][frame]);
		}
	}
	if (crosses && (m_crossed += frames) > kCrossFrames)
	{
		m_now = m_next;
		m_crossed = 0;
	}

	const float to = on ? 1.0f : 0.0f;
	if (on && m_share == to)
	{
		for (std::size_t frame = 0; frame < frames; ++frame)
			for (std::size_t ear = 0; ear < kChannels; ++ear)
				stereo[frame * kChannels + ear] = heard[ear][frame];
		return;
	}
	for (std::size_t frame = 0; frame < frames; ++frame)
	{
		m_share = std::clamp(to, m_share - kShareStep, m_share + kShareStep);
		for (std::size_t ear = 0; ear < kChannels; ++ear)
		{
			float &sample = stereo[frame * kChannels + ear];
			sample += m_share * (heard[ear][frame] - sample);
		}
	}
}


// How late an ear is comes to rest on whole frames, where nothing is lost between two.
void EarFilter::Delay(std::size_t ear, const float *pSound, std::span<float> out)
{
	const float to = std::round((m_crossed != 0 ? m_next : m_now).delays[ear]);
	const float share = 1.0f - std::exp(-static_cast<float>(out.size()) / kFollowFrames);
	const float from = m_late[ear];
	m_followed[ear] = Follow(m_followed[ear], to, share, kLeastDelay);
	m_late[ear] = Follow(from, m_followed[ear], share, kLeastDelay);
	const float step = (m_late[ear] - from) / static_cast<float>(out.size());
	if (step == 0.0f && from == std::trunc(from))
	{
		std::copy_n(pSound - static_cast<std::ptrdiff_t>(from), out.size(), out.begin());
		return;
	}
	for (std::size_t frame = 0; frame < out.size(); ++frame)
	{
		// The cubic through the four frames about it.
		const float late = from + step * static_cast<float>(frame + 1);
		const auto whole = static_cast<std::ptrdiff_t>(late);
		const float past = late - static_cast<float>(whole);
		const float *pAt = pSound + static_cast<std::ptrdiff_t>(frame) - whole;
		const float later = pAt[1];
		const float a = pAt[0];
		const float b = pAt[-1];
		const float c = pAt[-2];
		out[frame] =
		    a +
		    0.5f * past *
		        (b - later +
		         past * (2.0f * later - 5.0f * a + 4.0f * b - c + past * (3.0f * (a - b) + c - later)));
	}
}
} // namespace Jettison::Acoustics
