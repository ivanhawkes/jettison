#include "LabMusic.h"

#include <algorithm>
#include <format>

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
	if (pAudio != nullptr)
		pAudio->SetMusicClock(By(pFollowed));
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
	if (pAudio != nullptr && !m_piece.empty())
		said += std::format(". {:.2f} ms from its clock", pAudio->Counters().musicLate * 1000.0);
	return said;
}
} // namespace Jettison::SoundLab
