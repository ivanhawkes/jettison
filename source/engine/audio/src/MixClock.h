#pragma once

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <thread>

namespace Jettison::Audio
{
// Which frame the mixer is at by the steady clock, so that what is played on an instrument, whose time
// is by that, can be set against what is heard. A device asks for a block when it wants one, two at
// once or one late, so a block's own time is out by most of a block or more; what holds is their mean.
// The clock is that: frames go by at the mixer's rate from a start that is the mean of what the last
// few seconds' blocks each have it as.
//
// Begin and End are the mix thread's, about each block; the rest may be called by another meanwhile.
class MixClock
{
  public:
	using Clock = std::chrono::steady_clock;

	explicit MixClock(double rate) : m_rate{rate}
	{
	}


	void Begin(std::uint64_t frame, Clock::time_point now)
	{
		m_turn.fetch_add(1);
		const double start = Seconds(now) - static_cast<double>(frame) / m_rate;
		double mean = m_start.load(std::memory_order_relaxed);
		const double out = start - mean;
		if (m_blocks == 0 || std::abs(out) > kStall)
		{
			m_blocks = 1;
			mean = start;
		}
		else
		{
			m_blocks = std::min(m_blocks + 1, kBlocks);
			mean += out / m_blocks;
			const double spread = m_spread.load(std::memory_order_relaxed);
			m_spread.store(spread + (std::abs(out) - spread) / m_blocks, std::memory_order_relaxed);
		}
		m_start.store(mean, std::memory_order_relaxed);
	}


	void End()
	{
		m_turn.fetch_add(1);
	}


	// Runs a reading of the mixer's own numbers so that all of them are of between two blocks, waiting
	// out one that is being mixed.
	template <typename Read> auto Between(Read read) const
	{
		for (;;)
		{
			const std::uint32_t turn = m_turn.load();
			if (turn % 2 == 0)
			{
				const auto value = read();
				if (m_turn.load() == turn)
					return value;
			}
			std::this_thread::yield();
		}
	}


	// Not a whole number, and as good for a time to come as for one gone by. Before the first block, as
	// if the mixer had begun with the clock.
	double FrameAt(Clock::time_point time) const
	{
		return (Seconds(time) - m_start.load(std::memory_order_relaxed)) * m_rate;
	}

	Clock::time_point TimeOf(double frame) const
	{
		return Clock::time_point{std::chrono::round<Clock::duration>(
		    std::chrono::duration<double>{m_start.load(std::memory_order_relaxed) + frame / m_rate})};
	}

	// How far a block has come from its time by the clock, in seconds, on the mean of the same blocks.
	double Spread() const
	{
		return m_spread.load(std::memory_order_relaxed);
	}

  private:
	// Further out than this and it is no block come early or late: the device stood still, and goes on
	// from a new start. The longest block a sound server asks for is 43 ms (2048 frames).
	static constexpr double kStall = 0.1;

	// The blocks the mean is of, some seconds: long enough that one out by 20 ms moves it by a tenth of
	// a millisecond, short enough to keep up with a sound card whose crystal is not the machine's.
	static constexpr int kBlocks = 256;


	static double Seconds(Clock::time_point time)
	{
		return std::chrono::duration<double>{time.time_since_epoch()}.count();
	}

	double m_rate;
	int m_blocks{0};

	// Odd while a block is being mixed.
	std::atomic<std::uint32_t> m_turn{0};

	// When frame 0 was, in seconds of the steady clock.
	std::atomic<double> m_start{0.0};
	std::atomic<double> m_spread{0.0};
};
} // namespace Jettison::Audio
