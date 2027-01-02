#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace Jettison::Input
{
class MidiSequencer;

// One message of MIDI 1.0, whole: its status byte first, a system exclusive one from its 0xF0 to its
// 0xF7.
struct MidiMessage
{
	// When the machine had it from the instrument, by the clock AudioSystem::PlayPositionAt takes.
	std::chrono::steady_clock::time_point at;

	// The number MidiInput::Open gave the port, or what whoever fed it says.
	std::uint32_t port{0};

	std::vector<std::uint8_t> bytes;

	bool operator==(const MidiMessage &) const = default;
};

// A system exclusive message that is still coming in.
struct MidiComing
{
	std::size_t bytes{0};

	// When its last piece came.
	std::chrono::steady_clock::time_point at;
};

// A key struck or let go. A key struck with no strength is one let go, as MIDI has it.
struct MidiNote
{
	bool on{false};

	// From 0, where players count from 1.
	std::uint8_t channel{0};

	// 60 is middle C.
	std::uint8_t key{0};

	// How hard it was struck, or how fast let go, to 127.
	std::uint8_t strength{0};

	bool operator==(const MidiNote &) const = default;
};

enum class MidiPedalKind : std::uint8_t
{
	Sustain,
	Sostenuto,
	Soft
};

struct MidiPedal
{
	MidiPedalKind kind{MidiPedalKind::Sustain};
	std::uint8_t channel{0};

	// How far down it is, to 127: a pedal that only switches says 0 or 127, and down is from 64.
	std::uint8_t down{0};

	bool operator==(const MidiPedal &) const = default;
};

// What a message is, or nothing where it is something else.
std::optional<MidiNote> NoteOf(const MidiMessage &message);
std::optional<MidiPedal> PedalOf(const MidiMessage &message);

// What is played on instruments, by MIDI (docs/ui.md, "MIDI"). A game that wants it makes one; until it
// asks for the ports or opens one, nothing of the machine's is touched, and what it is fed is all there
// is. Called on one thread.
class MidiInput
{
  public:
	MidiInput();
	~MidiInput();
	MidiInput(const MidiInput &) = delete;
	MidiInput &operator=(const MidiInput &) = delete;

	// The ports there are to listen to now, by name. None where the machine has no MIDI.
	std::vector<std::string> Ports();

	// Listens to the port of that name from now on, and again each time it is plugged back in; one not
	// there yet is taken up when it is, with a warning in the log until then. Two instruments of one
	// model have the same names, and a name is both of them. Returns the number its messages carry, the
	// same for a name opened before. A port that is sent to (MidiOutput) may be listened to as well: an
	// instrument that sends back what it is sent is then heard as if that were played on it.
	std::uint32_t Open(std::string_view name);

	// Whether the port of that number is plugged in and listened to now. What was held on one that has
	// gone is not let go by any message.
	bool Connected(std::uint32_t port) const;

	// How much has come of a system exclusive message that has not ended; nothing where none is coming.
	std::optional<MidiComing> Coming(std::uint32_t port) const;

	// Gives a message as if a port had: a test's, or a performance's that was recorded. It is taken in
	// its turn, after what came before the call.
	void Feed(MidiMessage message);

	// Every message since the last Take, in the order they came, however long ago that was. The times
	// of one port's never go back.
	std::vector<MidiMessage> Take();

  private:
	// The machine's MIDI, opened by the first that needs it; null where there is none.
	MidiSequencer *Sequencer();

	std::mutex m_mutex;
	std::vector<MidiMessage> m_messages;
	std::vector<std::string> m_names;

	// Last, since its thread adds to the messages until it is gone.
	std::unique_ptr<MidiSequencer> m_pSequencer;
};
} // namespace Jettison::Input
