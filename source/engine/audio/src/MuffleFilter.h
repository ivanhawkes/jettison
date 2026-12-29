#pragma once

#include <algorithm>
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <span>

#include <jettison/audio/AudioSystem.h>

namespace Jettison::Audio
{
// Wholly muffled: a one-pole low-pass at about 700 Hz, by the share of the way each sample moves the
// output (1 - e^(-2 pi 700 / 48000)), and about 8 dB quieter, so what is left is the low end of the
// sound, as through a wall.
inline constexpr float kMuffledPass = 0.0876f;
inline constexpr float kMuffledGain = 0.4f;

// How long a sound takes to be wholly muffled, or clear again: long enough that something passing
// between is a change in the sound rather than a gate.
inline constexpr std::uint32_t kMuffleEaseMilliseconds = 250;
inline constexpr float kMuffleStep = 1000.0f / (kMixRate * kMuffleEaseMilliseconds);

// How far what is let by of a sound may go a sample: from none to all of it in 10 ms, as the mixer
// eases what its distance lets by.
inline constexpr std::uint32_t kPassEaseMilliseconds = 10;
inline constexpr float kPassStep = 1000.0f / (kMixRate * kPassEaseMilliseconds);


// How much quieter a muffle by that much makes what it is dull with.
inline float MuffledGain(float amount)
{
	return 1.0f - amount * (1.0f - kMuffledGain);
}


// A one-pole low-pass that lowers as well, by an amount eased to. The mix thread's.
struct MuffleFilter
{
	float amount{0.0f};
	std::array<float, kMixChannels> held{};


	bool Clear(float to) const
	{
		return amount == 0.0f && to == 0.0f;
	}


	void Process(std::span<const float> in, std::span<float> out, float to)
	{
		if (Clear(to))
		{
			std::ranges::copy(in, out.begin());
			std::ranges::copy(in.last(kMixChannels), held.begin());
			return;
		}

		// By a copy, as the compiler cannot tell what is held from what is written: a third of the
		// time.
		std::array<float, kMixChannels> now = held;
		float at = amount;
		for (std::size_t frame = 0; frame < in.size(); frame += kMixChannels)
		{
			at = std::clamp(to, at - kMuffleStep, at + kMuffleStep);
			const float pass = 1.0f - at * (1.0f - kMuffledPass);
			const float gain = MuffledGain(at);
			for (std::size_t channel = 0; channel < kMixChannels; ++channel)
			{
				now[channel] += pass * (in[frame + channel] - now[channel]);
				out[frame + channel] = now[channel] * gain;
			}
		}
		held = now;
		amount = at;
	}
};


// How much of what comes by is let by, eased to. The mix thread's.
struct PassedGain
{
	float now{1.0f};


	void Process(std::span<float> out, float to)
	{
		if (now == 1.0f && to == 1.0f)
			return;
		const std::size_t frames = out.size() / kMixChannels;
		const float most = kPassStep * static_cast<float>(frames);
		const float change = std::clamp(to - now, -most, most);
		const float step = change / static_cast<float>(frames);
		for (std::size_t frame = 0; frame < frames; ++frame)
			for (std::size_t channel = 0; channel < kMixChannels; ++channel)
				out[frame * kMixChannels + channel] *= now + step * static_cast<float>(frame + 1);
		now = change == to - now ? to : now + change;
	}
};


// What the helmet the listener wears lets through of all that is outside it: how muffled, and how loud.
// Set on the main thread and read on the mix's.
struct Shell
{
	std::atomic<float> muffle{0.0f};
	std::atomic<float> gain{1.0f};
};


// What comes round the listener rather than from a sound, as the helmet lets it through: the rooms'
// rings, the echoes, what the walls give back and what the structure about them sounds with. With none
// worn it is as it was, to the bit. The mix thread's.
class ShellFilter
{
  public:
	explicit ShellFilter(const Shell &shell) : m_pShell{&shell}
	{
	}


	void Process(std::span<float> stereo)
	{
		const float muffle = m_pShell->muffle.load(std::memory_order_relaxed);
		const float gain = m_pShell->gain.load(std::memory_order_relaxed);

		// While nothing has come by there is nothing to ease.
		if (m_muffle.held == std::array<float, kMixChannels>{})
		{
			m_muffle.amount = muffle;
			m_passed.now = gain;
		}
		m_muffle.Process(stereo, stereo, muffle);
		m_passed.Process(stereo, gain);
	}

  private:
	const Shell *m_pShell;
	MuffleFilter m_muffle;
	PassedGain m_passed;
};
} // namespace Jettison::Audio
