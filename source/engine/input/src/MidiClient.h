#pragma once

#include <sound/asequencer.h>

#include <chrono>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <jettison/core/Descriptor.h>

namespace Jettison::Input
{
enum class MidiWay : std::uint8_t
{
	Listen,
	Send
};

// This program on the machine's MIDI, the kernel's own sequencer (/dev/snd/seq, its interface
// sound/asequencer.h), with a port of its own to listen by or to send by, and a clock of its own. Every
// instrument plugged in and every program that plays MIDI has its ports there. Why that and not JACK or
// a library is in docs/decisions.md, "UI, input and localisation". Linux alone.
class MidiClient
{
  public:
	// A client's number and its port's, as the sequencer has them.
	using Address = std::pair<std::uint8_t, std::uint8_t>;

	struct Port
	{
		Address address;
		std::string name;
	};

	// How many messages the kernel holds, those that came until they are read and those to send until
	// their time, the most it allows: two seconds of all that a MIDI cable carries, 1000 messages a
	// second. It gives 200 and 500 unasked.
	static constexpr int kHeld = 2000;

	// Throws std::system_error where there is no sequencer or it cannot be opened, as all here does
	// that the sequencer refuses.
	explicit MidiClient(MidiWay way);

	// Starts the clock, looked at so many times a second for what is to be sent, or as the kernel has
	// it.
	void StartQueue(unsigned hertz = 0);

	// When the clock began, by the steady one, as it goes on from now on: it waits until it does, some
	// milliseconds, and passes over what has come by then.
	std::chrono::steady_clock::time_point QueueBegan() const;

	int Descriptor() const
	{
		return m_sequencer.Get();
	}


	int Queue() const
	{
		return m_queue;
	}


	const snd_seq_addr &Own() const
	{
		return m_own;
	}


	// Every port there is to listen to, or to send to, but this engine's own.
	std::vector<Port> Find() const;

	// Has what a port sends come to ours, or what ours sends to it be let through. One that cannot be
	// had is warned of, and false.
	bool Join(const Port &port) const;

	void Control(unsigned long request, void *argument, const char *doing) const;

  private:
	MidiWay m_way;
	Core::UniqueDescriptor m_sequencer;
	snd_seq_addr m_own{};
	int m_queue{0};
};

std::chrono::nanoseconds DurationOf(const snd_seq_real_time &time);

// The bytes of a message on the wire, or none for an event that is no message: the kernel has parsed an
// instrument's bytes into fields. A pitch bend's middle is 0 there and 8192 on the wire.
std::vector<std::uint8_t> BytesOf(const snd_seq_event &event);

// The other way: the event for a whole message, but nothing for a system exclusive one.
std::optional<snd_seq_event> EventOf(std::span<const std::uint8_t> bytes) noexcept;
} // namespace Jettison::Input
