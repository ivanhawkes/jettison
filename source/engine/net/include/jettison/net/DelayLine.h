#pragma once

#include <algorithm>
#include <cstdint>
#include <iterator>
#include <optional>
#include <utility>
#include <vector>

#include <jettison/math/Random.h>
#include <jettison/net/Protocol.h>

namespace Jettison::Net
{
// A network's latency, jitter and loss played on one channel, in whatever ticks the caller counts (a
// client's milliseconds, a test's steps): what is sent at a tick arrives the latency later, give or
// take up to the jitter, and as the channel promises. A reliable channel loses nothing and keeps the
// order sent, each held behind the one before; an unreliable one loses each at the loss rate, and drops
// one older than one already delivered. Seeded, so every run delays and loses the same.
template <typename T> class DelayLine
{
  public:
	DelayLine(
	    Channel channel, Math::Random random, std::int64_t latency, std::int32_t jitter, double loss)
	    : m_channel{channel}, m_random{random}, m_latency{latency}, m_jitter{jitter}, m_loss{loss}
	{
	}


	void Send(std::int64_t now, T value)
	{
		std::int64_t at = now + m_latency + m_random.Range(-m_jitter, m_jitter);
		const bool lost = m_random.NextDouble() < m_loss;
		if (m_channel == Channel::Reliable)
			at = std::max(at, m_lastAt);
		else if (lost)
		{
			++m_sent;
			return;
		}
		m_lastAt = at;
		m_inFlight.push_back({at, m_sent++, std::move(value)});
	}


	// What has arrived by now, in the order sent.
	std::vector<T> Receive(std::int64_t now)
	{
		const auto due =
		    std::ranges::partition(m_inFlight, [&](const Packet &packet) { return packet.at > now; });
		std::vector<Packet> arrived{
		    std::make_move_iterator(due.begin()), std::make_move_iterator(due.end())};
		m_inFlight.erase(due.begin(), due.end());
		std::ranges::sort(arrived, {}, &Packet::sequence);
		std::vector<T> delivered;
		for (Packet &packet : arrived)
			if (!m_delivered || packet.sequence > *m_delivered)
			{
				m_delivered = packet.sequence;
				delivered.push_back(std::move(packet.value));
			}
		return delivered;
	}


	// When the next in flight arrives, or none while nothing is.
	std::optional<std::int64_t> NextArrival() const
	{
		const auto next = std::ranges::min_element(m_inFlight, {}, &Packet::at);
		return next == m_inFlight.end() ? std::nullopt : std::optional{next->at};
	}

  private:
	struct Packet
	{
		std::int64_t at{0};
		std::uint64_t sequence{0};
		T value;
	};

	Channel m_channel;
	Math::Random m_random;
	std::int64_t m_latency;
	std::int32_t m_jitter;
	double m_loss;
	std::int64_t m_lastAt{0};
	std::uint64_t m_sent{0};
	std::optional<std::uint64_t> m_delivered;
	std::vector<Packet> m_inFlight;
};
} // namespace Jettison::Net
