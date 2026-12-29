#pragma once

#include <chrono>
#include <map>
#include <string>
#include <string_view>

#include <jettison/audio/AudioSystem.h>
#include <jettison/time/MusicClock.h>

namespace Jettison::SoundLab
{
// The lab's music: a quiet one to play to, or drums and a held chord to hear another tempo by. It goes
// by a clock of the lab's own, whose tempo the player turns, or by that of other gear.
class LabMusic
{
  public:
	using Clock = std::chrono::steady_clock;

	// Drums and a chord, whatever else wants music.
	void SetDrums(bool on)
	{
		m_drums = on;
	}


	bool Drums() const
	{
		return m_drums;
	}


	// A metronome's tick on each crotchet, louder on the first of four, with whatever music there is.
	void SetTicks(bool on)
	{
		m_ticks = on;
	}


	bool Ticks() const
	{
		return m_ticks;
	}


	// How fast the lab's own clock goes, as a share of the music's own tempo: within 0.8 to 1.25.
	void SetSpeed(double speed, Clock::time_point now = Clock::now());

	double Speed() const
	{
		return m_speed;
	}


	// Once a frame, with the clock of other gear, or null for the lab's own, and whether there is music
	// even without the drums. With no sound the clock goes all the same.
	void Update(
	    Audio::AudioSystem *pAudio, const Time::MusicClock *pFollowed, bool wanted,
	    Clock::time_point now = Clock::now());

	// What it goes by, given what is followed now, or null with no music.
	const Time::MusicClock *By(const Time::MusicClock *pFollowed) const;

	Audio::SourceHandle Source() const
	{
		return m_source;
	}


	// Empty with no music at its own tempo.
	std::string Said(const Audio::AudioSystem *pAudio, const Time::MusicClock *pFollowed) const;

	// Both the lab's have this tempo.
	static constexpr double kTempo = 120.0;

  private:
	void GiveTicks(Audio::AudioSystem &audio, const Time::MusicClock *pClock, Clock::time_point now);

	bool m_drums{false};
	bool m_ticks{false};
	double m_speed{1.0};

	// What plays, or empty; when that begins; and by what clock.
	std::string_view m_piece;
	Clock::time_point m_begins;
	Time::MusicClock m_own;
	Audio::SourceHandle m_source;

	// The ticks given and not yet gone by, by their crotchets.
	std::map<int, Audio::SourceHandle> m_given;
};
} // namespace Jettison::SoundLab
