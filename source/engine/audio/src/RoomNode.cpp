#include "RoomNode.h"

#include <algorithm>
#include <cmath>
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


// Not with MA_NODE_FLAG_ALLOW_NULL_INPUT: while nothing plays into a node that has it, miniaudio
// 0.11.26 reads its inputs every other buffer alone, and the start of a sound can be lost.
constinit const ma_node_vtable RoomNode::kTable{
    OnProcess, nullptr, static_cast<ma_uint8>(kRoomsHeard), 1, MA_NODE_FLAG_CONTINUOUS_PROCESSING};


void RoomNode::Release::operator()(RoomNode *pNode) const
{
	const std::unique_ptr<RoomNode> pOwned{pNode};
	ma_node_uninit(&pOwned->m_base, pOwned->m_pAllocation);
}


ma_result RoomNode::Make(
    ma_engine &engine, ma_node *pInto, ma_uint32 input, const Shell &shell, Handle &pMade)
{
	static_assert(std::is_standard_layout_v<RoomNode>, "miniaudio reads the node through its base");
	std::unique_ptr<RoomNode> pNode{new RoomNode{shell}};
	pNode->m_pAllocation = &engine.allocationCallbacks;
	std::array<ma_uint32, kRoomsHeard> inputChannels{};
	inputChannels.fill(kMixChannels);
	ma_node_config config = ma_node_config_init();
	config.vtable = &kTable;
	config.pInputChannels = inputChannels.data();
	config.pOutputChannels = &kMixChannels;
	config.initialState = ma_node_state_stopped;
	const ma_result result =
	    ma_node_init(ma_engine_get_node_graph(&engine), &config, pNode->m_pAllocation, &pNode->m_base);
	if (result != MA_SUCCESS)
		return result;
	pMade.reset(pNode.release());
	return ma_node_attach_output_bus(&pMade->m_base, 0, pInto, input);
}


bool RoomNode::Hear(std::span<const Wanted> rooms)
{
	rooms = rooms.first(std::min(rooms.size(), kRoomsHeard));
	const auto aim = [](Ring &ring, const Levels &levels)
	{
		for (std::size_t level = 0; level < levels.size(); ++level)
			ring.targets[level].store(levels[level], std::memory_order_relaxed);
	};
	for (Ring &ring : m_rings)
		if (!ring.held.load(std::memory_order_acquire))
			ring.room.clear();
	for (const Wanted &room : rooms)
	{
		const std::optional<std::size_t> had = RingOf(room.name, room.id);
		if (room.levels == Levels{} || (had && m_rings[*had].sound == room.sound))
			continue;

		// One whose sound is changed is heard as it was until there is a ring for it as it is.
		const auto free =
		    std::ranges::find_if(m_rings, [](const Ring &ring) { return ring.room.empty(); });
		if (free == m_rings.end())
			break;
		if (had)
			m_rings[*had].left = true;
		free->room = room.name;
		free->id = room.id;
		free->sound = room.sound;
		free->left = false;
		free->reverb.Tune(room.sound);

		// Heard at once, since it is silent until something rings in it.
		free->levels = room.levels;
		aim(*free, room.levels);
		free->held.store(true, std::memory_order_release);
	}
	bool any = false;
	for (Ring &ring : m_rings)
	{
		if (ring.room.empty())
			continue;
		const auto heard = std::ranges::find_if(
		    rooms, [&ring](const Wanted &room)
		    { return !ring.left && room.name == ring.room && room.id == ring.id; });
		aim(ring, heard != rooms.end() ? heard->levels : Levels{});
		any = true;
	}
	ma_node_set_state(&m_base, any ? ma_node_state_started : ma_node_state_stopped);
	return any;
}


std::optional<std::size_t> RoomNode::RingOf(std::string_view name, std::uint64_t id) const
{
	const auto ring = std::ranges::find_if(
	    m_rings, [&](const Ring &candidate)
	    { return !candidate.left && candidate.room == name && candidate.id == id; });
	if (ring == m_rings.end())
		return std::nullopt;
	return static_cast<std::size_t>(ring - m_rings.begin());
}


void RoomNode::OnProcess(
    ma_node *pNode, const float **ppIn, ma_uint32 *pFramesIn, float **ppOut, ma_uint32 *pFramesOut)
{
	// No input at all is silence, and the rooms ring on through it.
	const ma_uint32 frames = ppIn != nullptr ? std::min(*pFramesIn, *pFramesOut) : *pFramesOut;
	*pFramesIn = frames;
	*pFramesOut = frames;
	static_cast<RoomNode *>(pNode)->Process(ppIn, {ppOut[0], std::size_t{frames} * kMixChannels});
}


void RoomNode::Process(const float *const *ppIn, std::span<float> out)
{
	std::array<float, kBlockFrames * kMixChannels> rung;
	std::ranges::fill(out, 0.0f);
	for (std::size_t index = 0; index < m_rings.size(); ++index)
	{
		Ring &ring = m_rings[index];
		if (!ring.held.load(std::memory_order_acquire))
			continue;
		Levels targets;
		for (std::size_t level = 0; level < targets.size(); ++level)
			targets[level] = ring.targets[level].load(std::memory_order_relaxed);
		Levels &levels = ring.levels;
		for (std::size_t from = 0; from < out.size(); from += rung.size())
		{
			const std::span<float> block = out.subspan(from, std::min(rung.size(), out.size() - from));
			const std::span<float> into = std::span{rung}.first(block.size());
			ring.reverb.Process({ppIn[index] + from, block.size()}, into);
			for (std::size_t at = 0; at < block.size(); at += kMixChannels)
			{
				for (std::size_t level = 0; level < levels.size(); ++level)
					levels[level] = std::clamp(
					    targets[level], levels[level] - kEaseStep, levels[level] + kEaseStep);
				block[at] += into[at] * levels[0] + into[at + 1] * levels[1];
				block[at + 1] += into[at] * levels[2] + into[at + 1] * levels[3];
			}
		}
		if (levels == Levels{} && targets == Levels{})
			ring.held.store(false, std::memory_order_release);
	}
	m_shell.Process(out);
}
} // namespace Jettison::Audio
