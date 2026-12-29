#pragma once

#include <sound/asequencer.h>

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <mutex>
#include <span>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include <jettison/core/Descriptor.h>
#include <jettison/input/Midi.h>

namespace Jettison::Input
{
// The machine's MIDI, by the kernel's own sequencer (/dev/snd/seq, its interface sound/asequencer.h),
// which every instrument plugged in and every program that plays MIDI has its ports on, and which
// stamps each message as the instrument's bytes come in. Why that and not JACK or a library is in
// docs/decisions.md, "UI, input and localisation". Linux alone.
class MidiSequencer
{
  public:
	// Called on the sequencer's own thread, in the order they came.
	using Deliver = std::function<void(MidiMessage)>;

	// Throws std::system_error where there is no sequencer or it cannot be opened.
	explicit MidiSequencer(Deliver deliver);
	~MidiSequencer();
	MidiSequencer(const MidiSequencer &) = delete;
	MidiSequencer &operator=(const MidiSequencer &) = delete;

	std::vector<std::string> Ports() const;

	// Every port of that name there is and that comes, as the number.
	void Listen(std::string name, std::uint32_t port);

	bool Connected(std::uint32_t port) const;

  private:
	// A client's number and its port's, as the sequencer has them.
	using Address = std::pair<std::uint8_t, std::uint8_t>;

	struct Port
	{
		Address address;
		std::string name;
	};

	// A port listened to, and what has come of a system exclusive message that comes in pieces.
	struct Source
	{
		std::uint32_t port{0};
		MidiMessage partial;
	};

	void Control(unsigned long request, void *argument, const char *doing) const;
	void StartQueue();
	std::vector<Port> Find() const;
	void ConnectAll();
	void Read();
	void Receive(std::span<const std::byte> bytes);
	void Receive(
	    const snd_seq_event &event, std::span<const std::uint8_t> extra,
	    std::chrono::steady_clock::time_point at);

	Deliver m_deliver;
	Core::UniqueDescriptor m_sequencer;
	Core::UniqueDescriptor m_stop;
	snd_seq_addr m_own{};
	int m_queue{0};

	// What the reading thread and the caller share.
	mutable std::mutex m_mutex;
	std::vector<std::pair<std::string, std::uint32_t>> m_wanted;
	std::map<Address, Source> m_sources;

	std::chrono::steady_clock::time_point m_last;
	std::thread m_reader;
};
} // namespace Jettison::Input
