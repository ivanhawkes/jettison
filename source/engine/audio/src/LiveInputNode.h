#pragma once

#include <miniaudio.h>

#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <memory>
#include <span>
#include <vector>

#include <jettison/audio/AudioSystem.h>
#include <jettison/audio/LiveInput.h>

#include "JackClient.h"

namespace Jettison::Audio
{
// What comes in by the channels that are open, given to whoever listens, and heard in the mix of the
// same frames: miniaudio's node, through its base, the first member, with no input of the mixer's. It
// is a bus of its own, with its own volume.
class LiveInputNode
{
  public:
	using Clock = std::chrono::steady_clock;

	struct Release
	{
		void operator()(LiveInputNode *pNode) const;
	};
	using Handle = std::unique_ptr<LiveInputNode, Release>;

	// The most frames taken at once.
	static constexpr std::size_t kMostFrames = 1024;

	// Playing into the node given, as loud as the volume says, which outlives this. By the JACK given,
	// whose ports it closes as it goes; by what it is fed, with none.
	static ma_result Make(
	    ma_engine &engine, std::span<const LiveChannel> channels,
	    std::shared_ptr<LiveListener> pListener, const std::atomic<float> &volume, JackClient *pJack,
	    ma_node *pInto, Handle &pMade);

	// With no device: samples to come after those it has, interleaved.
	void Feed(std::span<const float> interleaved);

	// The mix thread's, before the mixer reads as many frames: those of JACK's block from one on; or
	// those that were fed next, silence where there are none, as if caught at the time given.
	void TakeJack(const JackClient::Block &block, std::size_t from, std::size_t frames);
	void TakeFed(Clock::time_point at, std::size_t frames);

	// One a channel by JACK, and none without.
	std::span<const std::unique_ptr<JackClient::Port>> Ports() const
	{
		return m_ports;
	}

  private:
	struct Sides
	{
		float left{0.0f};
		float right{0.0f};
	};

	LiveInputNode(
	    std::span<const LiveChannel> channels, std::shared_ptr<LiveListener> pListener,
	    const std::atomic<float> &volume, JackClient *pJack);

	static void OnProcess(
	    ma_node *pNode, const float **ppIn, ma_uint32 *pFramesIn, float **ppOut, ma_uint32 *pFramesOut);

	static std::span<float> Channel(
	    std::vector<float> &samples, std::size_t channel, std::size_t frames)
	{
		return std::span{samples}.subspan(channel * kMostFrames, frames);
	}

	// Has what is in m_heard listened to, treated and mixed.
	void Give(std::size_t frames);

	static const ma_node_vtable kTable;

	ma_node_base m_base{};
	const ma_allocation_callbacks *m_pAllocation{nullptr};
	std::shared_ptr<LiveListener> m_pListener;
	const std::atomic<float> *m_pVolume;
	JackClient *m_pJack;
	std::vector<std::unique_ptr<JackClient::Port>> m_ports;
	std::vector<Sides> m_sides;

	// What was fed, and the sample of it that is taken next.
	std::vector<float> m_fed;
	std::size_t m_fedAt{0};

	// The mix thread's, a channel after another: what came in, where it is not left in JACK's own
	// buffers, and what is made of it; and both as the listener is given them.
	std::vector<float> m_in;
	std::vector<float> m_treated;
	std::vector<std::span<const float>> m_heard;
	std::vector<std::span<float>> m_changed;
	std::vector<Clock::time_point> m_caught;

	// Its two sides, how many frames of them there are, how many the mixer has had, and how loud it is.
	std::array<float, kMostFrames * kMixChannels> m_mixed{};
	std::size_t m_frames{0};
	std::size_t m_read{0};
	float m_gain{0.0f};
};
} // namespace Jettison::Audio
