#include "EchoNode.h"

#include <algorithm>
#include <type_traits>

namespace Jettison::Audio
{
namespace
{
// How long an echo takes to go from one side wholly to the other as the listener turns.
constexpr std::uint32_t kTurnMilliseconds = 50;
constexpr float kTurnStep = 1000.0f / (kMixRate * kTurnMilliseconds);

// Frames worked on at a time.
constexpr std::size_t kBlockFrames = 128;
} // namespace


constinit const ma_node_vtable EchoNode::kTable{OnProcess, nullptr, 0, 1, 0};


void EchoNode::Release::operator()(EchoNode *pNode) const
{
	const std::unique_ptr<EchoNode> pOwned{pNode};
	ma_node_uninit(&pOwned->m_base, &pOwned->m_pEngine->allocationCallbacks);
}


ma_result EchoNode::Make(
    ma_engine &engine, ma_node *pInto, ma_uint32 input,
    const std::atomic<const Acoustics::AirLosses *> &air, Handle &pMade)
{
	static_assert(std::is_standard_layout_v<EchoNode>, "miniaudio reads the node through its base");
	std::unique_ptr<EchoNode> pNode{new EchoNode{engine, air}};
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


void EchoNode::Aim(std::size_t echo, float left, float right, float metres)
{
	Line &line = m_lines[echo];
	line.left.store(left, std::memory_order_relaxed);
	line.right.store(right, std::memory_order_relaxed);
	line.metres.store(metres, std::memory_order_relaxed);
}


void EchoNode::Run(bool runs)
{
	ma_node_set_state(&m_base, runs ? ma_node_state_started : ma_node_state_stopped);
}


void EchoNode::Add(
    std::size_t echo, std::uint64_t frame, std::span<const float> stereo, float fromGain, float toGain)
{
	Line &line = m_lines[echo];
	const std::size_t frames = stereo.size() / kMixChannels;
	const float step = (toGain - fromGain) / static_cast<float>(frames);
	std::size_t done = 0;
	while (done < frames)
	{
		// As far as the line goes before it begins again.
		const std::size_t at = (frame + done) % kLineFrames;
		const std::size_t run = std::min(frames - done, kLineFrames - at);
		float *pLine = &line.samples[at];
		const float *pIn = &stereo[done * kMixChannels];
		const float gain = 0.5f * (fromGain + step * static_cast<float>(done));
		for (std::size_t each = 0; each < run; ++each)
			pLine[each] += (pIn[2 * each] + pIn[2 * each + 1]) *
			               (gain + 0.5f * step * static_cast<float>(static_cast<std::int32_t>(each)));
		done += run;
	}
	line.until = std::max(line.until, frame + frames);
}


void EchoNode::OnProcess(
    ma_node *pNode, const float ** /*ppIn*/, ma_uint32 * /*pFramesIn*/, float **ppOut,
    ma_uint32 *pFramesOut)
{
	static_cast<EchoNode *>(pNode)->Process({ppOut[0], std::size_t{*pFramesOut} * kMixChannels});
}


void EchoNode::Process(std::span<float> out)
{
	// On from the last, unless the engine has gone on without the node.
	const std::uint64_t begin = std::max(m_next, Now());
	const std::uint64_t frames = out.size() / kMixChannels;
	m_next = begin + frames;
	std::ranges::fill(out, 0.0f);
	const Acoustics::AirLosses *pLosses = m_pAir->load(std::memory_order_acquire);
	for (Line &line : m_lines)
	{
		if (begin >= line.until)
			continue;
		const std::array<float, kMixChannels> to{
		    line.left.load(std::memory_order_relaxed), line.right.load(std::memory_order_relaxed)};
		const float metres = line.metres.load(std::memory_order_relaxed);
		std::array<float, kBlockFrames * kMixChannels> placed;
		for (std::size_t from = 0; from < frames;)
		{
			const std::size_t at = (begin + from) % kLineFrames;
			const std::size_t run = std::min({kBlockFrames, frames - from, kLineFrames - at});
			const std::span<float> held = std::span{line.samples}.subspan(at, run);
			for (std::size_t channel = 0; channel < kMixChannels; ++channel)
			{
				const float most = kTurnStep * static_cast<float>(run);
				const float before = line.levels[channel];
				line.levels[channel] = std::clamp(to[channel], before - most, before + most);
				const float step = (line.levels[channel] - before) / static_cast<float>(run);
				for (std::size_t each = 0; each < run; ++each)
					placed[kMixChannels * each + channel] =
					    held[each] *
					    (before + step * static_cast<float>(static_cast<std::int32_t>(each)));
			}
			std::ranges::fill(held, 0.0f);
			const std::span<float> stereo = std::span{placed}.first(run * kMixChannels);
			line.air.Process(stereo, stereo, pLosses, metres);
			for (std::size_t each = 0; each < stereo.size(); ++each)
				out[from * kMixChannels + each] += stereo[each];
			from += run;
		}
	}
}
} // namespace Jettison::Audio
