#pragma once

#include <cstdint>
#include <string>
#include <string_view>

namespace Jettison::Input
{
enum class MidiClock : std::uint8_t
{
	Followed,
	Led
};

// The clock of a port, by its name, held for one way by this program for as long as this is: gear may
// send back what it is sent, and whoever led it and followed it would follow itself.
class MidiClaim
{
  public:
	// Throws std::invalid_argument for one that is held for the other way.
	MidiClaim(std::string_view name, MidiClock clock);
	~MidiClaim();
	MidiClaim(const MidiClaim &) = delete;
	MidiClaim &operator=(const MidiClaim &) = delete;

  private:
	std::string m_name;
};
} // namespace Jettison::Input
