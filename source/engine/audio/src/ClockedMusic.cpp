#include "ClockedMusic.h"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <utility>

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

// The same for what is stretched, whose pitch does not show it.
constexpr double kTakenUpStretched = 0.15;
constexpr double kMostHurried = 0.05;

// How far off its own tempo a piece is stretched, and how near it is before it no longer is: under a
// tenth of a semitone, which resampling it by is not heard; and the frames it goes from the one to the
// other over.
constexpr double kStretchedFrom = 0.005;
constexpr double kStretchedTo = 0.0025;
constexpr float kCross = 960.0f;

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


ClockedMusic::ClockedMusic(
    ma_resource_manager_data_source &file, std::uint32_t channels, bool loops,
    std::shared_ptr<MusicStretcher> pStretcher)
    : m_pFile{&file}, m_channels{channels}, m_loops{loops}, m_pStretcher{std::move(pStretcher)}
{
	if (m_pStretcher)
	{
		m_behind = m_pStretcher->Behind();
		m_leadIn.resize(MusicStretcher::kLeadIn * kMixChannels);
	}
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

	// Only once all of it is decoded: miniaudio says nothing of how far it is that another thread can
	// go by, and gives silence for the rest.
	if (ma_uint64 length = 0; m_length == 0 &&
	                          ma_resource_manager_data_source_result(m_pFile) != MA_BUSY &&
	                          ma_data_source_get_length_in_pcm_frames(m_pFile, &length) == MA_SUCCESS)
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
	if (!m_sounds && pLine != nullptr)
		Begin(wanted, pLine->speed);
	if (!m_sounds)
	{
		std::ranges::fill(out, 0.0f);
		m_late.store(0.0, std::memory_order_relaxed);
		return;
	}

	// What is wanted no more, or elsewhere, is let out first.
	const double off = wanted - m_at;
	const bool waits = m_wants && m_share < 1.0f;
	const bool stays =
	    pLine != nullptr && m_leaps == m_course.leaps && (waits || std::abs(off) < kLost * kRate);
	if (stays)
		m_late.store(off / pLine->speed / kRate, std::memory_order_relaxed);

	if (stays)
		m_wants = m_pStretcher && std::abs(m_speed - 1.0) > (m_wants ? kStretchedTo : kStretchedFrom);
	if (m_wants && !m_stretches)
		StartStretching();

	// The stretcher goes at the tempo there will be when what it is given then is heard.
	if (const MusicLine *pThen = m_wants ? LineAt(frame + static_cast<double>(m_behind.made)) : pLine)
		Smooth(pThen->speed);
	if (m_share < 1.0f)
	{
		// At its own pitch until the stretcher has something to be heard.
		const double bent = stays ? std::clamp(off / (kTakenUp * kRate), -kMostBent, kMostBent) : 0.0;
		const double step = m_wants ? 1.0 : m_speed * (1.0 + bent);
		Resample(step, out);
		m_at += step * frames;
	}
	if (m_stretches)
		HearStretched(out);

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


// Has it sound from there in its file.
void ClockedMusic::Begin(double at, double speed)
{
	std::array<float, kMixChannels> before{};
	Take(static_cast<std::int64_t>(std::floor(at)) - 1, before);
	m_sounds = true;
	m_leaps = m_course.leaps;
	m_at = at;
	m_speed = speed;
	m_wants = false;
	m_stretches = false;
	m_share = 0.0f;
	m_level = std::abs(before[0]) + std::abs(before[1]) < kQuiet ? 1.0f : 0.0f;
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


// From where the music will be when the first of what it now makes is heard.
void ClockedMusic::StartStretching()
{
	const double heard = static_cast<double>(m_frame + m_behind.made);
	const MusicLine *pLine = LineAt(heard);
	m_stretches = true;
	m_ahead = pLine != nullptr ? pLine->At(heard) : m_at;
	m_warming = m_behind.given + m_behind.made;
	m_taken =
	    static_cast<std::int64_t>(std::floor(m_ahead)) + static_cast<std::int64_t>(m_behind.given);
	Take(m_taken - static_cast<std::int64_t>(MusicStretcher::kLeadIn), m_leadIn);
	m_pStretcher->Begin(m_leadIn, m_speed);
}


// Crosses from what is resampled to what is stretched, once there is something of that, or back.
void ClockedMusic::HearStretched(std::span<float> out)
{
	const std::size_t frames = out.size() / kMixChannels;
	std::array<float, kStep * kMixChannels> stretched{};
	Stretch(std::span{stretched}.first(out.size()));
	if (m_warming > 0)
		m_warming -= std::min(m_warming, frames);
	else
		for (std::size_t at = 0; at < out.size(); ++at)
		{
			if (at % kMixChannels == 0)
				m_share = std::clamp(m_share + (m_wants ? 1.0f : -1.0f) / kCross, 0.0f, 1.0f);
			out[at] = m_share < 1.0f ? std::lerp(out[at], stretched[at], m_share) : stretched[at];
		}
	if (m_share == 1.0f)
		m_at = StretchedPlace(frames);
	m_stretches = m_wants || m_share > 0.0f;
}


void ClockedMusic::Stretch(std::span<float> out)
{
	const auto frames = static_cast<double>(out.size() / kMixChannels);
	const double heard = static_cast<double>(m_frame + m_behind.made);
	const MusicLine *pLine = LineAt(heard);
	const double off = pLine != nullptr ? pLine->At(heard) - m_ahead : 0.0;
	const double hurried = std::clamp(off / (kTakenUpStretched * kRate), -kMostHurried, kMostHurried);
	if (m_frame % kStep == 0)
		m_places[m_frame / kStep % kPlaces] = m_ahead;
	m_ahead += m_speed * (1.0 + hurried) * frames;

	constexpr auto kMostGiven = static_cast<std::size_t>(kStep * kFastest * (1.0 + kMostHurried)) + 2;
	std::array<float, kMostGiven * kMixChannels> given;
	const std::int64_t to =
	    static_cast<std::int64_t>(std::floor(m_ahead)) + static_cast<std::int64_t>(m_behind.given);
	const auto next = std::span{given}.first(static_cast<std::size_t>(to - m_taken) * kMixChannels);
	Take(m_taken, next);
	m_taken = to;
	m_pStretcher->Make(next, out);
}


// Where in the file what is heard after these frames is, by what the stretcher was given then.
double ClockedMusic::StretchedPlace(std::size_t frames) const
{
	if (m_behind.made < kStep)
		return m_ahead - m_speed * static_cast<double>(m_behind.made);
	const std::uint64_t frame = m_frame + frames - m_behind.made;
	const std::uint64_t step = frame / kStep;
	return std::lerp(
	    m_places[step % kPlaces], m_places[(step + 1) % kPlaces],
	    static_cast<double>(frame % kStep) / kStep);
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


// Silence for what cannot be read.
void ClockedMusic::ReadFile(std::int64_t from, std::span<float> into)
{
	const std::size_t frames = into.size() / kMixChannels;
	ma_uint64 read = 0;
	if (ma_data_source_seek_to_pcm_frame(m_pFile, static_cast<ma_uint64>(from)) == MA_SUCCESS)
		(void)ma_data_source_read_pcm_frames(m_pFile, into.data(), frames, &read);
	std::ranges::fill(into.subspan(static_cast<std::size_t>(read) * m_channels), 0.0f);
	if (m_channels == 1)
		for (std::size_t frame = frames; frame-- > 0;)
			into[frame * kMixChannels] = into[frame * kMixChannels + 1] = into[frame];
}
} // namespace Jettison::Audio
