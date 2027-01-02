#include <jettison/input/Midi.h>

#include <algorithm>
#include <system_error>
#include <utility>

#include <jettison/core/Log.h>

#include "MidiSequencer.h"

namespace Jettison::Input
{
namespace
{
constexpr Core::Category kMidi{"midi"};

// MIDI 1.0's channel messages: the high half of the status byte is what it is, the low its channel.
constexpr std::uint8_t kNoteOff = 0x80;
constexpr std::uint8_t kNoteOn = 0x90;
constexpr std::uint8_t kController = 0xB0;
constexpr std::uint8_t kKindBits = 0xF0;
constexpr std::uint8_t kChannelBits = 0x0F;
constexpr std::size_t kChannelMessageBytes = 3;

constexpr std::uint8_t kSustainController = 64;
constexpr std::uint8_t kSostenutoController = 66;
constexpr std::uint8_t kSoftController = 67;
} // namespace


std::optional<MidiNote> NoteOf(const MidiMessage &message)
{
	if (message.bytes.size() != kChannelMessageBytes)
		return std::nullopt;
	const auto kind = static_cast<std::uint8_t>(message.bytes[0] & kKindBits);
	if (kind != kNoteOn && kind != kNoteOff)
		return std::nullopt;
	return MidiNote{
	    .on = kind == kNoteOn && message.bytes[2] != 0,
	    .channel = static_cast<std::uint8_t>(message.bytes[0] & kChannelBits),
	    .key = message.bytes[1],
	    .strength = message.bytes[2]};
}


std::optional<MidiPedal> PedalOf(const MidiMessage &message)
{
	if (message.bytes.size() != kChannelMessageBytes || (message.bytes[0] & kKindBits) != kController)
		return std::nullopt;
	MidiPedal pedal{
	    .channel = static_cast<std::uint8_t>(message.bytes[0] & kChannelBits),
	    .down = message.bytes[2]};
	switch (message.bytes[1])
	{
		case kSustainController: pedal.kind = MidiPedalKind::Sustain; return pedal;
		case kSostenutoController: pedal.kind = MidiPedalKind::Sostenuto; return pedal;
		case kSoftController: pedal.kind = MidiPedalKind::Soft; return pedal;
		default: return std::nullopt;
	}
}


MidiInput::MidiInput() = default;


MidiInput::~MidiInput() = default;


std::vector<std::string> MidiInput::Ports()
{
	const MidiSequencer *pSequencer = Sequencer();
	return pSequencer != nullptr ? pSequencer->Ports() : std::vector<std::string>{};
}


std::uint32_t MidiInput::Open(std::string_view name)
{
	const auto known = std::ranges::find(m_names, name);
	const auto port = static_cast<std::uint32_t>(known - m_names.begin());
	if (known != m_names.end())
		return port;
	m_names.emplace_back(name);
	if (MidiSequencer *pSequencer = Sequencer())
		pSequencer->Listen(std::string{name}, port);
	if (!Connected(port))
		Core::Log(
		    Core::Severity::Warning, kMidi, "No MIDI port '{}'{}", name,
		    m_pSequencer ? " yet: it is listened to once it is plugged in"
		                 : ": the machine has no MIDI");
	return port;
}


bool MidiInput::Connected(std::uint32_t port) const
{
	return m_pSequencer && m_pSequencer->Connected(port);
}


std::optional<MidiComing> MidiInput::Coming(std::uint32_t port) const
{
	return m_pSequencer ? m_pSequencer->Coming(port) : std::nullopt;
}


void MidiInput::Feed(MidiMessage message)
{
	const std::scoped_lock lock{m_mutex};
	m_messages.push_back(std::move(message));
}


std::vector<MidiMessage> MidiInput::Take()
{
	const std::scoped_lock lock{m_mutex};
	return std::exchange(m_messages, {});
}


MidiSequencer *MidiInput::Sequencer()
{
	if (!m_pSequencer)
	{
		try
		{
			m_pSequencer = std::make_unique<MidiSequencer>([this](MidiMessage message)
			                                               { Feed(std::move(message)); });
		}
		catch (const std::system_error &error)
		{
			// Not a warning: a machine need not have MIDI, and Open says so where it was asked for.
			Core::Log(Core::Severity::Debug, kMidi, "No MIDI: {}", error.what());
		}
	}
	return m_pSequencer.get();
}
} // namespace Jettison::Input
