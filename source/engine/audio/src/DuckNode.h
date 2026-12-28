#pragma once

#include <miniaudio.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

#include <jettison/audio/AudioSystem.h>

namespace Jettison::Audio
{
// Where the buses and the rooms' rings meet before master when there are rules: miniaudio's node,
// through its base, the first member, with an input for each bus, by its index, and one for the rooms,
// and their sum its output, each lowered by the deepest of the rules that lower it. One node hears
// every bus over the same frames, so a rule neither waits for the next buffer nor rests on the order
// miniaudio reads the buses in, and hears a bus as it is before any rule lowers it, so no rule sets off
// another.
class DuckNode
{
  public:
	struct Release
	{
		void operator()(DuckNode *pNode) const;
	};
	using Handle = std::unique_ptr<DuckNode, Release>;

	// The input the rooms' rings play into, after the buses'.
	static constexpr std::size_t kRoomsInput = kBuses.size();

	// Playing into the node given. The rules are fixed here, before anything mixes, so the mix thread
	// reads them unguarded.
	static ma_result Make(
	    ma_engine &engine, const std::vector<DuckRule> &rules, ma_node *pInto, Handle &pMade);

	// The mix thread's: how much of what a bus's sounds send to the rooms is sent, by the buffer
	// before. It is as far down as the bus beyond what the rings themselves are, so what a rule lowers
	// both ways is lowered once.
	const float &SendOf(Bus bus) const
	{
		return m_sends[static_cast<std::size_t>(bus)].linear;
	}

  private:
	explicit DuckNode(const std::vector<DuckRule> &rules);

	static void OnProcess(
	    ma_node *pNode, const float **ppIn, ma_uint32 *pFramesIn, float **ppOut, ma_uint32 *pFramesOut);

	void Process(const float *const *ppIn, float *pOut, std::size_t frames);

	struct Rule
	{
		DuckRule rule;
		float threshold;
		std::uint64_t holdFrames;

		// Decibels a frame, in double, since a long release moves less in one than a float can hold.
		double attackStep;
		double releaseStep;

		// How far the rooms' rings go down for each decibel the buses do.
		double ringShare;

		// The mix thread's: how many frames more it stays down, and by how much it lowers now.
		std::uint64_t framesLeft{0};
		double lowered{0.0};
	};

	struct Gain
	{
		double decibels{0.0};
		float linear{1.0f};

		void LowerTo(double by);
	};

	static const ma_node_vtable kTable;

	ma_node_base m_base{};
	const ma_allocation_callbacks *m_pAllocation{nullptr};
	std::vector<Rule> m_rules;

	// The buses' and then the rooms', and the sends'.
	std::array<Gain, kRoomsInput + 1> m_gains;
	std::array<Gain, kBuses.size()> m_sends;
};
} // namespace Jettison::Audio
