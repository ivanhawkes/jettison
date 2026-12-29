#pragma once

#include <chrono>
#include <cstdint>
#include <memory>
#include <string_view>
#include <vector>

#include <jettison/time/MusicClock.h>

namespace Jettison::Input
{
class MidiClaim;
class MidiInput;
struct MidiMessage;

// What the music does when the clock it follows is heard no more, though nobody stopped it.
enum class WhenLost : std::uint8_t
{
	// Goes on at its last tempo, and is with the clock again once that is back.
	GoOn,

	// Stands, until it is started or continued.
	Stop
};

// Follows another's MIDI clock, from one port, into a tempo and a place in the music (docs/ui.md,
// "Following another's clock"). Give it every message as it is taken; what is no clock's, and what is
// from another port, it passes over.
class MidiFollower
{
  public:
	using Clock = std::chrono::steady_clock;

	// Opens the port of that name and follows its clock. Throws std::invalid_argument for one that is
	// sent a clock (MidiOutput::SendClock), anywhere in the program: it may send that back, and the
	// music would follow itself.
	MidiFollower(MidiInput &midi, std::string_view port, WhenLost whenLost = WhenLost::GoOn);

	// Follows what is fed, by the number it is fed with. For a port of the machine's this keeps nobody
	// from sending it a clock.
	explicit MidiFollower(std::uint32_t port, WhenLost whenLost = WhenLost::GoOn);

	// In the order they came.
	void Hear(const MidiMessage &message);

	// Once a frame, when all that MidiInput::Take gave has been heard, with a time from before the
	// Take: whether the clock has gone silent, which is warned of once each time.
	void Update(Clock::time_point now);

	// Where the music is. Its place is nothing until the clock says start, continue or a place; it
	// jumps only as those and stop say, and is otherwise brought to where the clock has it by going a
	// little faster or slower. What it said of the time since the last tick may change with the next.
	const Time::MusicClock &Music() const
	{
		return m_music;
	}

	// Whether it was started and not stopped since.
	bool Runs() const
	{
		return m_runs;
	}

	// Whether the clock is heard, and its tempo is of enough ticks to be steady.
	bool Locked() const;

	// Crotchets a minute, whether the music runs or not, without the little by which Music goes faster
	// or slower to be where it should; 0 until there have been two ticks.
	double Tempo() const;

  private:
	void Tick(Clock::time_point at);
	void Follow(double time);
	void Explain();
	void Rephase(double time);
	void Trust();
	void Lead(Clock::time_point at, double time);
	void Stand(Clock::time_point at);
	double Noise() const;

	// None for what is fed.
	std::shared_ptr<const MidiClaim> m_pClaim;
	std::uint32_t m_port;
	WhenLost m_whenLost;
	Time::MusicClock m_music;

	bool m_runs{false};

	// The next tick is at a place that was said, and not at the next after the last.
	bool m_told{false};

	// The last tick's place in the song, in ticks. The one after it is where the music goes on from.
	std::int64_t m_count{-1};

	// When the last tick came, in seconds of the steady clock, and whether it is too long ago.
	double m_heard{0.0};
	bool m_silent{false};

	// The line through the ticks: when the last should have come and how long it is between two, of how
	// many ticks, and how far a tick is out of it.
	double m_line{0.0};
	double m_interval{0.0};
	int m_ticks{0};
	double m_noise{0.0};
	double m_out{0.0};

	// The line when no tick was last in doubt, the ticks since, and by how much they are late or early
	// in all.
	double m_sureLine{0.0};
	double m_sureInterval{0.0};
	std::vector<double> m_since;
	double m_late{0.0};
	double m_early{0.0};
};
} // namespace Jettison::Input
