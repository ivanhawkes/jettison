#pragma once

#include <sound/asequencer.h>

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include <jettison/core/Descriptor.h>
#include <jettison/input/Midi.h>

#include "MidiClient.h"

namespace Jettison::Input
{
// What is played on the machine's MIDI ports, by the kernel's own sequencer (MidiClient.h), which
// stamps each message as the instrument's bytes come in.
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

	std::optional<MidiComing> Coming(std::uint32_t port) const;

  private:
	// A port listened to, and what has come of a system exclusive message that comes in pieces.
	struct Source
	{
		std::uint32_t port{0};
		MidiMessage partial;
		std::chrono::steady_clock::time_point pieceAt;
	};

	void ConnectAll();
	void Read();
	void Receive(std::span<const std::byte> bytes);
	void Receive(
	    const snd_seq_event &event, std::span<const std::uint8_t> extra,
	    std::chrono::steady_clock::time_point at);

	Deliver m_deliver;
	MidiClient m_client{MidiWay::Listen};
	Core::UniqueDescriptor m_stop;

	// What the reading thread and the caller share.
	mutable std::mutex m_mutex;
	std::vector<std::pair<std::string, std::uint32_t>> m_wanted;
	std::map<MidiClient::Address, Source> m_sources;

	std::chrono::steady_clock::time_point m_last;
	std::thread m_reader;
};
} // namespace Jettison::Input
