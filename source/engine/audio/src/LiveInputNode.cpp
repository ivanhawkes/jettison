#include "LiveInputNode.h"

#include <algorithm>
#include <type_traits>
#include <utility>

namespace Jettison::Audio
{
namespace
{
// How long it takes from silence to as loud as it came, or back, as a bus does.
constexpr float kVolumeEaseSeconds = 0.05f;
constexpr float kVolumeStep = 1.0f / (kVolumeEaseSeconds * static_cast<float>(kMixRate));
} // namespace


constinit const ma_node_vtable LiveInputNode::kTable{OnProcess, nullptr, 0, 1, 0};


void LiveInputNode::Release::operator()(LiveInputNode *pNode) const
{
	const std::unique_ptr<LiveInputNode> pOwned{pNode};
	ma_node_uninit(&pOwned->m_base, pOwned->m_pAllocation);
	for (const std::unique_ptr<JackClient::Port> &pPort : pOwned->m_ports)
		pOwned->m_pJack->Close(*pPort);
}


ma_result LiveInputNode::Make(
    ma_engine &engine, std::span<const LiveChannel> channels, std::shared_ptr<LiveListener> pListener,
    const std::atomic<float> &volume, JackClient *pJack, ma_node *pInto, Handle &pMade)
{
	static_assert(
	    std::is_standard_layout_v<LiveInputNode>, "miniaudio reads the node through its base");
	std::unique_ptr<LiveInputNode> pNode{
	    new LiveInputNode(channels, std::move(pListener), volume, pJack)};
	pNode->m_pAllocation = &engine.allocationCallbacks;
	ma_node_config config = ma_node_config_init();
	config.vtable = &kTable;
	config.pOutputChannels = &kMixChannels;
	const ma_result result =
	    ma_node_init(ma_engine_get_node_graph(&engine), &config, pNode->m_pAllocation, &pNode->m_base);
	if (result != MA_SUCCESS)
		return result;
	pMade.reset(pNode.release());

	// Asked for once nothing can fail before Release, which gives them back.
	if (pJack != nullptr)
		for (const LiveChannel &channel : channels)
			pMade->m_ports.push_back(pJack->Open(channel.port));
	return ma_node_attach_output_bus(&pMade->m_base, 0, pInto, 0);
}


LiveInputNode::LiveInputNode(
    std::span<const LiveChannel> channels, std::shared_ptr<LiveListener> pListener,
    const std::atomic<float> &volume, JackClient *pJack)
    : m_pListener{std::move(pListener)}, m_pVolume{&volume}, m_pJack{pJack},
      m_in(channels.size() * kMostFrames), m_treated(channels.size() * kMostFrames),
      m_heard(channels.size()), m_changed(channels.size()), m_caught(channels.size())
{
	for (const LiveChannel &channel : channels)
	{
		const float side = std::clamp(channel.side, -1.0f, 1.0f);
		m_sides.push_back({std::min(1.0f - side, 1.0f), std::min(1.0f + side, 1.0f)});
	}
}


void LiveInputNode::Feed(std::span<const float> interleaved)
{
	m_fed.erase(m_fed.begin(), m_fed.begin() + static_cast<std::ptrdiff_t>(m_fedAt));
	m_fedAt = 0;
	m_fed.insert(m_fed.end(), interleaved.begin(), interleaved.end());
}


void LiveInputNode::TakeJack(const JackClient::Block &block, std::size_t from, std::size_t frames)
{
	const Clock::time_point at =
	    block.at + std::chrono::duration_cast<Clock::duration>(
	                   std::chrono::duration<double>{static_cast<double>(from) / kMixRate});
	for (std::size_t channel = 0; channel < m_ports.size(); ++channel)
	{
		const std::span<const float> samples = JackClient::Read(*m_ports[channel], block.left.size());

		// m_in is silence by JACK.
		m_heard[channel] = samples.empty() ? std::span<const float>{Channel(m_in, channel, frames)}
		                                   : samples.subspan(from, frames);
		m_caught[channel] = at - m_ports[channel]->Delay();
	}
	Give(frames);
}


void LiveInputNode::TakeFed(Clock::time_point at, std::size_t frames)
{
	const std::size_t channels = m_heard.size();
	for (std::size_t channel = 0; channel < channels; ++channel)
	{
		const std::span<float> samples = Channel(m_in, channel, frames);
		for (std::size_t frame = 0; frame < frames; ++frame)
		{
			const std::size_t sample = m_fedAt + frame * channels + channel;
			samples[frame] = sample < m_fed.size() ? m_fed[sample] : 0.0f;
		}
		m_heard[channel] = samples;
		m_caught[channel] = at;
	}
	m_fedAt = std::min(m_fedAt + frames * channels, m_fed.size());
	Give(frames);
}


void LiveInputNode::Give(std::size_t frames)
{
	if (m_pListener)
		m_pListener->Hear({m_heard, m_caught});
	for (std::size_t channel = 0; channel < m_heard.size(); ++channel)
	{
		m_changed[channel] = Channel(m_treated, channel, frames);
		std::ranges::copy(m_heard[channel], m_changed[channel].begin());
	}
	if (m_pListener)
		m_pListener->Treat(m_changed);

	const float volume = m_pVolume->load(std::memory_order_relaxed);
	for (std::size_t frame = 0; frame < frames; ++frame)
	{
		m_gain = std::clamp(volume, m_gain - kVolumeStep, m_gain + kVolumeStep);
		Sides sum;
		for (std::size_t channel = 0; channel < m_changed.size(); ++channel)
		{
			sum.left += m_changed[channel][frame] * m_sides[channel].left;
			sum.right += m_changed[channel][frame] * m_sides[channel].right;
		}
		m_mixed[frame * kMixChannels] = sum.left * m_gain;
		m_mixed[frame * kMixChannels + 1] = sum.right * m_gain;
	}
	m_frames = frames;
	m_read = 0;
}


void LiveInputNode::OnProcess(
    ma_node *pNode, const float ** /*in*/, ma_uint32 * /*framesIn*/, float **ppOut,
    ma_uint32 *pFramesOut)
{
	// The mixer may read a block in parts, and one that nothing was taken for is silent.
	auto &self = *static_cast<LiveInputNode *>(pNode);
	const std::size_t wanted = *pFramesOut;
	const std::size_t frames = std::min(wanted, self.m_frames - self.m_read);
	float *pOut =
	    std::copy_n(self.m_mixed.data() + self.m_read * kMixChannels, frames * kMixChannels, ppOut[0]);
	std::fill_n(pOut, (wanted - frames) * kMixChannels, 0.0f);
	self.m_read += frames;
}
} // namespace Jettison::Audio
