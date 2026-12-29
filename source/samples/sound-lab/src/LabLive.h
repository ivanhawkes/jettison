#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include <jettison/audio/AudioSystem.h>
#include <jettison/audio/LiveInput.h>

namespace Jettison::SoundLab
{
// Cuts what is heard of an input that howls: that goes out by the speakers, or to a desk that sends the
// computer's own sound back, and comes in again louder each time. It lets nothing out over its ceiling,
// and finds a howl by its staying at that, or before then by one pitch that grows and grows. The mixing
// thread's.
class HowlGuard
{
  public:
	// The loudest sample that is let out, of full scale: 3 dB under it.
	static constexpr float kCeiling = 0.7f;

	// What it starts at of the whole: 20 dB down.
	static constexpr float kStart = 0.1f;

	// Starts so quiet, and comes up over a second.
	void Begin()
	{
		*this = {};
	}


	// Changes what is to be heard in place. False from where it howls until it is begun again, with
	// nothing let out.
	bool Pass(std::span<float> samples);

  private:
	void Judge();

	float m_risen{kStart};
	bool m_howls{false};

	// The window that is gone through: how loud it was let out, and came; and the frames from each time
	// it rose through nothing to the next.
	std::size_t m_frames{0};
	double m_out{0.0};
	double m_in{0.0};
	float m_last{0.0f};
	std::size_t m_since{0};
	std::size_t m_rises{0};
	std::size_t m_shortest{0};
	std::size_t m_longest{0};
	std::size_t m_all{0};

	// The windows on end that were at the ceiling, and that were of one pitch, each louder than the one
	// before; and what those began from.
	int m_full{0};
	int m_grown{0};
	double m_from{0.0};
	double m_level{0.0};
	double m_period{0.0};
};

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


	// Has it heard from now on, quiet at first, and guarded against howling.
	void Begin()
	{
		m_begin.store(true);
	}


	// Whether it howled since that, and was cut.
	bool Howls() const
	{
		return !m_begin.load() && m_howls.load();
	}


	// Sends a quiet click out, and nothing else, and keeps what comes back for a while.
	void Click()
	{
		m_noise = 0.0f;
		m_step.store(Step::Asked);
	}


	// Whether that is all in, and Returned may be asked and Rest called.
	bool Back() const
	{
		return m_step.load() == Step::Back;
	}


	// How many frames after the click went it came, and how loud of what it went as; nothing for one
	// that did not come, or that Drowned.
	struct Echo
	{
		std::ptrdiff_t frames{0};
		float level{0.0f};
	};
	std::optional<Echo> Returned() const;

	// Whether so much else came in that the click could not be told.
	bool Drowned() const;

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
	std::atomic<bool> m_begin{false};
	std::atomic<bool> m_howls{false};
	HowlGuard m_guard;

	// The mixing thread's until Back: the frames it has waited, and what has come, from the click on.
	std::size_t m_waited{0};
	std::size_t m_came{0};
	std::vector<float> m_window;

	// The loudest that came just before it.
	float m_noise{0.0f};
};

// An instrument or a microphone, by JACK, for whoever plays it to see that it comes and to hear it.
class LabLive
{
  public:
	// Listens to the next input there is, or to none after the last. Not heard, whatever the last was.
	void Next(Audio::AudioSystem &audio);

	// To that one, or none for an empty name.
	void Open(Audio::AudioSystem &audio, std::string_view port);

	// The first time for each input it is not heard yet, and Warning says why.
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


	// By a quiet click: whether the output comes back to the input, how much of it, and how long after.
	void Measure(Audio::AudioSystem &audio);

	// Once a frame.
	void Update(Audio::AudioSystem &audio);

	// A line each, none for nothing listened to; and how much of the meter is lit, from 0 to 1.
	std::vector<std::string> Said(const Audio::AudioSystem &audio) const;
	float Meter() const;

	// What is to be done before the input is heard, or since it howled; empty for nothing.
	const std::string &Warning() const
	{
		return m_warning;
	}

  private:
	void Play(Audio::AudioSystem &audio, bool heard);

	std::shared_ptr<LiveStrip> m_strip;
	std::string m_port;
	std::string m_trouble;
	std::string m_cable;
	std::string m_warning;
	std::set<std::string, std::less<>> m_warned;
	bool m_heard{false};
	bool m_measuring{false};
	float m_decibels{0.0f};
	float m_level{0.0f};
	std::uint64_t m_dropped{0};
};
} // namespace Jettison::SoundLab
