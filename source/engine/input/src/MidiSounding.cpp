#include "MidiSounding.h"

namespace Jettison::Input
{
void MidiSounding::Hear(std::span<const std::uint8_t> bytes, bool letGo)
{
	constexpr std::size_t kChannelMessageBytes = 3;
	constexpr std::uint8_t kSystem = 0xF0;
	if (bytes.empty() || (bytes.size() != kChannelMessageBytes && bytes[0] < kSystem))
		return;
	const std::size_t channel = bytes[0] & 0x0F;
	std::size_t bit = 0;
	bool sounds = false;
	switch (bytes[0] & 0xF0)
	{
		case kSystem:
			if (bytes[0] < 0xFA || bytes[0] > 0xFC)
				return;
			bit = kStarted;
			sounds = bytes[0] != 0xFC;
			break;
		case 0x80:
		case 0x90:
			bit = channel * kKeys + bytes[1];
			sounds = (bytes[0] & 0x10) != 0 && bytes[2] != 0;
			break;
		case 0xB0:
			if (bytes[1] != 64 && bytes[1] != 66)
				return;
			bit = (bytes[1] == 64 ? kSustain : kSostenuto) + channel;

			// Half down some instruments hold a little.
			sounds = bytes[2] != 0;
			break;
		default: return;
	}
	const std::uint64_t mask = std::uint64_t{1} << bit % kBits;
	if (sounds)
		words[bit / kBits] |= mask;
	else if (letGo)
		words[bit / kBits] &= ~mask;
}
} // namespace Jettison::Input
