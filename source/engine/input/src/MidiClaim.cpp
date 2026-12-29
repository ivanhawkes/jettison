#include "MidiClaim.h"

#include <format>
#include <map>
#include <mutex>
#include <stdexcept>

namespace Jettison::Input
{
namespace
{
struct Held
{
	MidiClock clock{MidiClock::Followed};
	int times{0};
};

// The machine's ports are the whole program's, however many inputs and outputs it has.
std::mutex g_mutex;
std::map<std::string, Held, std::less<>> g_held;
} // namespace


MidiClaim::MidiClaim(std::string_view name, MidiClock clock) : m_name{name}
{
	const std::scoped_lock lock{g_mutex};
	Held &held = g_held.try_emplace(m_name, Held{.clock = clock}).first->second;
	if (held.clock != clock)
		throw std::invalid_argument{std::format(
		    "MIDI port '{}' {}: gear may send back the clock it is sent, and the music would follow "
		    "itself",
		    name,
		    clock == MidiClock::Led ? "is sent no clock, since its own is followed"
		                            : "has no clock to follow, since it is sent ours")};
	++held.times;
}


MidiClaim::~MidiClaim()
{
	const std::scoped_lock lock{g_mutex};
	const auto held = g_held.find(m_name);
	if (--held->second.times == 0)
		g_held.erase(held);
}
} // namespace Jettison::Input
