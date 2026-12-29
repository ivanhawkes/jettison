#include "ModesNode.h"

#include <algorithm>
#include <type_traits>

#include "Line.h"

namespace Jettison::Audio
{
namespace
{
// How long one takes to be heard in full or not at all, as the listener goes into a structure or a
// helmet goes on: the rooms' own, for the same reason.
constexpr std::uint32_t kEaseMilliseconds = 50;
constexpr float kEaseStep = 1000.0f / (kMixRate * kEaseMilliseconds);

// Frames worked on at a time.
constexpr std::size_t kBlockFrames = 128;
} // namespace


constinit const ma_node_vtable ModesNode::kTable{OnProcess, nullptr, 0, 1, 0};


void ModesNode::Release::operator()(ModesNode *pNode) const
{
	const std::unique_ptr<ModesNode> pOwned{pNode};
	ma_node_uninit(&pOwned->m_base, &pOwned->m_pEngine->allocationCallbacks);
}


ma_result ModesNode::Make(
    ma_engine &engine, ma_node *pInto, ma_uint32 input, const Shell *pShell, Handle &pMade)
{
	static_assert(std::is_standard_layout_v<ModesNode>, "miniaudio reads the node through its base");
	std::unique_ptr<ModesNode> pNode{new ModesNode{engine, pShell}};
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


bool ModesNode::Hear(const std::optional<Wanted> &wanted)
{
	const bool hears = wanted && wanted->gain > 0.0f;
	if (m_held.load(std::memory_order_acquire))
	{
		const bool same = hears && wanted->id == m_id && wanted->below == m_below &&
		                  std::ranges::equal(wanted->modes, m_tuned);
		m_target.store(same ? wanted->gain : 0.0f, std::memory_order_relaxed);
		return same;
	}
	if (!hears)
	{
		ma_node_set_state(&m_base, ma_node_state_stopped);
		return false;
	}
	m_id = wanted->id;
	m_below = wanted->below;
	m_tuned.assign(wanted->modes.begin(), wanted->modes.end());
	m_modes.Tune(wanted->below, wanted->modes);
	m_line.fill(0.0f);
	m_until = 0;
	m_rings = false;

	// Heard at once, since it is silent until something sounds in it.
	m_gain = wanted->gain;
	m_target.store(wanted->gain, std::memory_order_relaxed);
	m_held.store(true, std::memory_order_release);
	ma_node_set_state(&m_base, ma_node_state_started);
	return true;
}


void ModesNode::Add(std::uint64_t frame, std::span<const float> stereo, float fromGain, float toGain)
{
	if (!m_held.load(std::memory_order_acquire))
		return;
	AddMean(m_line, frame, stereo, fromGain, toGain);
	m_until = std::max(m_until, frame + stereo.size() / kMixChannels);
}


void ModesNode::OnProcess(
    ma_node *pNode, const float ** /*ppIn*/, ma_uint32 * /*pFramesIn*/, float **ppOut,
    ma_uint32 *pFramesOut)
{
	static_cast<ModesNode *>(pNode)->Process({ppOut[0], std::size_t{*pFramesOut} * kMixChannels});
}


void ModesNode::Process(std::span<float> out)
{
	std::ranges::fill(out, 0.0f);
	if (!m_held.load(std::memory_order_acquire))
		return;

	// On from the last, unless the engine has gone on without the node.
	const std::uint64_t begin =
	    std::max<std::uint64_t>(m_next, ma_engine_get_time_in_pcm_frames(m_pEngine));
	const std::size_t frames = out.size() / kMixChannels;
	m_next = begin + frames;
	const float target = m_target.load(std::memory_order_relaxed);
	std::array<float, kBlockFrames> rung;
	for (std::size_t from = 0; from < frames;)
	{
		const std::size_t at = (begin + from) % kLineFrames;
		const std::size_t run = std::min({kBlockFrames, frames - from, kLineFrames - at});
		const std::span<float> written = std::span{m_line}.subspan(at, run);
		const std::span<float> made = std::span{rung}.first(run);
		if (m_rings || begin + from < m_until)
		{
			m_rings = m_modes.Process(written, made);
			std::ranges::fill(written, 0.0f);
		}
		else
			std::ranges::fill(made, 0.0f);
		for (std::size_t frame = 0; frame < run; ++frame)
		{
			m_gain = std::clamp(target, m_gain - kEaseStep, m_gain + kEaseStep);
			const float sample = made[frame] * m_gain;
			out[(from + frame) * kMixChannels] = sample;
			out[(from + frame) * kMixChannels + 1] = sample;
		}
		from += run;
	}
	if (m_shell)
		m_shell->Process(out);
	if (m_gain == 0.0f && target == 0.0f)
		m_held.store(false, std::memory_order_release);
}
} // namespace Jettison::Audio
