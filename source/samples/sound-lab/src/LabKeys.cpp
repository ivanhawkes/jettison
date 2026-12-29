#include "LabKeys.h"

#include <algorithm>
#include <cmath>
#include <format>
#include <optional>
#include <string_view>
#include <utility>

namespace Jettison::SoundLab
{
namespace
{
// A piano's, from A0 to C8.
constexpr std::size_t kLowest = 21;
constexpr std::size_t kHighest = 108;
constexpr std::size_t kOctave = 12;

// How far along an octave each of its keys begins, in white keys, a black one narrower and over two.
constexpr std::array<float, kOctave> kAlong{0.0f, 0.65f, 1.0f, 1.75f, 2.0f, 3.0f,
                                            3.6f, 4.0f,  4.7f, 5.0f,  5.8f, 6.0f};
constexpr float kWhitesAnOctave = 7.0f;

constexpr std::string_view kWhite = "#6c7086";
constexpr std::string_view kBlack = "#11111b";
constexpr std::string_view kDark = "#313244";
constexpr std::string_view kPedalDown = "#a6e3a1";

// How long a channel's lamp is lit for a message.
constexpr std::chrono::milliseconds kLit{150};

constexpr float kMostSaid = 127.0f;

// What a key struck as softly as can be has of its colour's light.
constexpr float kLeastLight = 0.4f;


bool IsBlack(std::size_t key)
{
	const float along = kAlong[key % kOctave];
	return along != std::floor(along);
}


// A colour for each channel, neighbours far apart, of so much light from 0 to 1.
std::string ChannelColour(std::size_t channel, float light)
{
	// The golden angle, of a turn, and a colour not quite pure.
	constexpr float kApart = 0.381966f;
	constexpr float kPure = 0.7f;
	const float hue = std::fmod(0.55f + static_cast<float>(channel) * kApart, 1.0f);
	const auto part = [&](float turn)
	{
		const float away = std::abs(std::fmod(hue + turn, 1.0f) * 6.0f - 3.0f) - 1.0f;
		const float value = light * (1.0f - kPure + kPure * std::clamp(away, 0.0f, 1.0f));
		return static_cast<int>(std::lround(value * 255.0f));
	};
	return std::format("#{:02x}{:02x}{:02x}", part(0.0f), part(2.0f / 3.0f), part(1.0f / 3.0f));
}


// What a message with no lamp of its own is, or nothing for one that says nothing new: a clock's tick,
// a sign of life, a part of a time code.
std::optional<std::string> Words(const std::vector<std::uint8_t> &bytes)
{
	const int channel = (bytes[0] & 0x0F) + 1;
	switch (bytes[0] & 0xF0)
	{
		case 0xB0: return std::format("Controller {} at {}, channel {}", bytes[1], bytes[2], channel);
		case 0xC0: return std::format("Programme {}, channel {}", bytes[1] + 1, channel);
		case 0xF0: break;
		default: return std::nullopt;
	}
	switch (bytes[0])
	{
		case 0xF0: return std::format("System exclusive, {} bytes", bytes.size());
		case 0xF2: return std::format("Song position {}", bytes[1] + bytes[2] * 128);
		case 0xF3: return std::format("Song {}", bytes[1] + 1);
		case 0xF6: return "Tune";
		case 0xFA: return "Start";
		case 0xFB: return "Continue";
		case 0xFC: return "Stop";
		case 0xFF: return "Reset";
		default: return std::nullopt;
	}
}


// Whether it is all there, as one that is fed may not be.
bool IsWhole(const std::vector<std::uint8_t> &bytes)
{
	if (bytes.empty() || bytes[0] < 0x80)
		return false;
	const int kind = bytes[0] & 0xF0;
	const bool two = kind == 0xC0 || kind == 0xD0 || bytes[0] == 0xF1 || bytes[0] == 0xF3;
	const bool three = kind < 0xC0 || kind == 0xE0 || bytes[0] == 0xF2;
	const std::size_t size = three ? 3 : two ? 2 : 1;
	return bytes.size() >= size &&
	       std::all_of(
	           bytes.begin() + 1, bytes.begin() + static_cast<std::ptrdiff_t>(size),
	           [](std::uint8_t byte) { return byte < 0x80; });
}
} // namespace


void LabKeys::Hear(const Input::MidiMessage &message, Clock::time_point now)
{
	constexpr std::uint8_t kSystem = 0xF0;
	constexpr std::uint8_t kModulation = 1;
	constexpr std::uint8_t kSoundOff = 120;
	constexpr std::uint8_t kNotesOff = 123;
	const std::vector<std::uint8_t> &bytes = message.bytes;
	if (!IsWhole(bytes))
		return;
	if (std::optional<std::string> words = Words(bytes))
		m_last = std::move(*words);
	if (bytes[0] >= kSystem)
		return;
	const std::size_t channel = bytes[0] & 0x0F;
	m_heard[channel] = now;
	if (const std::optional<Input::MidiNote> note = Input::NoteOf(message))
		m_held[note->key][channel] = note->on ? note->strength : std::uint8_t{0};
	else if (const std::optional<Input::MidiPedal> pedal = Input::PedalOf(message))
		m_pedals[static_cast<std::size_t>(pedal->kind)] = pedal->down;
	else if ((bytes[0] & 0xF0) == 0xE0)
		m_bend = static_cast<float>(bytes[1] + bytes[2] * 128) / 16383.0f;
	else if ((bytes[0] & 0xF0) == 0xB0 && bytes[1] == kModulation)
		m_modulation = static_cast<float>(bytes[2]) / kMostSaid;
	else if ((bytes[0] & 0xF0) == 0xB0 && (bytes[1] == kSoundOff || bytes[1] >= kNotesOff))
		for (std::array<std::uint8_t, kChannels> &key : m_held)
			key[channel] = 0;
}


PlayedRow LabKeys::Shown(std::string title, bool sent, Clock::time_point now) const
{
	PlayedRow row{
	    .title = std::move(title),
	    .sent = sent,
	    .last = m_last,
	    .channels = {},
	    .pedals = {},
	    .bend = m_bend,
	    .modulation = m_modulation,
	    .keys = {}};
	for (std::size_t channel = 0; channel < kChannels; ++channel)
		row.channels.push_back(
		    {std::format("{}", channel + 1),
		     now - m_heard[channel] < kLit ? ChannelColour(channel, 1.0f) : std::string{kDark}});
	constexpr std::array<std::string_view, 3> kPedals{"Sustain", "Sostenuto", "Soft"};
	for (std::size_t pedal = 0; pedal < kPedals.size(); ++pedal)
		row.pedals.push_back(
		    {std::string{kPedals[pedal]}, std::string{m_pedals[pedal] > 0 ? kPedalDown : kDark}});

	// The black after the white, which they lie over.
	for (const bool black : {false, true})
		for (std::size_t key = kLowest; key <= kHighest; ++key)
		{
			if (IsBlack(key) != black)
				continue;
			const auto hardest = std::ranges::max_element(m_held[key]);
			const auto along = [](std::size_t at)
			{ return static_cast<float>(at / kOctave) * kWhitesAnOctave + kAlong[at % kOctave]; };
			const float light =
			    kLeastLight + (1.0f - kLeastLight) * static_cast<float>(*hardest) / kMostSaid;
			row.keys.push_back(
			    {along(key) - along(kLowest), black,
			     *hardest == 0
			         ? std::string{black ? kBlack : kWhite}
			         : ChannelColour(static_cast<std::size_t>(hardest - m_held[key].begin()), light)});
		}
	return row;
}
} // namespace Jettison::SoundLab
