#include "ClockedMusic.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace Jettison::Audio
{
namespace
{
constexpr double kRate = kMixRate;

// So far off its clock, in seconds, a piece goes there at once: a device that stood still, as nothing
// else is let grow so large.
constexpr double kLost = 0.1;

// Slower or faster than this by its own tempo it is silent: no music is meant.
constexpr double kSlowest = 0.25;
constexpr double kFastest = 4.0;

// What it is off by is taken up in about so many seconds, by no more than so much of its speed: 17
// cents of pitch.
constexpr double kTakenUp = 0.5;
constexpr double kMostBent = 0.01;

// A clock's tempo is evened out over so many seconds, and the less the further it has gone from that,
// being then no jitter but another tempo: by twice as much at so far off.
constexpr double kEvened = 0.5;
constexpr double kJitter = 0.002;

// Frames over which it is let in or out amid a sound; and how quiet what it begins after is for it to
// begin at once, so that a beat keeps its edge.
constexpr float kEase = 128.0f;
constexpr float kQuiet = 0.003f;

// The filter a frame between two is made by: a windowed sinc of so many taps, at so many places
// between.
constexpr std::size_t kTaps = 16;
constexpr std::size_t kBefore = kTaps / 2 - 1;
constexpr std::size_t kBetween = 256;
using Taps = std::array<std::array<float, kTaps>, kBetween + 1>;


const Taps &Filter()
{
	static const Taps filter = []
	{
		Taps taps{};
		for (std::size_t place = 0; place <= kBetween; ++place)
		{
			std::array<double, kTaps> exact{};
			double sum = 0.0;
			for (std::size_t tap = 0; tap < kTaps; ++tap)
			{
				const double from = static_cast<double>(tap) - static_cast<double>(kBefore) -
				                    static_cast<double>(place) / kBetween;
				const double turn = std::numbers::pi * from;
				const double window = std::cos(turn / kTaps);
				exact[tap] = from == 0.0 ? 1.0 : std::sin(turn) / turn * window * window;
				sum += exact[tap];
			}
			for (std::size_t tap = 0; tap < kTaps; ++tap)
				taps[place][tap] = static_cast<float>(exact[tap] / sum);
		}
		return taps;
	}();
	return filter;
}
} // namespace


const MusicLine *MusicCourse::LineAt(double frame) const
{
	const MusicLine *pLine = nullptr;
	for (std::size_t line = 0; line < count; ++line)
		if (lines[line].from <= frame)
			pLine = &lines[line];
	return pLine;
}


ClockedMusic::ClockedMusic(ma_resource_manager_data_source &file, std::uint32_t channels, bool loops)
    : m_pFile{&file}, m_channels{channels}, m_loops{loops}
{
	(void)Filter();
	m_told.lines[0].speed = 1.0;
	m_told.count = 1;
	m_course = m_told;
}


void ClockedMusic::Go(const MusicCourse &course)
{
	const std::scoped_lock lock{m_telling};
	m_told = course;
}


void ClockedMusic::Read(std::span<float> interleaved)
{
	if (const std::unique_lock lock{m_telling, std::try_to_lock}; lock.owns_lock())
		m_course = m_told;
	if (ma_uint64 length = 0;
	    m_length == 0 && ma_data_source_get_length_in_pcm_frames(m_pFile, &length) == MA_SUCCESS)
		m_length = static_cast<std::int64_t>(length);
	while (!interleaved.empty())
	{
		const std::size_t frames = std::min(interleaved.size() / kMixChannels, kStep - m_frame % kStep);
		Step(interleaved.first(frames * kMixChannels));
		m_frame += frames;
		interleaved = interleaved.subspan(frames * kMixChannels);
	}
}


void ClockedMusic::Step(std::span<float> out)
{
	// By the line it will be on as the step ends, so that what begins within it is not late; and let in
	// before it begins, where that was told ahead, so that a beat it begins on is whole.
	const auto frames = static_cast<double>(out.size() / kMixChannels);
	const auto frame = static_cast<double>(m_frame);
	const MusicLine *pLine = LineAt(frame + frames - 1.0);
	if (pLine == nullptr)
		pLine = LineAt(frame + frames - 1.0 + double{kEase});
	if (m_length == 0)
		pLine = nullptr;
	const double wanted = pLine != nullptr ? pLine->At(frame) : 0.0;
	if (pLine != nullptr && !m_loops && wanted >= static_cast<double>(m_length))
	{
		m_over.store(true, std::memory_order_relaxed);
		pLine = nullptr;
	}
	if (!m_sounds && (pLine == nullptr || !Begin(wanted, pLine->speed)))
	{
		std::ranges::fill(out, 0.0f);
		m_late.store(0.0, std::memory_order_relaxed);
		return;
	}

	// What is wanted no more, or elsewhere, is let out first.
	const double off = wanted - m_at;
	const bool stays = pLine != nullptr && m_leaps == m_course.leaps && std::abs(off) < kLost * kRate;
	if (stays)
		m_late.store(off / pLine->speed / kRate, std::memory_order_relaxed);

	if (pLine != nullptr)
		Smooth(pLine->speed);
	const double bent = stays ? std::clamp(off / (kTakenUp * kRate), -kMostBent, kMostBent) : 0.0;
	const double step = m_speed * (1.0 + bent);
	Resample(step, out);
	m_at += step * frames;

	if (stays && m_level == 1.0f)
		return;
	for (std::size_t at = 0; at < out.size(); ++at)
	{
		if (at % kMixChannels == 0)
			m_level = std::clamp(m_level + (stays ? 1.0f : -1.0f) / kEase, 0.0f, 1.0f);
		out[at] *= m_level;
	}
	m_sounds = m_level > 0.0f;
}


// Null for silence.
const MusicLine *ClockedMusic::LineAt(double frame) const
{
	const MusicLine *pLine = m_course.LineAt(frame);
	return pLine != nullptr && pLine->speed >= kSlowest && pLine->speed <= kFastest ? pLine : nullptr;
}


// Has it sound from there in its file. Returns whether it does: not where that is not decoded yet.
bool ClockedMusic::Begin(double at, double speed)
{
	std::array<float, kMixChannels> before{};
	const auto first = static_cast<std::int64_t>(std::floor(at));
	m_lacks = false;
	Take(first, before);
	Take(first - 1, before);
	if (m_lacks)
		return false;
	m_sounds = true;
	m_leaps = m_course.leaps;
	m_at = at;
	m_speed = speed;
	m_level = std::abs(before[0]) + std::abs(before[1]) < kQuiet ? 1.0f : 0.0f;
	return true;
}


void ClockedMusic::Smooth(double speed)
{
	constexpr double kSlow = static_cast<double>(kStep) / (kEvened * kRate);
	const double off = (speed - m_speed) / speed / kJitter;
	m_speed += (speed - m_speed) * std::min(1.0, kSlow * (1.0 + off * off));
}


void ClockedMusic::Resample(double step, std::span<float> out)
{
	const std::size_t frames = out.size() / kMixChannels;
	const auto first = static_cast<std::int64_t>(std::floor(m_at));
	const double past = m_at - static_cast<double>(first);
	if (step == 1.0 && past == 0.0)
		return Take(first, out);

	constexpr auto kMostTaken = static_cast<std::size_t>(kStep * kFastest * (1.0 + kMostBent)) + 2;
	std::array<float, (kMostTaken + kTaps) * kMixChannels> in;
	const std::size_t taken =
	    static_cast<std::size_t>(past + step * static_cast<double>(frames)) + 1 + kTaps;
	Take(first - static_cast<std::int64_t>(kBefore), std::span{in}.first(taken * kMixChannels));
	const Taps &filter = Filter();
	for (std::size_t frame = 0; frame < frames; ++frame)
	{
		const double at = past + step * static_cast<double>(frame);
		const auto whole = static_cast<std::size_t>(at);
		const double between = (at - static_cast<double>(whole)) * kBetween;
		const auto place = static_cast<std::size_t>(between);
		const auto share = static_cast<float>(between - static_cast<double>(place));
		const std::array<float, kTaps> &lower = filter[place];
		const std::array<float, kTaps> &upper = filter[std::min(place + 1, kBetween)];
		const float *pIn = in.data() + whole * kMixChannels;
		float left = 0.0f;
		float right = 0.0f;
		for (std::size_t tap = 0; tap < kTaps; ++tap)
		{
			const float weight = lower[tap] + (upper[tap] - lower[tap]) * share;
			left += weight * pIn[tap * kMixChannels];
			right += weight * pIn[tap * kMixChannels + 1];
		}
		out[frame * kMixChannels] = left;
		out[frame * kMixChannels + 1] = right;
	}
}


// Laps counted on; silence before the file's start and, for one that does not loop, after its end.
void ClockedMusic::Take(std::int64_t from, std::span<float> into)
{
	while (!into.empty())
	{
		std::int64_t frames = static_cast<std::int64_t>(into.size() / kMixChannels);
		const std::int64_t at = from >= 0 && m_loops ? from % m_length : from;
		const bool within = at >= 0 && at < m_length;
		if (at < 0)
			frames = std::min(frames, -at);
		else if (within)
			frames = std::min(frames, m_length - at);
		const std::span<float> part = into.first(static_cast<std::size_t>(frames) * kMixChannels);
		if (within)
			ReadFile(at, part);
		else
			std::ranges::fill(part, 0.0f);
		into = into.subspan(part.size());
		from += frames;
	}
}


// Silence for what is not decoded yet.
void ClockedMusic::ReadFile(std::int64_t from, std::span<float> into)
{
	const std::size_t frames = into.size() / kMixChannels;
	ma_uint64 read = 0;
	if (ma_data_source_seek_to_pcm_frame(m_pFile, static_cast<ma_uint64>(from)) == MA_SUCCESS)
		(void)ma_data_source_read_pcm_frames(m_pFile, into.data(), frames, &read);
	m_lacks = m_lacks || read < frames;
	std::ranges::fill(into.subspan(static_cast<std::size_t>(read) * m_channels), 0.0f);
	if (m_channels == 1)
		for (std::size_t frame = frames; frame-- > 0;)
			into[frame * kMixChannels] = into[frame * kMixChannels + 1] = into[frame];
}
} // namespace Jettison::Audio
