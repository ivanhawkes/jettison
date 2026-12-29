#include "LabMidi.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <format>
#include <utility>

namespace Jettison::SoundLab
{
namespace
{
constexpr std::size_t kMostRows = 14;

// How often it looks for a port that has been plugged in.
constexpr std::chrono::seconds kLook{1};

// How much of a crotchet the lamp is lit for.
constexpr double kLit = 0.25;

// How long after the last of the lab's clock some of it may still come back.
constexpr std::chrono::seconds kComesBack{1};

constexpr std::string_view kMusic = "audio/lab/drift-mono.flac";


double Seconds(std::chrono::steady_clock::duration duration)
{
	return std::chrono::duration<double>{duration}.count();
}


std::string Milliseconds(std::chrono::steady_clock::duration duration)
{
	return std::format("{:.1f}", std::chrono::duration<double, std::milli>{duration}.count());
}


// "C4" for 60, middle C.
std::string KeyName(std::uint8_t key)
{
	constexpr std::array<std::string_view, 12> kNames{"C",  "C#", "D",  "D#", "E",  "F",
	                                                  "F#", "G",  "G#", "A",  "A#", "B"};
	return std::format("{}{}", kNames[key % kNames.size()], key / static_cast<int>(kNames.size()) - 1);
}


std::string_view PedalName(Input::MidiPedalKind kind)
{
	switch (kind)
	{
		case Input::MidiPedalKind::Sustain: return "Sustain";
		case Input::MidiPedalKind::Sostenuto: return "Sostenuto";
		case Input::MidiPedalKind::Soft: return "Soft";
	}
	return "";
}
} // namespace


void LabMidi::Listen(Listening listening, Audio::AudioSystem *pAudio)
{
	if (listening == m_listening)
		return;
	m_listening = listening;
	PlayMusic(pAudio);
	if (listening != Listening::Off)
		return OpenAll();
	Close();
	m_rows.clear();
	m_first.reset();
	m_struck.reset();
}


void LabMidi::Close()
{
	m_midi.emplace();
	m_ports.clear();
	m_clocks.clear();
	m_keys = {};
	m_connected = 0;
}


void LabMidi::SetLed(std::string_view port)
{
	if (port.empty())
		return;
	m_led = port;
	m_ledUntil = Clock::now() + kComesBack;
}


// A port is followed from the first that is a clock's, so that the others are free to be sent one.
void LabMidi::Follow(const Input::MidiMessage &message)
{
	constexpr std::uint8_t kSongPosition = 0xF2;
	constexpr std::uint8_t kTick = 0xF8;
	constexpr std::uint8_t kStop = 0xFC;
	auto clock = m_clocks.find(message.port);
	if (clock == m_clocks.end())
	{
		const std::uint8_t status = message.bytes.empty() ? std::uint8_t{0} : message.bytes.front();
		if (status != kSongPosition && (status < kTick || status > kStop))
			return;
		if (PortName(message.port) == m_led && Clock::now() < m_ledUntil)
			return;
		clock = m_clocks
		            .emplace(
		                message.port, message.port < m_ports.size()
		                                  ? Input::MidiFollower{*m_midi, m_ports[message.port]}
		                                  : Input::MidiFollower{message.port})
		            .first;
	}
	clock->second.Hear(message);
}


void LabMidi::SetSending(bool sending, Audio::AudioSystem *pAudio)
{
	m_sending = sending;
	PlayMusic(pAudio);
}


void LabMidi::PlayMusic(Audio::AudioSystem *pAudio)
{
	const bool wanted = m_sending || m_listening == Listening::Along;
	if (pAudio == nullptr || wanted == (m_music != Audio::SourceHandle{}))
		return;
	if (!wanted)
		pAudio->Stop(m_music);
	m_music = wanted ? pAudio->PlayMusic(kMusic) : Audio::SourceHandle{};
}


const Time::MusicClock *LabMidi::Followed() const
{
	for (const auto &[port, clock] : m_clocks)
		if (clock.Runs())
			return &clock.Music();
	return nullptr;
}


void LabMidi::OpenAll()
{
	m_looked = Clock::now();
	for (const std::string &name : m_midi->Ports())
		if (std::ranges::find(m_ports, name) == m_ports.end())
		{
			m_midi->Open(name);
			m_ports.push_back(name);
		}
}


void LabMidi::Update(const Audio::AudioSystem *pAudio)
{
	const Clock::time_point now = Clock::now();
	if (m_listening != Listening::Off && now - m_looked.value_or(now) >= kLook)
		OpenAll();

	// What is held on an instrument that is pulled out is let go by no message.
	std::ptrdiff_t connected = 0;
	for (std::uint32_t port = 0; port < m_ports.size(); ++port)
		connected += m_midi->Connected(port) ? 1 : 0;
	if (std::exchange(m_connected, connected) > connected)
		m_keys = {};
	for (const Input::MidiMessage &message : m_midi->Take())
	{
		m_keys.Hear(message, now);
		Follow(message);
		MidiRow row;
		if (const std::optional<Input::MidiNote> note = Input::NoteOf(message))
		{
			row.what = note->on ? std::format("{} struck, {}", KeyName(note->key), note->strength)
			                    : std::format("{} let go", KeyName(note->key));
			if (note->on)
			{
				if (m_struck)
					row.since = Milliseconds(message.at - *m_struck);
				m_struck = message.at;
			}
		}
		else if (const std::optional<Input::MidiPedal> pedal = Input::PedalOf(message))
			row.what = std::format("{} pedal, {}", PedalName(pedal->kind), pedal->down);
		else
			continue;
		if (!m_first)
			m_first = message.at;
		row.time = std::format("{:.4f}", Seconds(message.at - *m_first));
		row.shown = Milliseconds(now - message.at);
		if (pAudio != nullptr && pAudio->IsPlaying(m_music))
			row.music = std::format("{:.4f}", pAudio->PlayPositionAt(m_music, message.at));
		row.from = PortName(message.port);
		m_rows.push_front(std::move(row));
		if (m_rows.size() > kMostRows)
			m_rows.pop_back();
	}
	for (auto &[port, clock] : m_clocks)
		clock.Update(now);
}


std::string LabMidi::PortName(std::uint32_t port) const
{
	return port < m_ports.size() ? m_ports[port] : "fed";
}


std::string LabMidi::Said(const Audio::AudioSystem *pAudio) const
{
	if (m_listening == Listening::Off)
		return m_rows.empty() ? "" : "Fed";
	std::string said;
	for (std::uint32_t port = 0; port < m_ports.size(); ++port)
		said += std::format(
		    "{}{}{}", said.empty() ? "Listening to " : ", ", m_ports[port],
		    m_midi->Connected(port) ? "" : " (unplugged)");
	if (said.empty())
		said = "There is no MIDI port: plug an instrument in";
	if (pAudio != nullptr && m_listening == Listening::Along)
		said += std::format(
		    ". The sound card's blocks come within {:.1f} ms of their time",
		    pAudio->Counters().clockSpread * 1000.0);
	return said;
}


std::vector<MidiRow> LabMidi::Rows() const
{
	return {m_rows.begin(), m_rows.end()};
}


std::vector<ClockRow> LabMidi::Clocks() const
{
	std::vector<ClockRow> rows;
	for (const auto &[port, clock] : m_clocks)
	{
		if (clock.Tempo() == 0.0)
			continue;
		ClockRow row{std::format(
		    "{}: {:.1f} a minute, {}", PortName(port), clock.Tempo(),
		    clock.Locked() ? "locked" : "not locked")};
		const std::optional<double> place = clock.Music().PlaceAt(Clock::now());
		if (place && clock.Runs())
		{
			const double beat = std::floor(*place);
			row.said += std::format(", beat {:.0f}", beat + 1.0);
			row.onBeat = *place - beat < kLit;
		}
		else
			row.said += ", waiting for its start";
		rows.push_back(std::move(row));
	}
	return rows;
}
} // namespace Jettison::SoundLab
