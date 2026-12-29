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

// A click that a socket's filters leave an edge of, and a cable brings back well over any noise.
constexpr std::size_t kClickFrames = Audio::kMixRate / 1000;
constexpr float kClick = 0.5f;

// How long it is waited for: far over what the longest blocks there are take there and back.
constexpr std::size_t kWindowFrames = Audio::kMixRate / 2;

// What is under this has not come by a cable: 40 dB down.
constexpr float kLeastClick = 0.01f;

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
	if (m_step.load() != Step::Out)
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


std::ptrdiff_t LiveStrip::Returned() const
{
	const auto size = [](float sample) { return std::abs(sample); };
	const float most = size(std::ranges::max(m_window, {}, size));
	if (most < kLeastClick)
		return -1;
	return std::ranges::find_if(m_window, [&](float sample) { return size(sample) >= most / 2.0f; }) -
	       m_window.begin();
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
	Hear(audio, false);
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
	m_heard = heard && m_strip != nullptr;
	audio.SetLiveVolume(m_heard ? 1.0f : 0.0f);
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
	if (!m_measuring || !m_strip->Back())
		return;
	m_measuring = false;
	const std::ptrdiff_t frames = m_strip->Returned();
	const double ms = static_cast<double>(frames) * 1000.0 / Audio::kMixRate;
	m_cable = frames < 0
	              ? "The click did not come back: is there a cable from the output to this input?"
	              : std::format(
	                    "By the cable it is {:.2f} ms ({} frames) from the mix out and back in, "
	                    "and JACK says {:.2f}",
	                    ms, frames, Milliseconds(DelayIn(audio) + audio.OutputDelay()));

	// Turned down before what comes in goes out again.
	Hear(audio, m_heard);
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
