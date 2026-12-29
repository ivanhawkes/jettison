#pragma once

#include <miniaudio.h>

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <vector>

#include <jettison/acoustics/Modes.h>
#include <jettison/audio/AudioSystem.h>

#include "MuffleFilter.h"

namespace Jettison::Audio
{
// What the structure about the listener sounds with, or the helmet they wear: miniaudio's node, through
// its base, the first member. Every sound that is fixed to the one, or is within the other, writes
// itself into the node's line as it is mixed, before the node is read; and what the thing's own pitches
// make of them all goes out the same to both sides. Nothing plays into the node. It is one thing's
// until that has faded out, and only then another's, or the same one's with other pitches, so that none
// is altered as it rings.
class ModesNode
{
  public:
	// What is to be heard, and what tells it from another.
	struct Wanted
	{
		std::uint64_t id{0};
		float below{0.0f};
		std::span<const Acoustics::Mode> modes;
		float gain{0.0f};
	};

	struct Release
	{
		void operator()(ModesNode *pNode) const;
	};
	using Handle = std::unique_ptr<ModesNode, Release>;

	// Playing into the node given, by its input of that index, and stopped. It is to be read after
	// every sound, and so attached there before them. With a shell, it is heard through that.
	static ma_result Make(
	    ma_engine &engine, ma_node *pInto, ma_uint32 input, const Shell *pShell, Handle &pMade);

	// The main thread's, once a frame: what is to be heard, or nothing. Returns whether the node is
	// that one's now, and so takes what is fixed to it; one that comes while another fades waits. With
	// none the node is stopped, and costs the mix nothing.
	bool Hear(const std::optional<Wanted> &wanted);

	// The mix thread's: adds a sound from that frame of the engine's on. Nothing while the node is
	// nobody's.
	void Add(std::uint64_t frame, std::span<const float> stereo, float fromGain, float toGain);

  private:
	// More than are mixed at once, which miniaudio has at 480.
	static constexpr std::size_t kLineFrames = std::size_t{1} << 12;

	ModesNode(ma_engine &engine, const Shell *pShell) : m_pEngine{&engine}
	{
		if (pShell != nullptr)
			m_shell.emplace(*pShell);
	}

	static void OnProcess(
	    ma_node *pNode, const float **ppIn, ma_uint32 *pFramesIn, float **ppOut, ma_uint32 *pFramesOut);

	void Process(std::span<float> out);

	static const ma_node_vtable kTable;

	ma_node_base m_base{};
	ma_engine *m_pEngine;

	// Whose the rest is: the mix thread's while held, the main thread's while not. The main thread
	// takes it for what is to be heard, and the mix lets it go, faded out.
	std::atomic<bool> m_held{false};
	std::atomic<float> m_target{0.0f};
	Acoustics::Modes m_modes;
	std::array<float, kLineFrames> m_line{};

	// How far the line is written to, whether anything rings yet, and how loud it is heard now.
	std::uint64_t m_until{0};
	bool m_rings{false};
	float m_gain{0.0f};
	std::uint64_t m_next{0};
	std::optional<ShellFilter> m_shell;

	// The main thread's: whose it is, and what it was tuned to.
	std::uint64_t m_id{0};
	float m_below{0.0f};
	std::vector<Acoustics::Mode> m_tuned;
};
} // namespace Jettison::Audio
