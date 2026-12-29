#pragma once

#include <chrono>
#include <deque>
#include <optional>

namespace Jettison::Time
{
// Where a piece of music is, in crotchets, at any time by the steady clock: its tempo, and how it has
// changed. Whoever leads says so: a game that plays a recording of a tempo it knows, from where the
// mixer has it (Audio::AudioSystem::PlayPositionAt), or what follows another's MIDI clock. Whoever goes
// by it asks, and need not know who leads: a note is judged by where the music was when it was struck,
// and what is to sound with the music is given ahead by when it will be there.
class MusicClock
{
  public:
	using Clock = std::chrono::steady_clock;

	// From a time on, gone by or to come, the music is at a place and goes on from there at so many
	// crotchets a minute, 0 for music that stands. What was said of that time and after it is taken
	// back; what was before it stays as it was. Throws std::invalid_argument for a tempo less than 0,
	// or a number that is not finite.
	void Set(Clock::time_point from, double place, double tempo);

	// The same from the place it will be at then, so that it does not jump. Throws std::logic_error
	// where the music has not begun by then.
	void SetTempo(Clock::time_point from, double tempo);

	// Nothing for a time before the music began, or longer ago than is kept: kKept changes.
	std::optional<double> PlaceAt(Clock::time_point time) const;

	// 0 where PlaceAt is nothing.
	double TempoAt(Clock::time_point time) const;

	// When the music is at a place, by all that has been said; the last such time, where it has jumped
	// back and will be there again. Nothing where it never is, as for one past where it stands.
	std::optional<Clock::time_point> TimeOf(double place) const;

	// The first change there is after a time: until then the music goes on as it does at the time.
	// Nothing where it goes on so for good.
	std::optional<Clock::time_point> ChangeAfter(Clock::time_point time) const;

	bool operator==(const MusicClock &) const = default;

	// A leader that corrects itself each crotchet is remembered for two minutes at 120 a minute, and
	// another's MIDI clock, at each of its ticks, for five seconds.
	static constexpr std::size_t kKept = 256;

  private:
	struct Change
	{
		Clock::time_point from;
		double place{0.0};
		double tempo{0.0};

		double PlaceAt(Clock::time_point time) const;

		bool operator==(const Change &) const = default;
	};

	const Change *At(Clock::time_point time) const;

	// In the order of their times.
	std::deque<Change> m_changes;
};
} // namespace Jettison::Time
