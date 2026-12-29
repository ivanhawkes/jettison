#include "LabSend.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <format>
#include <stdexcept>
#include <utility>
#include <vector>

namespace Jettison::SoundLab
{
namespace
{
// The lab's music has four chords of eight seconds each (scripts/make-sample-sounds.py, "Drift"): so
// fast it has 16 crotchets to a chord.
constexpr double kTempo = 120.0;
constexpr int kCrotchetsAChord = 16;
constexpr double kSecondsPerMinute = 60.0;

// A minor, F, C and G, of which the pattern is one note a crotchet, up and down.
constexpr std::array<std::array<std::uint8_t, 3>, 4> kChords{
    {{57, 60, 64}, {53, 57, 60}, {48, 52, 55}, {55, 59, 62}}};
constexpr std::array<std::size_t, 4> kUpAndDown{0, 1, 2, 1};
constexpr std::uint8_t kNoteOn = 0x90;
constexpr std::uint8_t kNoteOff = 0x80;
constexpr std::uint8_t kStrength = 80;
constexpr double kHeld = 0.75;

// shortcut: the pattern is an hour long, and then ends; a part that repeats if anybody listens longer.
constexpr int kPatternCrotchets = 7200;

// How far the music may be from where the clock has it before that is told anew, in seconds.
constexpr double kOut = 0.001;

constexpr std::chrono::milliseconds kMostDelay{500};


std::vector<Input::MidiPartMessage> PatternPart()
{
	std::vector<Input::MidiPartMessage> part;
	for (int crotchet = 0; crotchet < kPatternCrotchets; ++crotchet)
	{
		const auto at = static_cast<std::size_t>(crotchet);
		const std::uint8_t key =
		    kChords[at / kCrotchetsAChord % kChords.size()][kUpAndDown[at % kUpAndDown.size()]];
		part.push_back({static_cast<double>(crotchet), {kNoteOn, key, kStrength}});
		part.push_back({crotchet + kHeld, {kNoteOff, key, kStrength}});
	}
	return part;
}
} // namespace


std::string LabSend::NextPort()
{
	// One that is open has the machine's ports, and no other may meanwhile.
	std::optional<Input::MidiOutput> look;
	const std::vector<std::string> ports = (m_output ? *m_output : look.emplace()).Ports();
	m_none = ports.empty();
	const auto at = std::ranges::find(ports, m_port);
	const auto next = m_port.empty() ? ports.begin() : at == ports.end() ? at : at + 1;
	return next != ports.end() ? *next : std::string{};
}


void LabSend::Choose(std::string port)
{
	m_port = std::move(port);
	m_pattern = false;
	m_clock = false;
	m_follows = false;
	m_trouble.clear();
	m_keys = {};
	if (!m_output)
		return;
	m_output->Open(m_port);
	m_output->SetDelay(0, m_delay);
}


void LabSend::Open(std::string_view port)
{
	m_none = m_none && port.empty();
	m_output.reset();
	if (!port.empty())
		m_output.emplace().Tell([this](const Input::MidiMessage &message)
		                        { m_keys.Hear(message, Clock::now()); });
	Choose(std::string{port});
}


void LabSend::OpenTo(std::function<void(const Input::MidiMessage &)> gone)
{
	m_output.emplace(
	    [this, gone = std::move(gone)](const Input::MidiMessage &message)
	    {
		    m_keys.Hear(message, Clock::now());
		    if (gone)
			    gone(message);
	    });
	Choose("no port, to be seen here");
}


void LabSend::SetPattern(bool on)
{
	if (!m_output || on == m_pattern)
		return;
	m_pattern = on;
	m_output->SetPart(0, on ? PatternPart() : std::vector<Input::MidiPartMessage>{});
}


void LabSend::SetClock(bool on)
{
	if (!m_output)
		return;
	m_trouble.clear();
	try
	{
		m_output->SendClock(0, on);
		m_clock = on;
	}
	catch (const std::invalid_argument &error)
	{
		m_trouble = std::format(". {}. M, until it is off, lets it go", error.what());
	}
}


void LabSend::TurnDelay(std::chrono::milliseconds by)
{
	m_delay = std::clamp(m_delay + by, -kMostDelay, kMostDelay);
	if (m_output)
		m_output->SetDelay(0, m_delay);
}


void LabSend::Update(
    const Audio::AudioSystem *pAudio, Audio::SourceHandle music, const Time::MusicClock *pFollowed,
    Clock::time_point now)
{
	m_follows = pFollowed != nullptr;
	if (!m_output)
		return;
	if (pFollowed != nullptr)
		return m_output->Update(*pFollowed, now);
	if (pAudio == nullptr || !pAudio->IsPlaying(music))
	{
		// It stands, and whatever is next begins anew.
		m_source = {};
		m_music = {};
	}
	else
	{
		const double place =
		    pAudio->PlayPositionAt(music, now - pAudio->OutputDelay()) * kTempo / kSecondsPerMinute;
		if (music != m_source)
			m_music = {};
		m_source = music;
		const std::optional<double> was = m_music.PlaceAt(now);
		if (!was || std::abs(place - *was) * kSecondsPerMinute / kTempo > kOut)
			m_music.Set(now, place, kTempo);
	}
	m_output->Update(m_music, now);
}


std::string LabSend::Said() const
{
	if (!m_output)
		return m_none ? "There is no MIDI port to send to: plug an instrument in" : "";
	const auto turned = [](bool on) { return on ? "on" : "off"; };
	return std::format(
	    "Sending to {}{}: pattern {}, clock {}, {} ms {}{}{}", m_port,
	    m_output->Connected(0) ? "" : " (unplugged)", turned(m_pattern), turned(m_clock),
	    std::chrono::abs(m_delay).count(), m_delay.count() < 0 ? "early" : "late",
	    m_follows ? ". By the clock that is followed" : "", m_trouble);
}
} // namespace Jettison::SoundLab
