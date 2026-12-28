#include "DuckNode.h"

#include <algorithm>
#include <cmath>
#include <type_traits>

namespace Jettison::Audio
{
namespace
{
// How long a bus is taken to be as loud as its last peak: a wave passes through nothing twice a cycle,
// and half a cycle of the lowest voice is well within this.
constexpr double kPeakSeconds = 0.02;

// A tenfold amplitude.
constexpr double kDecibelsADecade = 20.0;

constexpr std::size_t kInputs = DuckNode::kRoomsInput + 1;


double Amplitude(double decibels)
{
	return std::pow(10.0, decibels / kDecibelsADecade);
}
} // namespace


constinit const ma_node_vtable DuckNode::kTable{
    OnProcess, nullptr, static_cast<ma_uint8>(kInputs), 1, 0};


void DuckNode::Release::operator()(DuckNode *pNode) const
{
	const std::unique_ptr<DuckNode> pOwned{pNode};
	ma_node_uninit(&pOwned->m_base, pOwned->m_pAllocation);
}


ma_result DuckNode::Make(
    ma_engine &engine, const std::vector<DuckRule> &rules, ma_node *pInto, Handle &pMade)
{
	static_assert(std::is_standard_layout_v<DuckNode>, "miniaudio reads the node through its base");
	std::unique_ptr<DuckNode> pNode{new DuckNode(rules)};
	pNode->m_pAllocation = &engine.allocationCallbacks;
	std::array<ma_uint32, kInputs> inputChannels{};
	inputChannels.fill(kMixChannels);
	ma_node_config config = ma_node_config_init();
	config.vtable = &kTable;
	config.pInputChannels = inputChannels.data();
	config.pOutputChannels = &kMixChannels;
	const ma_result result =
	    ma_node_init(ma_engine_get_node_graph(&engine), &config, pNode->m_pAllocation, &pNode->m_base);
	if (result != MA_SUCCESS)
		return result;
	pMade.reset(pNode.release());
	return ma_node_attach_output_bus(&pMade->m_base, 0, pInto, 0);
}


DuckNode::DuckNode(const std::vector<DuckRule> &rules)
{
	for (const DuckRule &rule : rules)
		m_rules.push_back(
		    {.rule = rule,
		     .threshold = static_cast<float>(Amplitude(rule.thresholdDecibels)),
		     .holdFrames = static_cast<std::uint64_t>((rule.holdSeconds + kPeakSeconds) * kMixRate),
		     .attackStep = rule.decibels / (static_cast<double>(rule.attackSeconds) * kMixRate),
		     .releaseStep = rule.decibels / (static_cast<double>(rule.releaseSeconds) * kMixRate),
		     .ringShare = static_cast<double>(rule.ring) / rule.decibels});
}


void DuckNode::OnProcess(
    ma_node *pNode, const float **ppIn, ma_uint32 *pFramesIn, float **ppOut, ma_uint32 *pFramesOut)
{
	const ma_uint32 frames = std::min(*pFramesIn, *pFramesOut);
	*pFramesIn = frames;
	*pFramesOut = frames;
	static_cast<DuckNode *>(pNode)->Process(ppIn, ppOut[0], frames);
}


void DuckNode::Gain::LowerTo(double by)
{
	if (decibels != by)
		*this = {by, static_cast<float>(Amplitude(-by))};
}


void DuckNode::Process(const float *const *ppIn, float *pOut, std::size_t frames)
{
	std::array<double, kInputs> lowered{};
	for (std::size_t at = 0; at < frames * kMixChannels; at += kMixChannels)
	{
		lowered = {};
		double &rooms = lowered[kRoomsInput];
		for (Rule &rule : m_rules)
		{
			const float *pHeard = ppIn[static_cast<std::size_t>(rule.rule.listen)] + at;
			if (std::max(std::abs(pHeard[0]), std::abs(pHeard[1])) >= rule.threshold)
				rule.framesLeft = rule.holdFrames;
			else if (rule.framesLeft > 0)
				--rule.framesLeft;
			rule.lowered = rule.framesLeft > 0
			                   ? std::min<double>(rule.lowered + rule.attackStep, rule.rule.decibels)
			                   : std::max(rule.lowered - rule.releaseStep, 0.0);
			for (const Bus bus : rule.rule.lower)
			{
				double &most = lowered[static_cast<std::size_t>(bus)];
				most = std::max(most, rule.lowered);
			}
			rooms = std::max(rooms, rule.lowered * rule.ringShare);
		}

		pOut[at] = 0.0f;
		pOut[at + 1] = 0.0f;
		for (std::size_t input = 0; input < kInputs; ++input)
		{
			Gain &gain = m_gains[input];
			gain.LowerTo(lowered[input]);
			pOut[at] += ppIn[input][at] * gain.linear;
			pOut[at + 1] += ppIn[input][at + 1] * gain.linear;
		}
	}
	for (std::size_t bus = 0; bus < m_sends.size(); ++bus)
		m_sends[bus].LowerTo(std::max(lowered[bus] - lowered[kRoomsInput], 0.0));
}
} // namespace Jettison::Audio
