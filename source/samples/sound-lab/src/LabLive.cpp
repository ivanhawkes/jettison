#include "LabLive.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <format>
#include <utility>

namespace Jettison::SoundLab
{
namespace
{
// Silence before the click, for the live volume to have eased up.
constexpr std::size_t kLeadFrames = Audio::kMixRate / 10;

// A click that a socket's filters leave an edge of, and quiet: 20 dB down.
constexpr std::size_t kClickFrames = Audio::kMixRate / 1000;
constexpr float kClick = 0.1f;

// How long it is waited for: far over what the longest blocks there are take there and back.
constexpr std::size_t kWindowFrames = Audio::kMixRate / 2;

// What is under this has not come back, 40 dB under the click; nor what is not so much louder than all
// that came before it.
constexpr float kLeastClick = kClick / 100.0f;
constexpr float kOverNoise = 4.0f;

// What it comes up by a frame, to be whole in a second.
const float kRise = static_cast<float>(std::pow(1.0 / HowlGuard::kStart, 1.0 / Audio::kMixRate));

// How a howl is told. A window is long enough for a pitch of 80 Hz to be told by four of its waves.
constexpr std::size_t kGuardFrames = Audio::kMixRate / 20;
constexpr std::size_t kLeastRises = 4;

// As loud as this for so many windows is at the ceiling to stay: a wave of one pitch cut off there has
// 0.7 of it or more, and a chord whose peaks reach it has half.
constexpr double kFull = 0.6 * HowlGuard::kCeiling;
constexpr int kFullWindows = 4;

// One pitch has waves as long as each other, but for so much; and grows if each window is louder by
// half a decibel, over so many, twice as loud in all and no longer faint.
constexpr double kOnePitch = 0.05;
constexpr double kGrows = 1.06;
constexpr int kGrownWindows = 6;
constexpr double kGrown = 2.0;
constexpr double kFaint = 0.01;

// How far the gain goes, in decibels.
constexpr float kMostGain = 24.0f;

// The meter's foot, in decibels of full scale, and how much of a peak is left a frame later.
constexpr float kMeterFoot = -60.0f;
constexpr float kMeterFall = 0.93f;


float Decibels(float level)
{
	return level > 0.0f ? std::max(20.0f * std::log10(level), kMeterFoot) : kMeterFoot;
}


double Milliseconds(std::chrono::steady_clock::duration duration)
{
	return std::chrono::duration<double, std::milli>{duration}.count();
}


std::chrono::steady_clock::duration DelayIn(const Audio::AudioSystem &audio)
{
	const std::vector<Audio::LiveInputState> live = audio.Live();
	return live.empty() ? std::chrono::steady_clock::duration{0} : live.front().delay;
}
} // namespace


bool HowlGuard::Pass(std::span<float> samples)
{
	for (float &sample : samples)
	{
		if (m_howls)
		{
			sample = 0.0f;
			continue;
		}
		m_in += double{sample} * sample;
		if (m_last < 0.0f && sample >= 0.0f)
		{
			// The first of a window has the rest of its wave in the one before.
			if (++m_rises > 1)
			{
				m_shortest = m_rises == 2 ? m_since : std::min(m_shortest, m_since);
				m_longest = std::max(m_longest, m_since);
				m_all += m_since;
			}
			m_since = 0;
		}
		++m_since;
		m_last = sample;
		sample = std::clamp(sample * m_risen, -kCeiling, kCeiling);
		m_risen = std::min(m_risen * kRise, 1.0f);
		m_out += double{sample} * sample;
		if (++m_frames == kGuardFrames)
			Judge();
	}
	return !m_howls;
}


void HowlGuard::Judge()
{
	m_full = std::sqrt(m_out / kGuardFrames) > kFull ? m_full + 1 : 0;

	const double level = std::sqrt(m_in / kGuardFrames);
	const bool pitched =
	    m_rises > kLeastRises && static_cast<double>(m_longest - m_shortest) <=
	                                 std::max(2.0, static_cast<double>(m_longest) * kOnePitch);
	const double period = pitched ? static_cast<double>(m_all) / static_cast<double>(m_rises - 1) : 0.0;
	if (pitched && level > m_level * kGrows && std::abs(period - m_period) <= m_period * kOnePitch)
		++m_grown;
	else
	{
		m_grown = 0;
		m_from = level;
	}
	m_level = level;
	m_period = period;
	m_howls = m_full >= kFullWindows ||
	          (m_grown >= kGrownWindows && level > kFaint && level > m_from * kGrown);

	m_frames = m_rises = m_longest = m_all = 0;
	m_in = m_out = 0.0;
}


LiveStrip::LiveStrip() : m_window(kWindowFrames)
{
}


void LiveStrip::Hear(const Audio::LiveBlock &block)
{
	const std::span<const float> samples = block.channels.front();
	float peak = m_peak.load(std::memory_order_relaxed);
	for (const float sample : samples)
		peak = std::max(peak, std::abs(sample));
	m_peak.store(peak, std::memory_order_relaxed);
	const Step step = m_step.load();
	if (step == Step::Asked)
		for (const float sample : samples)
			m_noise = std::max(m_noise, std::abs(sample));
	if (step != Step::Out)
		return;
	const std::size_t frames = std::min(samples.size(), m_window.size() - m_came);
	std::ranges::copy(samples.first(frames), m_window.begin() + static_cast<std::ptrdiff_t>(m_came));
	m_came += frames;
	if (m_came == m_window.size())
		m_step.store(Step::Back);
}


void LiveStrip::Treat(std::span<const std::span<float>> channels)
{
	const Step step = m_step.load();
	if (step == Step::None)
	{
		const float gain = m_gain.load(std::memory_order_relaxed);
		for (const std::span<float> channel : channels)
			for (float &sample : channel)
				sample *= gain;
		if (m_begin.load())
		{
			m_guard.Begin();
			m_howls.store(false);
			m_begin.store(false);
		}

		// The lab listens to one channel at a time.
		if (!m_guard.Pass(channels.front()))
			m_howls.store(true);
		m_waited = 0;
		return;
	}

	// Nothing that comes in goes out again meanwhile, or the click would go round and round.
	for (const std::span<float> channel : channels)
		std::ranges::fill(channel, 0.0f);
	if (step != Step::Asked)
		return;
	const std::span<float> out = channels.front();
	if (m_waited >= kLeadFrames && out.size() >= kClickFrames)
	{
		std::ranges::fill(out.first(kClickFrames), kClick);

		// This block was heard already, and had nothing of it.
		std::ranges::fill(m_window, 0.0f);
		m_came = std::min(out.size(), m_window.size() - 1);
		m_step.store(Step::Out);
	}
	m_waited += out.size();
}


std::optional<LiveStrip::Echo> LiveStrip::Returned() const
{
	const auto size = [](float sample) { return std::abs(sample); };
	const float most = size(std::ranges::max(m_window, {}, size));
	if (most < std::max(kLeastClick, m_noise * kOverNoise))
		return std::nullopt;
	const auto first =
	    std::ranges::find_if(m_window, [&](float sample) { return size(sample) >= most / 2.0f; });
	return Echo{first - m_window.begin(), most / kClick};
}


bool LiveStrip::Drowned() const
{
	return !Returned() && m_noise * kOverNoise > kLeastClick;
}


void LabLive::Next(Audio::AudioSystem &audio)
{
	const std::vector<std::string> ports = audio.LivePorts();
	const auto now = std::ranges::find(ports, m_port);
	const auto next = m_port.empty() ? ports.begin() : now == ports.end() ? now : now + 1;
	const bool wasOff = m_port.empty() && m_trouble.empty();
	Open(audio, next != ports.end() ? std::string_view{*next} : std::string_view{});
	if (ports.empty() && wasOff)
		m_trouble = "There is no input: start the lab with --jack, on a machine with JACK";
}


void LabLive::Open(Audio::AudioSystem &audio, std::string_view port)
{
	Play(audio, false);
	audio.CloseLive();
	m_strip.reset();
	m_port = port;
	m_trouble.clear();
	m_cable.clear();
	m_measuring = false;
	m_level = 0.0f;
	if (m_port.empty())
		return;
	m_strip = std::make_shared<LiveStrip>();
	SetGain(m_decibels);
	m_dropped = audio.Counters().dropped;
	audio.OpenLive(std::vector<Audio::LiveChannel>{{.port = m_port}}, m_strip);
}


void LabLive::Hear(Audio::AudioSystem &audio, bool heard)
{
	if (!m_strip || heard == m_heard)
		return;
	if (heard && m_warned.insert(m_port).second)
	{
		m_warning =
		    "Not heard yet: this can howl, suddenly and loud. A microphone near the speakers does, and "
		    "so does a mixing desk that sends the computer's own sound back to this input. Put "
		    "headphones on with the speakers off, or turn that send of the desk down. K tells, by a "
		    "quiet click, whether the sound comes back. Then press O again to hear it.";
		return;
	}
	Play(audio, heard);
}


void LabLive::Play(Audio::AudioSystem &audio, bool heard)
{
	m_heard = heard;
	m_warning.clear();
	if (heard)
		m_strip->Begin();
	audio.SetLiveVolume(heard ? 1.0f : 0.0f);
}


void LabLive::SetGain(float decibels)
{
	m_decibels = std::clamp(decibels, -kMostGain, kMostGain);
	if (m_strip)
		m_strip->SetGain(std::pow(10.0f, m_decibels / 20.0f));
}


void LabLive::Measure(Audio::AudioSystem &audio)
{
	if (!m_strip || m_measuring)
		return;
	m_measuring = true;
	m_cable = "A click goes out";
	audio.SetLiveVolume(1.0f);
	m_strip->Click();
}


void LabLive::Update(Audio::AudioSystem &audio)
{
	if (!m_strip)
		return;
	m_level = std::max(m_level * kMeterFall, m_strip->TakePeak());
	if (m_heard && m_strip->Howls())
	{
		Play(audio, false);
		m_warning =
		    "Howling: cut. Turn the speakers down, or the desk's send of the computer's sound, or "
		    "the gain with -. Then press O to hear it again.";
	}
	if (!m_measuring || !m_strip->Back())
		return;
	m_measuring = false;
	if (const std::optional<LiveStrip::Echo> echo = m_strip->Returned())
	{
		const float decibels = Decibels(echo->level);
		m_cable = std::format(
		    "What goes out comes back to this input at {:+.0f} dB, {:.2f} ms ({} frames) after, and "
		    "JACK says {:.2f}. Heard, it howls from a gain of about {:+.0f} dB on",
		    decibels, static_cast<double>(echo->frames) * 1000.0 / Audio::kMixRate, echo->frames,
		    Milliseconds(DelayIn(audio) + audio.OutputDelay()), -decibels);
	}
	else if (m_strip->Drowned())
		m_cable = "Too much else comes in to tell the click: have it quiet, and press K again";
	else
		m_cable = "The click did not come back: nothing sends the output to this input";

	// Turned down before what comes in goes out again.
	audio.SetLiveVolume(m_heard ? 1.0f : 0.0f);
	m_strip->Rest();
}


std::vector<std::string> LabLive::Said(const Audio::AudioSystem &audio) const
{
	if (!m_trouble.empty())
		return {m_trouble};
	if (!m_strip)
		return {};
	const std::vector<Audio::LiveInputState> live = audio.Live();
	std::vector<std::string> said{
	    std::format(
	        "{}{}: {:.0f} dB", m_port, live.empty() || live.front().joined ? "" : " (unplugged)",
	        Decibels(m_level)),
	    std::format("{}, with a gain of {:+.0f} dB", m_heard ? "Heard" : "Not heard", m_decibels),
	    std::format(
	        "JACK says {:.2f} ms to come in and {:.2f} to go out. {} blocks dropped since it was "
	        "opened",
	        Milliseconds(DelayIn(audio)), Milliseconds(audio.OutputDelay()),
	        audio.Counters().dropped - m_dropped)};
	if (!m_cable.empty())
		said.push_back(m_cable);
	return said;
}


float LabLive::Meter() const
{
	return 1.0f - Decibels(m_level) / kMeterFoot;
}
} // namespace Jettison::SoundLab
