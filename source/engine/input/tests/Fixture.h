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
#include <map>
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


// What an instrument has as the time of what it is sent: when it came, or when it was to come, by the
// clock of the queue that whoever sent it had the kernel send it by. That does not depend on how busy
// the machine is.
enum class Stamp : std::uint8_t
{
	Came,
	Due
};


// An instrument of this process's own, plugged in for as long as it is: a client of the kernel's
// sequencer with one port to play by and to hear by, which no other program is to route to or from, so
// none shows it.
class Instrument
{
  public:
	explicit Instrument(const std::string &name, Stamp stamp = Stamp::Came)
	    : m_sequencer{::open("/dev/snd/seq", O_RDWR | O_NONBLOCK | O_CLOEXEC)}, m_stamp{stamp}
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
		m_began = Began(m_queue);
		snd_seq_port_info port{};
		port.addr.client = static_cast<unsigned char>(client);
		std::strncpy(port.name, (name + " MIDI 1").c_str(), sizeof(port.name) - 1);
		port.capability = SNDRV_SEQ_PORT_CAP_READ | SNDRV_SEQ_PORT_CAP_SUBS_READ |
		                  SNDRV_SEQ_PORT_CAP_WRITE | SNDRV_SEQ_PORT_CAP_SUBS_WRITE |
		                  SNDRV_SEQ_PORT_CAP_NO_EXPORT;
		port.type = SNDRV_SEQ_PORT_TYPE_MIDI_GENERIC;
		if (stamp == Stamp::Came)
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


	// Has the kernel send one of a clock's at a time, whatever this process does then.
	void Later(int type, Clock::time_point at) const
	{
		const auto time = std::chrono::nanoseconds{at - m_began};
		const auto seconds = std::chrono::floor<std::chrono::seconds>(time);
		snd_seq_event event{};
		event.type = static_cast<snd_seq_event_type_t>(type);
		event.flags = SNDRV_SEQ_TIME_STAMP_REAL | SNDRV_SEQ_TIME_MODE_ABS;
		event.time.time = {
		    static_cast<unsigned>(seconds.count()), static_cast<unsigned>((time - seconds).count())};
		event.queue = static_cast<unsigned char>(m_queue);
		Send(event);
	}


	// Has it hear what it plays as well: what the kernel then stamps for it and for whoever listens to
	// it is of one moment.
	void HearItself() const
	{
		snd_seq_port_subscribe own{};
		own.sender = m_own;
		own.dest = m_own;
		REQUIRE(::ioctl(m_sequencer.Get(), SNDRV_SEQ_IOCTL_SUBSCRIBE_PORT, &own) == 0);
	}


	// How many messages more the kernel holds for the one who listens to it, until those are read.
	int Room() const
	{
		snd_seq_query_subs listener{};
		listener.root = m_own;
		listener.type = SNDRV_SEQ_QUERY_SUBS_READ;
		REQUIRE(::ioctl(m_sequencer.Get(), SNDRV_SEQ_IOCTL_QUERY_SUBS, &listener) == 0);
		snd_seq_client_pool pool{};
		pool.client = listener.addr.client;
		REQUIRE(::ioctl(m_sequencer.Get(), SNDRV_SEQ_IOCTL_GET_CLIENT_POOL, &pool) == 0);
		return pool.input_free;
	}


	void Exclusive(const std::vector<std::uint8_t> &piece) const
	{
		snd_seq_event event{};
		event.type = SNDRV_SEQ_EVENT_SYSEX;
		event.flags = SNDRV_SEQ_EVENT_LENGTH_VARIABLE;
		event.data.ext.len = static_cast<unsigned>(piece.size());
		Send(event, piece);
	}


	// What was sent to it since the last call, a system exclusive message in the pieces it came in,
	// each with its time by the kernel: the epoch for what was due and was given to no queue. The
	// sender is still to be there for one that has those.
	std::vector<MidiMessage> Heard()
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
			const std::size_t read = static_cast<std::size_t>(count) / sizeof(snd_seq_event);
			for (std::size_t index = 0; index < read; ++index)
			{
				const snd_seq_event &event = events[index];
				std::vector<std::uint8_t> bytes = BytesOf(event);
				if (event.type == SNDRV_SEQ_EVENT_SYSEX)
				{
					// Its bytes fill the events after it.
					const auto *pBytes = reinterpret_cast<const std::uint8_t *>(&events[index + 1]);
					bytes.assign(pBytes, pBytes + event.data.ext.len);
					index += (bytes.size() + sizeof(event) - 1) / sizeof(event);
				}
				if (!bytes.empty())
					heard.push_back({.at = TimeOf(event), .port = 0, .bytes = std::move(bytes)});
			}
		}
	}

  private:
	// When a queue's clock began. It is never ahead, so the least of some readings is the nearest.
	Clock::time_point Began(int queue) const
	{
		Clock::time_point began = Clock::time_point::max();
		for (int reading = 0; reading < 32; ++reading)
		{
			snd_seq_queue_status status{};
			status.queue = queue;
			REQUIRE(::ioctl(m_sequencer.Get(), SNDRV_SEQ_IOCTL_GET_QUEUE_STATUS, &status) == 0);
			began = std::min(began, Clock::now() - DurationOf(status.time));
			std::this_thread::sleep_for(std::chrono::microseconds{300});
		}
		return began;
	}


	Clock::time_point TimeOf(const snd_seq_event &event)
	{
		if (m_stamp == Stamp::Came)
			return m_began + DurationOf(event.time.time);
		if (event.queue == SNDRV_SEQ_QUEUE_DIRECT)
			return {};
		if (!m_theirs.contains(event.queue))
			m_theirs[event.queue] = Began(event.queue);
		return m_theirs[event.queue] + DurationOf(event.time.time);
	}


	void Send(snd_seq_event event, const std::vector<std::uint8_t> &extra = {}) const
	{
		event.source = m_own;
		event.dest = {SNDRV_SEQ_ADDRESS_SUBSCRIBERS, 0};
		if ((event.flags & SNDRV_SEQ_TIME_STAMP_MASK) != SNDRV_SEQ_TIME_STAMP_REAL)
			event.queue = SNDRV_SEQ_QUEUE_DIRECT;
		std::vector<std::uint8_t> bytes(sizeof(event) + extra.size());
		std::memcpy(bytes.data(), &event, sizeof(event));
		std::ranges::copy(extra, bytes.begin() + sizeof(event));
		REQUIRE(::write(m_sequencer.Get(), bytes.data(), bytes.size()) > 0);
	}

	Core::UniqueDescriptor m_sequencer;
	Stamp m_stamp;
	snd_seq_addr m_own{};
	int m_queue{0};
	Clock::time_point m_began;

	// When the clocks began of the queues that it was sent by.
	std::map<int, Clock::time_point> m_theirs;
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
