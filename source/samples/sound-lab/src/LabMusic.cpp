#include "LabMusic.h"

#include <algorithm>
#include <cmath>
#include <format>
#include <optional>

namespace Jettison::SoundLab
{
namespace
{
constexpr std::string_view kQuiet = "audio/lab/drift-mono.flac";
constexpr std::string_view kDrums = "audio/lab/drums-and-chord.flac";

constexpr double kSlowest = 0.8;
constexpr double kFastest = 1.25;

// How long after it is asked for the music begins, so that it is decoded and its first beat whole.
constexpr std::chrono::milliseconds kAhead{200};

// The metronome: how loud a tick is that does not begin a bar, and how long ahead each is given.
constexpr std::string_view kTick = "audio/lab/tick.wav";
constexpr int kCrotchetsABar = 4;
constexpr float kLesser = 0.5f;
constexpr std::chrono::seconds kTicksAhead{1};
} // namespace


void LabMusic::SetSpeed(double speed, Clock::time_point now)
{
	m_speed = std::clamp(speed, kSlowest, kFastest);
	if (!m_piece.empty())
		m_own.SetTempo(std::max(now, m_begins), kTempo * m_speed);
}


void LabMusic::Update(
    Audio::AudioSystem *pAudio, const Time::MusicClock *pFollowed, bool wanted, Clock::time_point now)
{
	const std::string_view piece = m_drums ? kDrums : wanted ? kQuiet : std::string_view{};
	if (piece != m_piece)
	{
		m_piece = piece;
		m_own = {};
		m_begins = now + kAhead;
		if (!piece.empty())
			m_own.Set(m_begins, 0.0, kTempo * m_speed);
		if (pAudio != nullptr && piece.empty())
			pAudio->StopMusic();
		m_source =
		    pAudio != nullptr && !piece.empty() ? pAudio->PlayMusic(piece) : Audio::SourceHandle{};
	}
	if (pAudio == nullptr)
		return;
	GiveTicks(*pAudio, m_ticks ? By(pFollowed) : nullptr, now);
	pAudio->SetMusicClock(By(pFollowed));
}


// Gives those of the next second ahead. The mixer has them move as the clock does.
void LabMusic::GiveTicks(
    Audio::AudioSystem &audio, const Time::MusicClock *pClock, Clock::time_point now)
{
	if (pClock == nullptr)
	{
		for (const auto &[crotchet, tick] : m_given)
			audio.Stop(tick);
		m_given.clear();
		return;
	}
	const double here = pClock->PlaceAt(now).value_or(0.0);
	std::erase_if(m_given, [&](const auto &given) { return given.first < here; });
	const std::optional<double> there = pClock->PlaceAt(now + kTicksAhead);
	for (int crotchet = static_cast<int>(std::ceil(here)); there && crotchet <= *there; ++crotchet)
		if (!m_given.contains(crotchet))
			m_given[crotchet] = audio.PlayFlat(
			    kTick, Audio::Bus::Effects, false, crotchet % kCrotchetsABar == 0 ? 1.0f : kLesser,
			    Audio::Due{.at = static_cast<double>(crotchet), .dropsLate = true});
}


const Time::MusicClock *LabMusic::By(const Time::MusicClock *pFollowed) const
{
	if (m_piece.empty())
		return nullptr;
	return pFollowed != nullptr ? pFollowed : &m_own;
}


std::string LabMusic::Said(const Audio::AudioSystem *pAudio, const Time::MusicClock *pFollowed) const
{
	if (m_piece.empty() && m_speed == 1.0)
		return {};
	std::string said = std::format(
	    "{} at {:.2f} of its tempo, {:.0f} a minute",
	    m_piece.empty() ? "No music:"
	    : m_drums       ? "Drums and a chord"
	                    : "The quiet music",
	    m_speed, kTempo * m_speed);
	if (pFollowed != nullptr && !m_piece.empty())
		said = std::format(
		    "{} by the clock that is followed", m_drums ? "Drums and a chord" : "The quiet music");
	if (m_ticks && !m_piece.empty())
		said += ", with a tick on the beat";
	if (pAudio != nullptr && !m_piece.empty())
		said += std::format(". {:.2f} ms from its clock", pAudio->Counters().musicLate * 1000.0);
	return said;
}
} // namespace Jettison::SoundLab
