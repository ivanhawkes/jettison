#pragma once

#include <doctest/doctest.h>

#include <fcntl.h>
#include <sound/asequencer.h>
#include <sys/ioctl.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <cerrno>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <format>
#include <span>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#include <jettison/core/Descriptor.h>
#include <jettison/input/Midi.h>

#include "MidiClient.h"

// What the MIDI suites share: an instrument of the machine's own sequencer, played and heard by no one
// else.
namespace Jettison::Input
{
using Clock = std::chrono::steady_clock;


inline bool HasSequencer()
{
	const Core::UniqueDescriptor sequencer{::open("/dev/snd/seq", O_RDWR | O_CLOEXEC)};
	return sequencer.Get() >= 0;
}


// An instrument of this process's own, plugged in for as long as it is: a client of the kernel's
// sequencer with one port to play by and to hear by, which no other program is to route to or from, so
// none shows it.
class Instrument
{
  public:
	explicit Instrument(const std::string &name)
	    : m_sequencer{::open("/dev/snd/seq", O_RDWR | O_NONBLOCK | O_CLOEXEC)}
	{
		REQUIRE(m_sequencer.Get() >= 0);
		int client = 0;
		REQUIRE(::ioctl(m_sequencer.Get(), SNDRV_SEQ_IOCTL_CLIENT_ID, &client) == 0);
		snd_seq_client_info own{};
		own.client = client;
		REQUIRE(::ioctl(m_sequencer.Get(), SNDRV_SEQ_IOCTL_GET_CLIENT_INFO, &own) == 0);
		std::strncpy(own.name, name.c_str(), sizeof(own.name) - 1);
		REQUIRE(::ioctl(m_sequencer.Get(), SNDRV_SEQ_IOCTL_SET_CLIENT_INFO, &own) == 0);
		snd_seq_client_pool pool{};
		pool.client = client;
		REQUIRE(::ioctl(m_sequencer.Get(), SNDRV_SEQ_IOCTL_GET_CLIENT_POOL, &pool) == 0);
		pool.input_pool = 2000;
		REQUIRE(::ioctl(m_sequencer.Get(), SNDRV_SEQ_IOCTL_SET_CLIENT_POOL, &pool) == 0);

		// What it hears is stamped by a clock of its own, as an instrument's cable would bring it.
		snd_seq_queue_info queue{};
		queue.owner = client;
		REQUIRE(::ioctl(m_sequencer.Get(), SNDRV_SEQ_IOCTL_CREATE_QUEUE, &queue) == 0);
		m_queue = queue.queue;
		snd_seq_event start{};
		start.type = SNDRV_SEQ_EVENT_START;
		start.queue = SNDRV_SEQ_QUEUE_DIRECT;
		start.dest = {SNDRV_SEQ_CLIENT_SYSTEM, SNDRV_SEQ_PORT_SYSTEM_TIMER};
		start.data.queue.queue = static_cast<unsigned char>(m_queue);
		REQUIRE(::write(m_sequencer.Get(), &start, sizeof(start)) == sizeof(start));

		// Once it has started, which waits for the interrupt of the timer that all clocks share.
		std::this_thread::sleep_for(std::chrono::milliseconds{20});
		for (int reading = 0; reading < 32; ++reading)
		{
			snd_seq_queue_status status{};
			status.queue = m_queue;
			REQUIRE(::ioctl(m_sequencer.Get(), SNDRV_SEQ_IOCTL_GET_QUEUE_STATUS, &status) == 0);
			m_began = std::min(m_began, Clock::now() - DurationOf(status.time));
			std::this_thread::sleep_for(std::chrono::microseconds{300});
		}
		snd_seq_port_info port{};
		port.addr.client = static_cast<unsigned char>(client);
		std::strncpy(port.name, (name + " MIDI 1").c_str(), sizeof(port.name) - 1);
		port.capability = SNDRV_SEQ_PORT_CAP_READ | SNDRV_SEQ_PORT_CAP_SUBS_READ |
		                  SNDRV_SEQ_PORT_CAP_WRITE | SNDRV_SEQ_PORT_CAP_SUBS_WRITE |
		                  SNDRV_SEQ_PORT_CAP_NO_EXPORT;
		port.type = SNDRV_SEQ_PORT_TYPE_MIDI_GENERIC;
		port.flags = SNDRV_SEQ_PORT_FLG_TIMESTAMP | SNDRV_SEQ_PORT_FLG_TIME_REAL;
		port.time_queue = static_cast<unsigned char>(m_queue);
		REQUIRE(::ioctl(m_sequencer.Get(), SNDRV_SEQ_IOCTL_CREATE_PORT, &port) == 0);
		m_own = port.addr;
	}


	void Note(bool on, int key, int strength) const
	{
		snd_seq_event event{};
		event.type = on ? SNDRV_SEQ_EVENT_NOTEON : SNDRV_SEQ_EVENT_NOTEOFF;
		event.data.note.note = static_cast<unsigned char>(key);
		event.data.note.velocity = static_cast<unsigned char>(strength);
		Send(event);
	}


	void Control(int type, int param, int value) const
	{
		snd_seq_event event{};
		event.type = static_cast<snd_seq_event_type_t>(type);
		event.data.control.channel = 2;
		event.data.control.param = static_cast<unsigned>(param);
		event.data.control.value = value;
		Send(event);
	}


	void Exclusive(const std::vector<std::uint8_t> &piece) const
	{
		snd_seq_event event{};
		event.type = SNDRV_SEQ_EVENT_SYSEX;
		event.flags = SNDRV_SEQ_EVENT_LENGTH_VARIABLE;
		event.data.ext.len = static_cast<unsigned>(piece.size());
		Send(event, piece);
	}


	// What was sent to it since the last call, each with its time by the kernel.
	std::vector<MidiMessage> Heard() const
	{
		std::vector<MidiMessage> heard;
		std::array<snd_seq_event, 256> events;
		for (;;)
		{
			const ssize_t count = ::read(m_sequencer.Get(), events.data(), sizeof(events));
			if (count <= 0)
			{
				REQUIRE(errno == EAGAIN);
				return heard;
			}
			for (const snd_seq_event &event :
			     std::span{events}.first(static_cast<std::size_t>(count) / sizeof(snd_seq_event)))
				if (std::vector<std::uint8_t> bytes = BytesOf(event); !bytes.empty())
					heard.push_back(
					    {.at = m_began + DurationOf(event.time.time),
					     .port = 0,
					     .bytes = std::move(bytes)});
		}
	}

  private:
	void Send(snd_seq_event event, const std::vector<std::uint8_t> &extra = {}) const
	{
		event.source = m_own;
		event.dest = {SNDRV_SEQ_ADDRESS_SUBSCRIBERS, 0};
		event.queue = SNDRV_SEQ_QUEUE_DIRECT;
		std::vector<std::uint8_t> bytes(sizeof(event) + extra.size());
		std::memcpy(bytes.data(), &event, sizeof(event));
		std::ranges::copy(extra, bytes.begin() + sizeof(event));
		REQUIRE(::write(m_sequencer.Get(), bytes.data(), bytes.size()) > 0);
	}

	Core::UniqueDescriptor m_sequencer;
	snd_seq_addr m_own{};
	int m_queue{0};
	Clock::time_point m_began{Clock::time_point::max()};
};


template <typename Until> bool Within(Until until)
{
	const Clock::time_point end = Clock::now() + std::chrono::seconds{5};
	while (!until())
	{
		if (Clock::now() > end)
			return false;
		std::this_thread::sleep_for(std::chrono::milliseconds{1});
	}
	return true;
}


inline std::string NameOf(std::string_view what)
{
	return std::format("Jettison {} {}", what, ::getpid());
}
} // namespace Jettison::Input
