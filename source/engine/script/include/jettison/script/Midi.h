#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace Jettison::Script
{
// What a script asks an instrument (Input::MidiQuestion has what each is).
struct MidiAsking
{
	std::uint32_t port{0};
	std::span<const std::uint8_t> message;
	std::span<const std::uint8_t> last;
	std::span<const std::uint8_t> more;
	double seconds{1.0};
	std::uint32_t tries{1};
};

// What a script's midi imports do (docs/midi-mods.md), given to the host by what has the machine's MIDI
// (ScriptHost::PlayOn): the shell, where the game offers it. The host knows no MIDI, and a server gives
// none. A script is called by its name. Each call throws a std::exception, saying what, to refuse,
// which traps the script's call. Never calls into the host.
class Midi
{
  public:
	virtual ~Midi() = default;

	// The ports the game offers that there are now, by name.
	virtual std::vector<std::string> Ports() = 0;

	// The number the script is to call the port by, the same for one it has open already. Nothing, with
	// the reason logged, for one that is not offered or past those a script may have.
	virtual std::optional<std::uint32_t> Open(std::string_view script, std::string_view name) = 0;

	// How many bytes go at once, how long from one such piece to the next, and from one message to the
	// next, in seconds.
	virtual void SetPace(
	    std::string_view script, std::uint32_t port, std::uint32_t piece, double every,
	    double between) = 0;

	// A whole message, and a question, in its turn at the port: the number it is told of by, or 0, with
	// the reason logged, where too much waits already.
	virtual std::uint32_t Send(
	    std::string_view script, std::uint32_t port, std::span<const std::uint8_t> message) = 0;
	virtual std::uint32_t Ask(std::string_view script, const MidiAsking &asking) = 0;

	// Stops either; nothing for one that has ended.
	virtual void Stop(std::string_view script, std::uint32_t number) = 0;

	// How many bytes of it have gone, 0 for one that has ended.
	virtual std::uint32_t Gone(std::string_view script, std::uint32_t number) const = 0;

	// How many bytes have come of a message that has not ended.
	virtual std::uint32_t Coming(std::string_view script, std::uint32_t port) const = 0;

	// The player keeps the script from sending, from now on: all that it sends and asks is stopped.
	virtual void Still(std::string_view script) = 0;

	// The script trapped, stopped or was unloaded: what it sends is stopped, and its ports are not its
	// own any more.
	virtual void Forget(std::string_view script) = 0;
};

// The events a script granted "midi" hears, registered with Reflect as the names they have in a
// definition's events, and given to that script alone (ScriptHost::Tell). The bytes of a message are
// read by the handler that hears of it, with jettison_midi_read.

// A port it has open came or went, and once after it was opened. "Midi.Port".
struct MidiPort
{
	std::uint32_t port{0};
	bool listens{false};
	bool sends{false};

	bool operator==(const MidiPort &) const = default;
};

// A whole message came that answers no question of anybody's: a note, or what an instrument says
// unasked. "Midi.Heard".
struct MidiHeard
{
	std::uint32_t port{0};
	std::uint32_t size{0};

	// When, in presentation's seconds.
	double seconds{0.0};

	bool operator==(const MidiHeard &) const = default;
};

// As Input::MidiReply. "Midi.Reply".
enum class MidiReply : std::uint8_t
{
	More,
	Last,
	Nothing,
	Stopped,
	Lost
};

// What came of a question: an answer, or that none came. "Midi.Answered".
struct MidiAnswered
{
	std::uint32_t question{0};
	MidiReply reply{MidiReply::Last};

	// Which of the beginnings it has, counted through the last ones and then the others.
	std::uint32_t which{0};
	std::uint32_t size{0};
	double seconds{0.0};

	bool operator==(const MidiAnswered &) const = default;
};

// As Input::MidiEnd. "Midi.End".
enum class MidiEnd : std::uint8_t
{
	Gone,
	Stopped,
	Lost
};

// A message it sent has gone, or has not. "Midi.Sent".
struct MidiSent
{
	std::uint32_t number{0};
	MidiEnd end{MidiEnd::Gone};

	bool operator==(const MidiSent &) const = default;
};
} // namespace Jettison::Script
