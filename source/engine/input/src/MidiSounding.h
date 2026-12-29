#pragma once

#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <span>

namespace Jettison::Input
{
// What sounds on an instrument by what it was sent: a bit for each key of each channel, for the
// sustain and the sostenuto pedal of each, which hold keys that were let go, and for gear that a clock
// has started, which plays by itself and is let go by a stop.
struct MidiSounding
{
	static constexpr std::size_t kKeys = 128;
	static constexpr std::size_t kChannels = 16;
	static constexpr std::size_t kSustain = kChannels * kKeys;
	static constexpr std::size_t kSostenuto = kSustain + kChannels;
	static constexpr std::size_t kStarted = kSostenuto + kChannels;
	static constexpr std::size_t kBits = 64;
	static constexpr std::size_t kWords = kStarted / kBits + 1;

	std::array<std::uint64_t, kWords> words{};

	// Takes in a message that was sent: what it strikes, and unless told otherwise what it lets go.
	void Hear(std::span<const std::uint8_t> bytes, bool letGo = true);

	void Add(const MidiSounding &other)
	{
		for (std::size_t word = 0; word < kWords; ++word)
			words[word] |= other.words[word];
	}


	bool operator==(const MidiSounding &) const = default;
};

// Calls with each message that lets something of a word go, the wordth of MidiSounding::words. It
// allocates nothing, so a signal's handler may.
template <typename Call> void EachRelease(std::size_t word, std::uint64_t bits, Call call)
{
	constexpr std::uint8_t kNoteOff = 0x80;
	constexpr std::uint8_t kController = 0xB0;
	constexpr std::uint8_t kSustainController = 64;
	constexpr std::uint8_t kSostenutoController = 66;
	constexpr std::uint8_t kStop = 0xFC;

	// How fast it is let go: what MIDI has for a keyboard that does not know.
	constexpr std::uint8_t kSpeed = 64;
	for (; bits != 0; bits &= bits - 1)
	{
		const std::size_t bit =
		    word * MidiSounding::kBits + static_cast<std::size_t>(std::countr_zero(bits));
		std::array<std::uint8_t, 3> bytes{kStop};
		if (bit < MidiSounding::kSustain)
			bytes = {
			    static_cast<std::uint8_t>(kNoteOff | bit / MidiSounding::kKeys),
			    static_cast<std::uint8_t>(bit % MidiSounding::kKeys), kSpeed};
		else if (bit < MidiSounding::kStarted)
			bytes = {
			    static_cast<std::uint8_t>(
			        kController | (bit - MidiSounding::kSustain) % MidiSounding::kChannels),
			    bit < MidiSounding::kSostenuto ? kSustainController : kSostenutoController, 0};
		call(
		    std::span<const std::uint8_t>{bytes}.first(
		        bit < MidiSounding::kStarted ? bytes.size() : 1));
	}
}
} // namespace Jettison::Input
