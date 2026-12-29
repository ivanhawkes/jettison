#pragma once

#include <miniaudio.h>

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>

#include <jettison/acoustics/Reflections.h>
#include <jettison/audio/AudioSystem.h>

#include "MuffleFilter.h"

namespace Jettison::Audio
{
// What the listener's walls give back of the loudest sounds: miniaudio's node, through its base, the
// first member. Each sound has a voice, into which it writes itself as it is mixed, before the node is
// read; and one that is over, or has lost its place, leaves its voice to give back what is still on its
// way, which is why there are more of them than sounds. Nothing plays into the node.
class ReflectionNode
{
  public:
	using Each = Acoustics::Reflections::Each;

	struct Release
	{
		void operator()(ReflectionNode *pNode) const;
	};
	using Handle = std::unique_ptr<ReflectionNode, Release>;

	// Playing into the node given, by its input of that index, and stopped. It is to be read after
	// every sound, and so attached there before them. All of it is heard through the shell.
	static ma_result Make(
	    ma_engine &engine, ma_node *pInto, ma_uint32 input, const Shell &shell, Handle &pMade);

	// The main thread's: a voice that nothing sounds in, kept for whoever asks until Leave; none while
	// each still does.
	std::optional<std::size_t> Take();

	// The main thread's: what comes back of a voice's sound, at once as it is the first said of it.
	void Aim(std::size_t voice, const Each &aims);

	// The main thread's, once its sound is told to write no more.
	void Leave(std::size_t voice);

	// The main thread's, once a frame: stops the node while no voice sounds, when it costs the mix
	// nothing.
	void Settle();

	// The mix thread's: adds a sound to its voice from that frame of the engine's on.
	void Add(
	    std::size_t voice, std::uint64_t frame, std::span<const float> stereo, float fromGain,
	    float toGain);

	// The frame the engine's buffer begins at.
	std::uint64_t Now() const
	{
		return ma_engine_get_time_in_pcm_frames(m_pEngine);
	}

  private:
	static constexpr std::size_t kVoices = kMostReflected + kMostReflected / 2;

	// More than are mixed at once, which miniaudio has at 480.
	static constexpr std::size_t kLineFrames = std::size_t{1} << 12;

	// Of a Reflection, as the main thread says it.
	static constexpr std::size_t kNumbers = 3 + kMixChannels;

	struct Voice
	{
		// Whose the rest is: the mix thread's while held, the main thread's while not. The main thread
		// takes it for a sound, and the mix lets it go, once it was left and is silent.
		std::atomic<bool> held{false};
		std::atomic<bool> left{false};
		std::array<std::array<std::atomic<float>, kNumbers>, Acoustics::Reflections::kCount> aims{};
		Acoustics::Reflections reflections;
		std::array<float, kLineFrames> line{};

		// Frames mixed since it was left, none for not yet.
		std::optional<std::size_t> since;

		// The main thread's.
		bool taken{false};
	};

	ReflectionNode(ma_engine &engine, const Shell &shell) : m_pEngine{&engine}, m_shell{shell}
	{
	}

	static void OnProcess(
	    ma_node *pNode, const float **ppIn, ma_uint32 *pFramesIn, float **ppOut, ma_uint32 *pFramesOut);

	void Process(std::span<float> out);

	static const ma_node_vtable kTable;

	ma_node_base m_base{};
	ma_engine *m_pEngine;
	std::array<Voice, kVoices> m_voices;
	std::uint64_t m_next{0};
	ShellFilter m_shell;
};
} // namespace Jettison::Audio
