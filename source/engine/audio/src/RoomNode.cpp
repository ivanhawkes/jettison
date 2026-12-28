#include "RoomNode.h"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <type_traits>

namespace Jettison::Audio
{
namespace
{
// How long a room takes to be heard in full or not at all where the listener's place steps, by a cut or
// a teleport: too short to be heard as the old room's ring carried over, and long enough not to click.
constexpr std::uint32_t kEaseMilliseconds = 50;
constexpr float kEaseStep = 1000.0f / (kMixRate * kEaseMilliseconds);

// Frames rung at a time.
constexpr std::size_t kBlockFrames = 128;
} // namespace


constinit const ma_node_vtable RoomNode::kTable{
    OnProcess, nullptr, 1, 1, MA_NODE_FLAG_CONTINUOUS_PROCESSING | MA_NODE_FLAG_ALLOW_NULL_INPUT};


void RoomNode::Release::operator()(RoomNode *pNode) const
{
	const std::unique_ptr<RoomNode> pOwned{pNode};
	ma_node_uninit(&pOwned->m_base, pOwned->m_pAllocation);
}


ma_result RoomNode::Make(ma_engine &engine, ma_node *pInto, Handle &pMade)
{
	static_assert(std::is_standard_layout_v<RoomNode>, "miniaudio reads the node through its base");
	std::unique_ptr<RoomNode> pNode{new RoomNode};
	pNode->m_pAllocation = &engine.allocationCallbacks;
	ma_node_config config = ma_node_config_init();
	config.vtable = &kTable;
	config.pInputChannels = &kMixChannels;
	config.pOutputChannels = &kMixChannels;
	config.initialState = ma_node_state_stopped;
	const ma_result result =
	    ma_node_init(ma_engine_get_node_graph(&engine), &config, pNode->m_pAllocation, &pNode->m_base);
	if (result != MA_SUCCESS)
		return result;
	pMade.reset(pNode.release());
	return ma_node_attach_output_bus(&pMade->m_base, 0, pInto, 0);
}


bool RoomNode::Hear(std::span<const HeardRoom> rooms, float volume)
{
	rooms = rooms.first(std::min(rooms.size(), kRoomsHeard));

	// By a quarter of a wave, so two rooms that share the listener are as loud together as either.
	const auto gainOf = [volume](const HeardRoom &room)
	{
		return volume * std::sin(std::clamp(room.share, 0.0f, 1.0f) * std::numbers::pi_v<float> / 2.0f);
	};
	const auto ringOf = [this](std::string_view name)
	{
		return std::ranges::find(
		    m_rings, name, [](const Ring &ring) { return std::string_view{ring.room}; });
	};
	bool any = false;
	for (Ring &ring : m_rings)
	{
		if (!ring.held.load(std::memory_order_acquire))
			ring.room.clear();
		if (ring.room.empty())
			continue;
		const auto heard = std::ranges::find(rooms, ring.room, &HeardRoom::name);
		ring.target.store(heard != rooms.end() ? gainOf(*heard) : 0.0f, std::memory_order_relaxed);
		any = true;
	}
	for (const HeardRoom &room : rooms)
	{
		if (!(gainOf(room) > 0.0f) || ringOf(room.name) != m_rings.end())
			continue;
		const auto free = ringOf({});
		if (free == m_rings.end())
			break;
		free->room = room.name;
		free->reverb.Tune(room.sound);

		// Heard at once, since it is silent until something rings in it.
		free->gain = gainOf(room);
		free->target.store(free->gain, std::memory_order_relaxed);
		free->held.store(true, std::memory_order_release);
		any = true;
	}
	ma_node_set_state(&m_base, any ? ma_node_state_started : ma_node_state_stopped);
	return any;
}


void RoomNode::OnProcess(
    ma_node *pNode, const float **ppIn, ma_uint32 *pFramesIn, float **ppOut, ma_uint32 *pFramesOut)
{
	// No input at all is silence, and the rooms ring on through it.
	const ma_uint32 frames = ppIn != nullptr ? std::min(*pFramesIn, *pFramesOut) : *pFramesOut;
	*pFramesIn = frames;
	*pFramesOut = frames;
	static_cast<RoomNode *>(pNode)->Process(
	    ppIn != nullptr ? ppIn[0] : nullptr, {ppOut[0], std::size_t{frames} * kMixChannels});
}


void RoomNode::Process(const float *pIn, std::span<float> out)
{
	static constexpr std::array<float, kBlockFrames * kMixChannels> kNothing{};
	std::array<float, kBlockFrames * kMixChannels> rung;
	std::ranges::fill(out, 0.0f);
	for (Ring &ring : m_rings)
	{
		if (!ring.held.load(std::memory_order_acquire))
			continue;
		const float target = ring.target.load(std::memory_order_relaxed);
		for (std::size_t from = 0; from < out.size(); from += rung.size())
		{
			const std::span<float> block = out.subspan(from, std::min(rung.size(), out.size() - from));
			const std::span<float> into = std::span{rung}.first(block.size());
			ring.reverb.Process({pIn != nullptr ? pIn + from : kNothing.data(), block.size()}, into);
			for (std::size_t at = 0; at < block.size(); at += kMixChannels)
			{
				ring.gain = std::clamp(target, ring.gain - kEaseStep, ring.gain + kEaseStep);
				block[at] += into[at] * ring.gain;
				block[at + 1] += into[at + 1] * ring.gain;
			}
		}
		if (ring.gain == 0.0f && target == 0.0f)
			ring.held.store(false, std::memory_order_release);
	}
}
} // namespace Jettison::Audio
