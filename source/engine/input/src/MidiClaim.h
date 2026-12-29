#pragma once

#include <cstdint>
#include <string>
#include <string_view>

namespace Jettison::Input
{
enum class MidiWay : std::uint8_t
{
	Listen,
	Send
};

// A port's name held for one way by this program, for as long as this is: what is sent to an instrument
// may come back from it, and would then be followed or judged as if it were played there.
class MidiClaim
{
  public:
	// Throws std::invalid_argument for one that is held for the other way.
	MidiClaim(std::string_view name, MidiWay way);
	~MidiClaim();
	MidiClaim(MidiClaim &&other) noexcept;
	MidiClaim &operator=(MidiClaim &&) = delete;
	MidiClaim(const MidiClaim &) = delete;
	MidiClaim &operator=(const MidiClaim &) = delete;

	const std::string &Name() const
	{
		return m_name;
	}

  private:
	std::string m_name;
	MidiWay m_way;
};
} // namespace Jettison::Input
