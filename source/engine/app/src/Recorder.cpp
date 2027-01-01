#include "Recorder.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cerrno>
#include <cmath>
#include <csignal>
#include <cstring>
#include <format>
#include <limits>
#include <stdexcept>
#include <string>
#include <system_error>
#include <utility>

#include <jettison/audio/AudioSystem.h>
#include <jettison/core/Log.h>
#include <jettison/profile/FrameEvents.h>
#include <jettison/render/Screenshot.h>
#include <jettison/render/Temporal.h>
#include <jettison/time/FixedStep.h>

namespace Jettison::App
{
namespace
{
constexpr Core::Category kRecording{"recording"};

// A camera that turns further than this between two pictures, in radians, or moves further, in metres,
// than any does that follows something on foot, may have been cut.
constexpr double kSeenTurn = 0.2;
constexpr double kSeenMove = 5.0;

// How far before a line's time a frame may be and still be its own: a time is given, and a cut told of,
// to the microsecond, and a frame's own, its number by the step, may fall a rounding short of it.
constexpr double kLineSlack = 1e-6;

// How many times a picture is drawn, with nothing loading, for what its view wants and has not: a frame
// asks, the next reads and the one after draws it; what is still wanted then has no room.
constexpr int kMostTries = 3;

// A WAV file's header, for samples of 32-bit floats: the form of what follows, its format, and the size
// of its data, which is written as the file is finished.
constexpr std::uint16_t kWaveFloat = 3;
constexpr std::uint32_t kFormatBytes = 16;

struct WaveHeader
{
	std::array<char, 4> riff{'R', 'I', 'F', 'F'};
	std::uint32_t riffBytes{0};
	std::array<char, 4> wave{'W', 'A', 'V', 'E'};
	std::array<char, 4> format{'f', 'm', 't', ' '};
	std::uint32_t formatBytes{kFormatBytes};
	std::uint16_t kind{kWaveFloat};
	std::uint16_t channels{Audio::kMixChannels};
	std::uint32_t rate{Audio::kMixRate};
	std::uint32_t bytesASecond{Audio::kMixRate * Audio::kMixChannels * sizeof(float)};
	std::uint16_t frameBytes{Audio::kMixChannels * sizeof(float)};
	std::uint16_t sampleBits{8 * sizeof(float)};
	std::array<char, 4> data{'d', 'a', 't', 'a'};
	std::uint32_t dataBytes{0};
};
static_assert(sizeof(WaveHeader) == 44);
static_assert(std::endian::native == std::endian::little);


std::uint64_t FrameAt(double seconds, double step)
{
	const auto frame = Time::StepsFor(seconds, step, Time::StepRounding::Nearest);
	if (!frame)
		throw std::runtime_error(std::format("a recording cannot reach {} s", seconds));
	return *frame;
}


std::uint64_t SoundFrameAt(double seconds)
{
	return static_cast<std::uint64_t>(std::llround(seconds * Audio::kMixRate));
}


bool InLead(const Render::FrameSample &sample)
{
	return !sample.written && sample.count == 1;
}
} // namespace


RecordTimeline::RecordTimeline(const RecordArguments &recording, double step)
    : m_step{step}, m_shutter{recording.shutter}, m_samples{std::max(recording.samples, 1u)},
      m_draws{!recording.pictures.empty()}, m_first{FrameAt(recording.from, step)},
      m_end{std::max(FrameAt(recording.to, step), m_first + 1)},
      m_lead{m_first - std::min(m_first, FrameAt(recording.lead, step))}, m_sample{m_samples}
{
}


RecordTick RecordTimeline::Next()
{
	RecordTick tick;
	if (m_sample < m_samples)
	{
		// Each sample is of the middle of its share of the time the shutter is open.
		const double along = (static_cast<double>(m_sample) + 0.5) / static_cast<double>(m_samples);
		tick.time = (static_cast<double>(m_next - 1) + along * m_shutter) * m_step;
		tick.frame = m_next;
		tick.sounds = true;
		tick.whole = false;
		tick.sample = Render::FrameSample{
		    .written = m_sample + 1 == m_samples,
		    .index = m_sample,
		    .count = m_samples,
		    .turn = static_cast<std::uint32_t>((m_next - 1) * m_samples + m_sample)};
		++m_sample;
		return tick;
	}
	const std::uint64_t frame = m_next++;
	tick.time = static_cast<double>(frame) * m_step;
	tick.frame = m_next;
	tick.sounds = frame > m_first && frame <= m_end;
	tick.last = frame >= m_end;
	tick.skipped = !m_draws || frame < m_lead;
	if (!m_draws || frame < m_lead || frame >= m_end)
		return tick;
	if (frame >= m_first && m_samples > 1)
		m_sample = 0;
	else
		tick.sample =
		    Render::FrameSample{.written = frame >= m_first, .turn = static_cast<std::uint32_t>(frame)};
	return tick;
}


Recorder::Recorder(const RecordArguments &recording, double step)
    : m_recording{recording}, m_timeline{recording, step}
{
#ifdef SIGPIPE
	// A pipe whose reader has gone is a write that fails, and says so, rather than the end of the
	// program.
	std::signal(SIGPIPE, SIG_IGN);
#endif
	if (!recording.pictures.empty())
	{
		m_pictures = Open(recording.pictures);
		m_writer.emplace("recording");
	}
	if (!recording.sound.empty())
	{
		m_sound = Open(recording.sound);
		const WaveHeader header;
		Put(m_sound, recording.sound, &header, sizeof(header));
	}
}


Recorder::File Recorder::Open(const std::filesystem::path &path)
{
	File file{std::fopen(path.c_str(), "wb")};
	if (!file)
		throw std::runtime_error(
		    std::format(
		        "the recording's {} cannot be opened: {}", path.string(),
		        std::generic_category().message(errno)));
	return file;
}


void Recorder::Put(File &file, const std::filesystem::path &path, const void *pData, std::size_t bytes)
{
	if (std::fwrite(pData, 1, bytes, file.get()) != bytes)
		throw std::runtime_error(
		    std::format(
		        "the recording's {} could not be written: {}", path.string(),
		        std::generic_category().message(errno)));
}


void Recorder::Finish(File &file, const std::filesystem::path &path)
{
	if (std::fclose(file.release()) != 0)
		throw std::runtime_error(
		    std::format(
		        "the recording's {} could not be finished: {}", path.string(),
		        std::generic_category().message(errno)));
}


void Recorder::Advance(bool loading, std::span<const RunCommand> pending)
{
	const double before = m_tick.time;
	m_sees = false;
	if (!m_kept)
	{
		// The same picture again.
	}
	else if (loading)
		m_tick.sample.reset();
	else
	{
		const bool linesRan = m_held.has_value();
		m_tick = linesRan ? *std::exchange(m_held, std::nullopt) : m_timeline.Next();
		if (!linesRan && m_tick.whole && !m_tick.last &&
		    AnyCommandDue(pending, m_tick.frame, LinesTime()))
		{
			m_held = m_tick;
			m_tick.sample.reset();
			m_tick.skipped = false;
		}
		m_sees = m_tick.whole && !m_held;
		m_kept = !m_tick.sample;
		m_tries = 0;
	}
	m_seconds = m_tick.time - before;
}


double Recorder::LinesTime() const
{
	return m_tick.time + kLineSlack;
}


std::size_t Recorder::SoundFrames() const
{
	return SoundFrameAt(m_tick.time) - SoundFrameAt(m_tick.time - m_seconds);
}


void Recorder::TakeSound(std::span<const float> interleaved)
{
	if (!m_sound || !m_tick.sounds || interleaved.empty())
		return;
	Put(m_sound, m_recording.sound, interleaved.data(), interleaved.size_bytes());
	m_soundFrames += interleaved.size() / Audio::kMixChannels;
}


bool Recorder::See(const Render::CameraView &view)
{
	if (!m_sees)
		return false;
	const std::optional<Render::CameraView> last = std::exchange(m_seen, view);
	if (!last || !m_tick.sounds || m_tick.last)
		return false;
	const double moved =
	    glm::length((view.position - view.frameOrigin) - (last->position - last->frameOrigin));
	if (Render::TurnBetween(*last, view) <= kSeenTurn && moved <= kSeenMove)
		return false;
	Core::Log(Core::Severity::Info, kRecording, "Cut at {:.6f} s", m_tick.time);
	m_afterCut = true;
	return true;
}


bool Recorder::Careful() const
{
	return m_recording.careful || m_afterCut || m_draws > 0 || !m_tick.sample || InLead(*m_tick.sample);
}


bool Recorder::Keep(std::span<const std::string_view> wants, bool loading)
{
	++m_draws;
	for (const std::string_view want : wants)
		if (std::ranges::find(m_wanted, want) == m_wanted.end())
			m_wanted.push_back(want);
	m_tries = loading ? 0 : m_tries + 1;
	m_kept = wants.empty() || m_tries >= kMostTries;
	if (!m_kept)
		return false;
	Count(wants.empty());
	m_picturesKept += m_tick.sample->written ? 1 : 0;
	m_afterCut = m_afterCut && InLead(*m_tick.sample);
	return true;
}


void Recorder::Count(bool whole)
{
	const Render::FrameSample &sample = *m_tick.sample;
	const bool lead = InLead(sample);
	Found &found = lead ? m_foundInLead : m_foundAfter;
	++found.samples;
	const std::uint64_t again = std::exchange(m_draws, 0) - 1;
	const std::vector<std::string_view> wanted = std::exchange(m_wanted, {});
	if (wanted.empty())
		return;
	++found.wanting;
	found.again += again;
	if (lead || m_lastWanting != m_picturesKept)
		++found.pictures;
	if (!lead)
		m_lastWanting = m_picturesKept;
	std::string list;
	for (const std::string_view want : wanted)
		list += std::format("{}{}", list.empty() ? "" : ", ", want);
	Core::Log(
	    Core::Severity::Info, kRecording, "Found wanting at {:.6f} s, {}: {}; {} {} more", m_tick.time,
	    lead ? "in the lead"
	         : std::format("sample {} of picture {}", sample.index + 1, m_picturesKept + 1),
	    list, whole ? "whole when drawn" : "kept without it, drawn", again);
}


void Recorder::Take(const Render::TakenSample &taken)
{
	if (taken.wanting)
		throw std::runtime_error(
		    std::format(
		        "found wanting late: sample {} of picture {}, a mesh's page; --record-careful waits "
		        "for "
		        "each",
		        taken.sample.index + 1, m_picturesWritten + 1));
	if (taken.pPicture != nullptr)
		Write(*taken.pPicture);
}


void Recorder::Write(Render::Screenshot &picture)
{
	if (m_picturesWritten == 0)
	{
		m_width = picture.width;
		m_height = picture.height;
	}
	if (picture.width != m_width || picture.height != m_height ||
	    picture.order != Render::PixelOrder::Bgra)
		throw std::runtime_error("the recording's pictures changed their size or their form");
	{
		const Profile::ScopedEvent event{"recording", "the pictures' reader"};
		m_writer->Wait();
	}
	std::swap(m_writing, picture.pixels);
	m_writer->Start([this]
	                { Put(m_pictures, m_recording.pictures, m_writing.data(), m_writing.size()); });
	++m_picturesWritten;
}


void Recorder::Finish()
{
	if (m_writer)
		m_writer->Wait();
	if (!m_tick.last || (m_pictures && m_picturesWritten != m_timeline.Pictures()))
		throw std::runtime_error(
		    std::format(
		        "the run ended at {:.3f} s, before its recording did: {} of {} pictures", m_tick.time,
		        m_picturesWritten, m_timeline.Pictures()));
	if (m_pictures)
		Finish(m_pictures, m_recording.pictures);
	if (m_sound)
	{
		const std::uint64_t bytes = m_soundFrames * Audio::kMixChannels * sizeof(float);
		if (bytes > std::numeric_limits<std::uint32_t>::max() - sizeof(WaveHeader))
			throw std::runtime_error("the recording's sound is longer than a WAV file holds");
		WaveHeader header;
		header.dataBytes = static_cast<std::uint32_t>(bytes);
		header.riffBytes = static_cast<std::uint32_t>(bytes + sizeof(WaveHeader) - 8);
		if (std::fseek(m_sound.get(), 0, SEEK_SET) != 0)
			throw std::runtime_error(
			    "the recording's sound is not in a file: its header is written last");
		Put(m_sound, m_recording.sound, &header, sizeof(header));
		Finish(m_sound, m_recording.sound);
	}
	Core::Log(
	    Core::Severity::Info, kRecording, "Recorded {} pictures of {} x {}, and {} frames of sound",
	    m_picturesWritten, m_width, m_height, m_soundFrames);
	if (!m_recording.pictures.empty())
		for (const auto &[part, found] :
		     {std::pair{"in the lead", m_foundInLead}, std::pair{"after it", m_foundAfter}})
			Core::Log(
			    Core::Severity::Info, kRecording,
			    "Samples {}: {} drawn, {} found wanting, in {} pictures, and drawn {} times more", part,
			    found.samples, found.wanting, found.pictures, found.again);
}
} // namespace Jettison::App
