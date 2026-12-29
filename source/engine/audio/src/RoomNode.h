#pragma once

#include <miniaudio.h>

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>

#include <jettison/acoustics/Reverb.h>
#include <jettison/audio/AudioSystem.h>

#include "MuffleFilter.h"


namespace Jettison::Audio
{
// The rooms heard: miniaudio's node, through its base, the first member. It has kRoomsHeard rings, each
// with an input of its own, for what the sounds in its room send, and all of them go out together. A
// ring is one room's until it is silent, and only then another's, so none is ever altered as it rings:
// a room whose sound is changed has another ring from then on, and the one it had fades.
class RoomNode
{
  public:
	// What of a ring's left and right goes to the left, and then what of them to the right.
	using Levels = std::array<float, std::size_t{kMixChannels} * kMixChannels>;

	// A room to be heard, told from others by its name and id.
	struct Wanted
	{
		std::string_view name;
		std::uint64_t id{0};
		Acoustics::RoomSound sound;
		Levels levels{};
	};

	struct Release
	{
		void operator()(RoomNode *pNode) const;
	};
	using Handle = std::unique_ptr<RoomNode, Release>;

	// Playing into the node given, by its input of that index, and stopped: it reads nothing of what
	// plays into it until Hear. All of it is heard through the shell.
	static ma_result Make(
	    ma_engine &engine, ma_node *pInto, ma_uint32 input, const Shell &shell, Handle &pMade);

	// The main thread's, once a frame: the rooms to be heard, the most first, of which the first
	// kRoomsHeard are. One that finds every ring still ringing for another waits for one to fade.
	// Returns whether any room is heard or still fades: with none the node is stopped, and costs the
	// mix nothing.
	bool Hear(std::span<const Wanted> rooms);

	// The ring, and so the input, that is a room's now; none while it waits.
	std::optional<std::size_t> RingOf(std::string_view name, std::uint64_t id) const;

  private:
	explicit RoomNode(const Shell &shell) : m_shell{shell}
	{
	}

	static void OnProcess(
	    ma_node *pNode, const float **ppIn, ma_uint32 *pFramesIn, float **ppOut, ma_uint32 *pFramesOut);

	void Process(const float *const *ppIn, std::span<float> out);

	struct Ring
	{
		// Whose the rest is: the mix thread's while held, the main thread's while not. The main thread
		// takes it for a room, and the mix lets it go, faded out.
		std::atomic<bool> held{false};
		std::array<std::atomic<float>, std::tuple_size_v<Levels>> targets{};
		Acoustics::Reverb reverb;

		// What of it is heard now.
		Levels levels{};

		// The main thread's: the room it is for, an empty name for none; how it was set up; and whether
		// the room has another since.
		std::string room;
		std::uint64_t id{0};
		Acoustics::RoomSound sound;
		bool left{false};
	};

	static const ma_node_vtable kTable;

	ma_node_base m_base{};
	const ma_allocation_callbacks *m_pAllocation{nullptr};
	std::array<Ring, kRoomsHeard> m_rings;
	ShellFilter m_shell;
};
} // namespace Jettison::Audio
