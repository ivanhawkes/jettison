#include <jettison/acoustics/Ears.h>

#include <algorithm>
#include <atomic>
#include <bit>
#include <cmath>
#include <complex>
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
constexpr float kTapScale = 1.0f / 8192.0f;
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

// The pitch at whose time a head's size is held to, in the middle of those a sound's side is told by
// time at.
constexpr double kTimedHertz = 650.0;

// The pitches each of a reflection's bands is measured at, in hertz.
constexpr std::array<std::array<double, 4>, 3> kBandHertz{
    {{100.0, 170.0, 250.0, 340.0}, {450.0, 700.0, 1000.0, 1500.0}, {2200.0, 3200.0, 4700.0, 7000.0}}};

using Taps = std::array<float, Ears::kTaps>;


// The entry of the other ear, which hears the mirrored side.
std::size_t Mirrored(std::size_t at)
{
	const std::size_t column = at % kAzimuths;
	return at - column + (kAzimuths - column) % kAzimuths;
}


std::complex<double> At(const Taps &taps, double hertz)
{
	const std::complex<double> turn = std::polar(1.0, -2.0 * std::numbers::pi * hertz / kRate);
	std::complex<double> sum;
	for (std::size_t tap = taps.size(); tap-- > 0;)
		sum = sum * turn + double{taps[tap]};
	return sum;
}


// How late a filter itself is, in frames, at the pitch a side is told by time at.
float LateBy(const Taps &taps)
{
	return static_cast<float>(
	    -std::arg(At(taps, kTimedHertz)) * kRate / (2.0 * std::numbers::pi * kTimedHertz));
}


// The logarithm of a filter as a series in its taps, and the filter of one: what is added to the one
// multiplies the other, so that its share is decibels, pitch by pitch, and the filter still starts at
// once.
std::array<double, Ears::kTaps> LogarithmOf(const Taps &taps)
{
	std::array<double, Ears::kTaps> log{};
	log[0] = std::log(double{taps[0]});
	for (std::size_t at = 1; at < taps.size(); ++at)
	{
		double sum = 0.0;
		for (std::size_t each = 1; each < at; ++each)
			sum += static_cast<double>(each) * log[each] * double{taps[at - each]};
		log[at] = (double{taps[at]} - sum / static_cast<double>(at)) / double{taps[0]};
	}
	return log;
}


Taps FilterOf(const std::array<double, Ears::kTaps> &log)
{
	std::array<double, Ears::kTaps> filter{};
	filter[0] = std::exp(log[0]);
	for (std::size_t at = 1; at < filter.size(); ++at)
	{
		for (std::size_t each = 1; each <= at; ++each)
			filter[at] += static_cast<double>(each) * log[each] * filter[at - each];
		filter[at] /= static_cast<double>(at);
	}
	Taps taps;
	std::ranges::transform(filter, taps.begin(), [](double tap) { return static_cast<float>(tap); });
	return taps;
}


std::uint64_t NextId()
{
	static std::atomic<std::uint64_t> last{0};
	return ++last;
}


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


Ears::Ears(std::span<const std::byte> bytes, const EarFit &fit)
    : m_heard(kElevations * kAzimuths), m_id{NextId()}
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
		heard.rough.delay = next() * kDelayScale;
		if (heard.rough.delay < 1.0f || heard.rough.delay > float{kMostDelay})
			throw std::runtime_error("not the ears of a head: one hears too soon or too late");
		for (float &tap : heard.taps)
			tap = next() * kTapScale;
		if (!(heard.taps[0] > 0.0f))
			throw std::runtime_error("not the ears of a head: one filter does not start at once");
	}
	if (fit != EarFit{})
		Fit(fit);
	for (Heard &heard : m_heard)
		for (std::size_t band = 0; band < kBandHertz.size(); ++band)
		{
			double power = 0.0;
			for (const double hertz : kBandHertz[band])
				power += std::norm(At(heard.taps, hertz));
			heard.rough.bands[band] =
			    static_cast<float>(std::sqrt(power / static_cast<double>(kBandHertz[band].size())));
		}
}


// Each ear's time is moved by half of what the two are apart by, and what a changed shadow does to a
// filter's own is taken back out of its delay, so that the one number says when and the other how loud.
void Ears::Fit(const EarFit &fit)
{
	std::vector<float> times(m_heard.size());
	std::ranges::transform(
	    m_heard, times.begin(),
	    [](const Heard &heard) { return heard.rough.delay + LateBy(heard.taps); });
	float soonest = float{kMostDelay};
	for (std::size_t at = 0; at < m_heard.size(); ++at)
	{
		Heard &heard = m_heard[at];
		if (fit.shadow != 1.0f && at % kAzimuths > kAzimuths / 2)
		{
			const auto near = LogarithmOf(m_heard[Mirrored(at)].taps);
			auto far = LogarithmOf(heard.taps);
			for (std::size_t each = 0; each < far.size(); ++each)
				far[each] = std::lerp(near[each], far[each], double{fit.shadow});
			heard.taps = FilterOf(far);
		}
		heard.rough.delay = times[at] + 0.5f * (fit.size - 1.0f) * (times[at] - times[Mirrored(at)]) -
		                    LateBy(heard.taps);
		soonest = std::min(soonest, heard.rough.delay);
	}
	for (Heard &heard : m_heard)
		heard.rough.delay = std::min(heard.rough.delay - soonest + 1.0f, float{kMostDelay});
}


Ears::Side Ears::From(const Toward &toward) const
{
	Side side;
	Between(
	    toward,
	    [&side](std::size_t ear, const Heard &heard, float share)
	    {
		    side.delays[ear] += share * heard.rough.delay;
		    for (std::size_t tap = 0; tap < kTaps; ++tap)
			    side.taps[ear][tap] += share * heard.taps[tap];
	    });
	return side;
}


std::array<Ears::Rough, kChannels> Ears::RoughlyFrom(const Toward &toward) const
{
	std::array<Rough, kChannels> rough{};
	Between(
	    toward,
	    [&rough](std::size_t ear, const Heard &heard, float share)
	    {
		    rough[ear].delay += share * heard.rough.delay;
		    for (std::size_t band = 0; band < heard.rough.bands.size(); ++band)
			    rough[ear].bands[band] += share * heard.rough.bands[band];
	    });
	return rough;
}


template <typename Take> void Ears::Between(const Toward &toward, const Take &take) const
{
	const float length = std::hypot(toward.right, toward.up, toward.ahead);
	const float near = length > 0.0f ? std::min(length, 1.0f) : 0.0f;
	if (near < 1.0f)
	{
		// One within the head is heard by both as it is, as late as one ahead.
		const Heard within{
		    {1.0f}, {m_heard[kElevations / 2 * kAzimuths].rough.delay, {1.0f, 1.0f, 1.0f}}};
		for (std::size_t ear = 0; ear < kChannels; ++ear)
			take(ear, within, 1.0f - near);
	}
	if (near == 0.0f)
		return;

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
				take(ear, m_heard[at * kAzimuths + along % kAzimuths], near * up * share);
	}
}


namespace
{
// The nearer ear rests on a whole frame, where nothing is lost between two, and the far one as much
// later as it hears: a frame between them is 3 degrees of a sound ahead, and can be told.
float Late(const Ears::Side &side, std::size_t ear)
{
	const float sooner = std::ranges::min(side.delays);
	return std::round(sooner) + (side.delays[ear] - sooner);
}
} // namespace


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
		m_heardBy = pEars->Id();
		for (std::size_t ear = 0; ear < kChannels; ++ear)
			m_late[ear] = m_followed[ear] = Late(m_now, ear);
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
	if (right * right + up * up + ahead * ahead < kLeastTurn && ears.Id() == m_heardBy)
		return;
	m_next = ears.From(toward);
	m_toward = toward;
	m_heardBy = ears.Id();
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


void EarFilter::Delay(std::size_t ear, const float *pSound, std::span<float> out)
{
	const float to = Late(m_crossed != 0 ? m_next : m_now, ear);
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
	for (std::size_t done = 0; done < out.size();)
	{
		const float late = from + step * static_cast<float>(done + 1);
		const auto whole = static_cast<std::ptrdiff_t>(late);
		const float begins = late - static_cast<float>(whole);
		const std::size_t run = FramesBetween(begins, step, out.size() - done);
		const float *pAt = pSound + static_cast<std::ptrdiff_t>(done) - whole;
		float *pOut = &out[done];
		for (std::size_t frame = 0; frame < run; ++frame)
		{
			// The cubic through the four frames about it.
			const float past = begins + step * static_cast<float>(static_cast<std::int32_t>(frame));
			const float later = pAt[frame + 1];
			const float a = pAt[frame];
			const float b = pAt[static_cast<std::ptrdiff_t>(frame) - 1];
			const float c = pAt[static_cast<std::ptrdiff_t>(frame) - 2];
			pOut[frame] = a + 0.5f * past *
			                      (b - later +
			                       past * (2.0f * later - 5.0f * a + 4.0f * b - c +
			                               past * (3.0f * (a - b) + c - later)));
		}
		done += run;
	}
}
} // namespace Jettison::Acoustics
