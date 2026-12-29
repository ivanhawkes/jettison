#pragma once

#include <miniaudio.h>

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <vector>

#include <jettison/acoustics/Air.h>
#include <jettison/audio/AudioSystem.h>

#include "MuffleFilter.h"
#include <jettison/audio/Echoes.h>

namespace Jettison::Audio
{
// The echoes heard: miniaudio's node, through its base, the first member. Each is a line, mono, into
// which every sound that comes back from there writes itself ahead, by how much later it is heard so;
// what the line holds for now goes out from the echo's side, through the air it has come by. Nothing
// plays into the node: the sounds write on the mix thread, in any order beside it, being ahead.
class EchoNode
{
  public:
	// Longer than the farthest echo takes, in the slowest air, with a buffer over.
	static constexpr std::size_t kLineFrames = std::size_t{1} << 17;

	// Further ahead than any buffer is long.
	static constexpr std::uint32_t kLeastDelay = kMixRate / 40;
	static constexpr std::uint32_t kMostDelay = kLineFrames - kMixRate / 4;

	struct Release
	{
		void operator()(EchoNode *pNode) const;
	};
	using Handle = std::unique_ptr<EchoNode, Release>;

	// Playing into the node given, by its input of that index, and stopped. The air is read as it
	// mixes, and all of it is heard through the shell.
	static ma_result Make(
	    ma_engine &engine, ma_node *pInto, ma_uint32 input,
	    const std::atomic<const Acoustics::AirLosses *> &air, const Shell &shell, Handle &pMade);

	// The main thread's: how loud an echo is in the left and in the right, and how many metres it
	// comes.
	void Aim(std::size_t echo, float left, float right, float metres);

	// The main thread's: stopped, as it is made, it costs the mix nothing.
	void Run(bool runs);

	// The mix thread's: adds what stereo holds, on the mean of its channels, to an echo from that
	// frame of the engine's on, its gain going evenly from one to the other.
	void Add(
	    std::size_t echo, std::uint64_t frame, std::span<const float> stereo, float fromGain,
	    float toGain);

	// The frame the engine's buffer begins at.
	std::uint64_t Now() const
	{
		return ma_engine_get_time_in_pcm_frames(m_pEngine);
	}

  private:
	struct Line
	{
		std::vector<float> samples = std::vector<float>(kLineFrames);
		std::atomic<float> left{0.0f};
		std::atomic<float> right{0.0f};
		std::atomic<float> metres{0.0f};

		// The mix thread's: how far it is written to, and how loud it is in each now.
		std::uint64_t until{0};
		std::array<float, kMixChannels> levels{};
		Acoustics::AirFilter air;
	};

	EchoNode(
	    ma_engine &engine, const std::atomic<const Acoustics::AirLosses *> &air, const Shell &shell)
	    : m_pEngine{&engine}, m_pAir{&air}, m_shell{shell}
	{
	}

	static void OnProcess(
	    ma_node *pNode, const float **ppIn, ma_uint32 *pFramesIn, float **ppOut, ma_uint32 *pFramesOut);

	void Process(std::span<float> out);

	static const ma_node_vtable kTable;

	ma_node_base m_base{};
	ma_engine *m_pEngine;
	const std::atomic<const Acoustics::AirLosses *> *m_pAir;
	std::array<Line, kEchoesHeard> m_lines;
	std::uint64_t m_next{0};
	ShellFilter m_shell;
};
} // namespace Jettison::Audio
