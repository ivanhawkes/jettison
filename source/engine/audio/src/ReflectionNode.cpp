#include "ReflectionNode.h"

#include <algorithm>
#include <type_traits>

#include "Line.h"

namespace Jettison::Audio
{
namespace
{
// How long a sound may still write in the voice it was told to leave: twice what it takes to ease out.
constexpr std::size_t kLeaveFrames = kMixRate / 50;
} // namespace


constinit const ma_node_vtable ReflectionNode::kTable{OnProcess, nullptr, 0, 1, 0};


void ReflectionNode::Release::operator()(ReflectionNode *pNode) const
{
	const std::unique_ptr<ReflectionNode> pOwned{pNode};
	ma_node_uninit(&pOwned->m_base, &pOwned->m_pEngine->allocationCallbacks);
}


ma_result ReflectionNode::Make(
    ma_engine &engine, ma_node *pInto, ma_uint32 input, const Shell &shell, Handle &pMade)
{
	static_assert(
	    std::is_standard_layout_v<ReflectionNode>, "miniaudio reads the node through its base");
	std::unique_ptr<ReflectionNode> pNode{new ReflectionNode{engine, shell}};
	ma_node_config config = ma_node_config_init();
	config.vtable = &kTable;
	config.pOutputChannels = &kMixChannels;
	config.initialState = ma_node_state_stopped;
	const ma_result result = ma_node_init(
	    ma_engine_get_node_graph(&engine), &config, &engine.allocationCallbacks, &pNode->m_base);
	if (result != MA_SUCCESS)
		return result;
	pMade.reset(pNode.release());
	return ma_node_attach_output_bus(&pMade->m_base, 0, pInto, input);
}


std::optional<std::size_t> ReflectionNode::Take()
{
	const auto free = std::ranges::find_if(
	    m_voices,
	    [](const Voice &voice) { return !voice.taken && !voice.held.load(std::memory_order_acquire); });
	if (free == m_voices.end())
		return std::nullopt;
	free->taken = true;
	return static_cast<std::size_t>(free - m_voices.begin());
}


void ReflectionNode::Aim(std::size_t index, const Each &aims)
{
	Voice &voice = m_voices[index];
	for (std::size_t wall = 0; wall < aims.size(); ++wall)
	{
		const Acoustics::Reflection &aim = aims[wall];
		const std::array<float, kNumbers> numbers{
		    aim.delay, aim.sides[0], aim.sides[1], aim.low, aim.high};
		for (std::size_t number = 0; number < numbers.size(); ++number)
			voice.aims[wall][number].store(numbers[number], std::memory_order_relaxed);
	}
	if (voice.held.load(std::memory_order_acquire))
		return;
	voice.reflections.Begin(aims);
	voice.line.fill(0.0f);
	voice.since.reset();
	voice.left.store(false, std::memory_order_relaxed);
	voice.held.store(true, std::memory_order_release);
	ma_node_set_state(&m_base, ma_node_state_started);
}


void ReflectionNode::Leave(std::size_t voice)
{
	m_voices[voice].taken = false;
	m_voices[voice].left.store(true, std::memory_order_release);
}


void ReflectionNode::Settle()
{
	if (std::ranges::none_of(
	        m_voices, [](const Voice &voice) { return voice.held.load(std::memory_order_acquire); }))
		ma_node_set_state(&m_base, ma_node_state_stopped);
}


void ReflectionNode::Add(
    std::size_t voice, std::uint64_t frame, std::span<const float> stereo, float fromGain, float toGain)
{
	AddMean(m_voices[voice].line, frame, stereo, fromGain, toGain);
}


void ReflectionNode::OnProcess(
    ma_node *pNode, const float ** /*ppIn*/, ma_uint32 * /*pFramesIn*/, float **ppOut,
    ma_uint32 *pFramesOut)
{
	static_cast<ReflectionNode *>(pNode)->Process({ppOut[0], std::size_t{*pFramesOut} * kMixChannels});
}


void ReflectionNode::Process(std::span<float> out)
{
	// On from the last, unless the engine has gone on without the node.
	const std::uint64_t begin = std::max(m_next, Now());
	const std::size_t frames = out.size() / kMixChannels;
	m_next = begin + frames;
	std::ranges::fill(out, 0.0f);
	for (Voice &voice : m_voices)
	{
		if (!voice.held.load(std::memory_order_acquire))
			continue;
		const bool left = voice.left.load(std::memory_order_acquire);
		Each aims;
		for (std::size_t wall = 0; wall < aims.size(); ++wall)
		{
			std::array<float, kNumbers> numbers;
			for (std::size_t number = 0; number < numbers.size(); ++number)
				numbers[number] = voice.aims[wall][number].load(std::memory_order_relaxed);
			aims[wall] = {numbers[0], {numbers[1], numbers[2]}, numbers[3], numbers[4]};
		}
		for (std::size_t from = 0; from < frames;)
		{
			const std::size_t at = (begin + from) % kLineFrames;
			const std::size_t run = std::min(frames - from, kLineFrames - at);
			const std::span<float> written = std::span{voice.line}.subspan(at, run);
			voice.reflections.Process(
			    written, out.subspan(from * kMixChannels, run * kMixChannels), aims);
			std::ranges::fill(written, 0.0f);
			from += run;
		}
		if (!left)
			continue;
		voice.since = voice.since ? *voice.since + frames : 0;
		if (*voice.since >= kLeaveFrames + voice.reflections.Longest())
			voice.held.store(false, std::memory_order_release);
	}
	m_shell.Process(out);
}
} // namespace Jettison::Audio
