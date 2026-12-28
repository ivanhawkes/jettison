#pragma once

#include <miniaudio.h>

#include <array>
#include <atomic>
#include <cstdint>
#include <memory>
#include <vector>

#include <jettison/audio/AudioSystem.h>

namespace Jettison::Audio
{
// Where the buses meet before master when there are rules: miniaudio's node, through its base, the
// first member, with an input for each bus, by its index, and their sum its output, each lowered by the
// deepest of the rules that lower it. One node hears every bus over the same frames, so a rule neither
// waits for the next buffer nor rests on the order miniaudio reads the buses in, and hears a bus as it
// is before any rule lowers it, so no rule sets off another.
class DuckNode
{
  public:
	struct Release
	{
		void operator()(DuckNode *pNode) const;
	};
	using Handle = std::unique_ptr<DuckNode, Release>;

	// Playing into the node given, and what the buses' sounds send to the rooms into the other: those
	// come in after the buses, in their order, and are lowered as their bus is and heard by no rule.
	// The rules are fixed here, before anything mixes, so the mix thread reads them unguarded.
	static ma_result Make(
	    ma_engine &engine, const std::vector<DuckRule> &rules, ma_node *pInto, ma_node *pRooms,
	    Handle &pMade);

	// Whether any room is heard, and so what is sent to them wanted: with none it is not worked out.
	void HearRooms(bool heard)
	{
		m_rooms.store(heard, std::memory_order_relaxed);
	}

  private:
	explicit DuckNode(const std::vector<DuckRule> &rules);

	static void OnProcess(
	    ma_node *pNode, const float **ppIn, ma_uint32 *pFramesIn, float **ppOut, ma_uint32 *pFramesOut);

	void Process(const float *const *ppIn, float *pOut, float *pSent, std::size_t frames);

	struct Rule
	{
		DuckRule rule;
		float threshold;
		std::uint64_t holdFrames;

		// Decibels a frame, in double, since a long release moves less in one than a float can hold.
		double attackStep;
		double releaseStep;

		// The mix thread's: how many frames more it stays down, and by how much it lowers now.
		std::uint64_t framesLeft{0};
		double lowered{0.0};
	};

	struct Gain
	{
		double decibels{0.0};
		float linear{1.0f};
	};

	static const ma_node_vtable kTable;

	ma_node_base m_base{};
	const ma_allocation_callbacks *m_pAllocation{nullptr};
	std::vector<Rule> m_rules;
	std::array<Gain, kBuses.size()> m_gains;
	std::atomic<bool> m_rooms{false};
};
} // namespace Jettison::Audio
