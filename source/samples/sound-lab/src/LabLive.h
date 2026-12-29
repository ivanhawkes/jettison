#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include <jettison/audio/AudioSystem.h>
#include <jettison/audio/LiveInput.h>

namespace Jettison::SoundLab
{
// What the lab makes of an input: how loud it comes, a gain where a game has its effects, and how long
// a click takes from the output, by a cable, back to the input. The first two are the mixing
// thread's, and the rest the game's.
class LiveStrip final : public Audio::LiveListener
{
  public:
	LiveStrip();

	void Hear(const Audio::LiveBlock &block) override;
	void Treat(std::span<const std::span<float>> channels) override;

	// The loudest sample since the last call.
	float TakePeak()
	{
		return m_peak.exchange(0.0f, std::memory_order_relaxed);
	}


	void SetGain(float gain)
	{
		m_gain.store(gain, std::memory_order_relaxed);
	}


	// Sends a click out, and nothing else, and keeps what comes back for a while.
	void Click()
	{
		m_step.store(Step::Asked);
	}


	// Whether that is all in, and Returned may be asked and Rest called.
	bool Back() const
	{
		return m_step.load() == Step::Back;
	}


	// How many frames after the click went it came: less than 0 for not at all.
	std::ptrdiff_t Returned() const;

	void Rest()
	{
		m_step.store(Step::None);
	}

  private:
	enum class Step : std::uint8_t
	{
		None,
		Asked,
		Out,
		Back
	};

	std::atomic<float> m_peak{0.0f};
	std::atomic<float> m_gain{1.0f};
	std::atomic<Step> m_step{Step::None};

	// The mixing thread's until Back: the frames it has waited, and what has come, from the click on.
	std::size_t m_waited{0};
	std::size_t m_came{0};
	std::vector<float> m_window;
};

// An instrument or a microphone, by JACK, for whoever plays it to see that it comes and to hear it.
class LabLive
{
  public:
	// Listens to the next input there is, or to none after the last. Not heard, whatever the last was.
	void Next(Audio::AudioSystem &audio);

	// To that one, or none for an empty name.
	void Open(Audio::AudioSystem &audio, std::string_view port);

	void Hear(Audio::AudioSystem &audio, bool heard);

	bool Heard() const
	{
		return m_heard;
	}


	// How much louder it is heard than it came, in decibels, within what the lab has.
	void SetGain(float decibels);

	float Gain() const
	{
		return m_decibels;
	}


	void Measure(Audio::AudioSystem &audio);

	// Once a frame.
	void Update(Audio::AudioSystem &audio);

	// A line each, none for nothing listened to; and how much of the meter is lit, from 0 to 1.
	std::vector<std::string> Said(const Audio::AudioSystem &audio) const;
	float Meter() const;

  private:
	std::shared_ptr<LiveStrip> m_strip;
	std::string m_port;
	std::string m_trouble;
	std::string m_cable;
	bool m_heard{false};
	bool m_measuring{false};
	float m_decibels{0.0f};
	float m_level{0.0f};
	std::uint64_t m_dropped{0};
};
} // namespace Jettison::SoundLab
