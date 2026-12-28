#pragma once

#include <miniaudio.h>

#include <array>
#include <atomic>
#include <cstdint>
#include <memory>
#include <span>
#include <string>

#include <jettison/acoustics/Reverb.h>
#include <jettison/audio/AudioSystem.h>


namespace Jettison::Audio
{
// The rooms heard: miniaudio's node, through its base, the first member. What every sound sends to the
// room comes in, and the ring of each room goes out, by how much of the room is heard. A reverb is one
// room's until it is silent, and only then another's, so none is ever altered as it rings.
class RoomNode
{
  public:
	struct Release
	{
		void operator()(RoomNode *pNode) const;
	};
	using Handle = std::unique_ptr<RoomNode, Release>;

	// Playing into the node given, and stopped: it reads nothing of what plays into it until Hear.
	static ma_result Make(ma_engine &engine, ma_node *pInto, Handle &pMade);

	// The main thread's, once a frame: the rooms heard, the most first, of which the first kRoomsHeard
	// are, all as loud as the volume says. One that finds both reverbs still ringing for others waits
	// for one to fade. Returns whether any room is heard or still fades: with none the node is stopped,
	// and costs the mix nothing.
	bool Hear(std::span<const HeardRoom> rooms, float volume);

  private:
	RoomNode() = default;

	static void OnProcess(
	    ma_node *pNode, const float **ppIn, ma_uint32 *pFramesIn, float **ppOut, ma_uint32 *pFramesOut);

	void Process(const float *pIn, std::span<float> out);

	struct Ring
	{
		// Whose the rest is: the mix thread's while held, the main thread's while not. The main thread
		// takes it for a room, and the mix lets it go, faded out.
		std::atomic<bool> held{false};
		std::atomic<float> target{0.0f};
		Acoustics::Reverb reverb;

		// How much of it is heard now.
		float gain{0.0f};

		// The main thread's: the room it is for, empty for none.
		std::string room;
	};

	static const ma_node_vtable kTable;

	ma_node_base m_base{};
	const ma_allocation_callbacks *m_pAllocation{nullptr};
	std::array<Ring, kRoomsHeard> m_rings;
};
} // namespace Jettison::Audio
