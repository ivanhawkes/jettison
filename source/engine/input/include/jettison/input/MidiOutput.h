#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include <jettison/input/Midi.h>
#include <jettison/time/MusicClock.h>

namespace Jettison::Input
{
class MidiSender;

// A message of a part an instrument plays: whole, as MidiMessage::bytes, and where in the music, in
// crotchets, it is to go.
struct MidiPartMessage
{
	double place{0.0};
	std::vector<std::uint8_t> bytes;

	bool operator==(const MidiPartMessage &) const = default;
};

// How fast a port is given system exclusive messages: so many bytes at the most, and each such piece so
// long after the one before. A cable carries 3125 bytes a second, which this is unless it is set: more
// than that is lost by a port with a cable, without a word, once the kernel's 4096 bytes for it are
// full. Old gear may want longer, and an instrument by USB alone may take it faster.
struct MidiPace
{
	std::size_t piece{28};
	std::chrono::nanoseconds every{std::chrono::microseconds{8960}};

	// From one message's end to the next one's beginning: some gear is busy with what it was told.
	std::chrono::nanoseconds between{0};

	bool operator==(const MidiPace &) const = default;
};

// The largest piece that may be asked for: a quarter of what the kernel holds for a port.
inline constexpr std::size_t kMostMidiPiece = 1024;

// How a system exclusive message came to its end.
enum class MidiEnd : std::uint8_t
{
	// All of it was sent.
	Gone,

	// It was stopped; what had been begun was ended with an 0xF7.
	Stopped,

	// Its port was not there, or went.
	Lost
};

struct MidiProgress
{
	std::size_t gone{0};
	std::size_t size{0};

	bool operator==(const MidiProgress &) const = default;
};

// Sends MIDI: parts for instruments to play in the music, a clock that keeps other gear in time, and
// messages at times of their own (docs/ui.md, "MIDI output"). The kernel is given what is to come some
// two seconds ahead and lets each go at its time, whatever the frame is doing. A game that wants it
// makes one, for all its ports, and opens none that the player has not chosen; nothing goes to any
// other. Called on one thread.
//
// What sounds is let go, and gear by its clock stopped, as this is destroyed, and as the program is
// ended by a signal, but for SIGKILL.
class MidiOutput
{
  public:
	using Clock = std::chrono::steady_clock;

	MidiOutput();

	// With none of the machine's MIDI, for a test or to record: every port that is opened is there, and
	// each message is given to this instead, with its port, once Update is told of a time it has gone
	// by. With a clock too, that is asked for the time as the machine's is, while an Update works.
	explicit MidiOutput(
	    std::function<void(const MidiMessage &)> gone, std::function<Clock::time_point()> clock = {});
	~MidiOutput();

	// Has each message given to this too, as it goes to the machine's ports, for a game to show or to
	// record: at the Update after its time, and what is let go at the end as this is destroyed.
	void Tell(std::function<void(const MidiMessage &)> gone);

	MidiOutput(const MidiOutput &) = delete;
	MidiOutput &operator=(const MidiOutput &) = delete;

	// The ports there are to send to now, by name. None where the machine has no MIDI.
	std::vector<std::string> Ports();

	// Sends to the port of that name from now on, as MidiInput::Open listens to one: again each time it
	// is plugged back in, and to both of two of one name. Returns the number to call it by. Throws
	// std::logic_error where another MidiOutput has the machine's.
	std::uint32_t Open(std::string_view name);

	bool Connected(std::uint32_t port) const;

	// How much later all of a port's goes than it is due, or earlier for less than 0: each instrument
	// takes a time of its own to sound. Turned as the music plays, it is heard at once.
	void SetDelay(std::uint32_t port, Clock::duration delay);

	// What the port's instrument plays, for the whole of the music: it stands and goes on with it, and
	// is played again where the music goes back. As that jumps, or the part is another, what sounds is
	// let go, and the last of each controller, programme and bend before the place is sent first. In
	// the order of their places, from which it is sorted if it is not. Throws std::invalid_argument
	// for bytes that are not one whole message, or a system exclusive one, which no part has.
	void SetPart(std::uint32_t port, std::vector<MidiPartMessage> part);

	// Whether the port has the music's clock: 24 ticks a crotchet, a start at its beginning, a stop as
	// it stands, and where it jumps a stop, its place and a continue. That place is a semiquaver, as
	// MIDI has it, so gear goes on from the next one. Throws std::invalid_argument for a port whose own
	// clock is followed (MidiFollower), anywhere in the program.
	void SendClock(std::uint32_t port, bool on);

	// One message at a time of its own, or at once for one gone by: not the music's, so it is never
	// taken back. A port that is not there loses it. Throws as SetPart does: a system exclusive one
	// goes by SendExclusive.
	void Send(MidiMessage message);

	// Throws std::invalid_argument for bytes that are not one whole message, of whatever kind.
	static void Check(std::span<const std::uint8_t> bytes);

	// What is told once of a system exclusive message: how it ended, and when the last of it went.
	// Called by an Update, and may send more.
	using Ended = std::function<void(MidiEnd, Clock::time_point)>;

	// A whole system exclusive message, of any length, sent in pieces at the port's pace from the next
	// Update on and after those that were given before it: no frame waits for it, and one that takes
	// long has it pause. Until it has gone, the port's ticks, starts and stops go between its pieces,
	// as MIDI has it, and all else for the port waits: a note is late by it, and where it takes longer
	// than a note may be late by, the port's part stands and is taken up again after it. Returns the
	// number to ask for it by, from 1. Throws std::invalid_argument for bytes that are not one.
	std::uint64_t SendExclusive(std::uint32_t port, std::vector<std::uint8_t> bytes, Ended ended = {});

	// How much of it has gone; nothing once it has ended.
	std::optional<MidiProgress> Progress(std::uint64_t exclusive) const;

	// Ends it with an 0xF7 where it is, within some hundredths of a second, or leaves it out where it
	// has not begun. Nothing for one that has ended.
	void StopExclusive(std::uint64_t exclusive);

	// Throws std::invalid_argument for a piece of none or of more than kMostMidiPiece, or a time that
	// is none or less.
	void SetPace(std::uint32_t port, MidiPace pace);

	// Once a frame, with where the music is: the engine's own clock or another's that is followed
	// (MidiFollower::Music). What was given ahead and is no longer right, by a stop, a jump or another
	// tempo, is taken back and given again, but for what is due within a hundredth of a second. Music
	// that begins at a time to come begins on it, and one that has just begun is that much late.
	void Update(const Time::MusicClock &music, Clock::time_point now = Clock::now());

  private:
	struct Port;

	Port &At(std::uint32_t port);
	MidiSender *Sender();
	void Settle(std::uint32_t number, Clock::time_point before = Clock::time_point::max());
	void SettleExclusive(std::uint32_t number);
	void Rejoin(std::uint32_t number, std::uint64_t joined);
	void EndExclusive(Port &port, std::size_t index, MidiEnd how, Clock::time_point at);
	std::size_t CellsTaken() const;
	std::size_t Room() const;
	void PlanExclusive(Port &port, std::size_t cells) const;
	void Plan(Port &port, const Time::MusicClock &music, bool changed) const;
	bool GiveExclusive(std::uint32_t number);
	void GiveMusic(std::uint32_t number);
	void GiveOwn(std::uint32_t number);
	void TellSounding(std::uint32_t number);

	std::function<void(const MidiMessage &)> m_gone;

	// Whether that is all there is, and none of the machine's MIDI.
	bool m_alone{false};
	std::unique_ptr<MidiSender> m_pSender;

	// What the time is as an Update works: the machine's once there is a sender, or what a test gave.
	std::function<Clock::time_point()> m_clock;
	std::vector<std::unique_ptr<Port>> m_ports;

	// The music as it was last given, and whether something else of what was given has changed.
	Time::MusicClock m_music;
	bool m_changed{false};

	// How many system exclusive messages there have been, and what is still to be told of those that
	// ended.
	std::uint64_t m_exclusives{0};
	std::vector<std::function<void()>> m_ended;

	// Whether it has been said that an Update had no time to give what it worked out.
	bool m_saidLate{false};

	Clock::time_point m_now;

	// From when on the music was last taken back.
	Clock::time_point m_cut;
};
} // namespace Jettison::Input
