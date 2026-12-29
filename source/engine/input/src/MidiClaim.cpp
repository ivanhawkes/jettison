#include "MidiClaim.h"

#include <format>
#include <map>
#include <mutex>
#include <stdexcept>
#include <utility>

namespace Jettison::Input
{
namespace
{
struct Held
{
	MidiWay way{MidiWay::Listen};
	int times{0};
};

// The machine's ports are the whole program's, however many inputs and outputs it has.
std::mutex g_mutex;
std::map<std::string, Held, std::less<>> g_held;
} // namespace


MidiClaim::MidiClaim(std::string_view name, MidiWay way) : m_name{name}, m_way{way}
{
	const std::scoped_lock lock{g_mutex};
	Held &held = g_held.try_emplace(m_name, Held{.way = way}).first->second;
	if (held.way != way)
		throw std::invalid_argument{std::format(
		    "MIDI port '{}' is {}, and one port is never both: what is sent to an instrument may come "
		    "back from it as if it were played",
		    name,
		    way == MidiWay::Send ? "listened to, so it is not sent to"
		                         : "sent to, so it is not listened to")};
	++held.times;
}


MidiClaim::~MidiClaim()
{
	if (m_name.empty())
		return;
	const std::scoped_lock lock{g_mutex};
	const auto held = g_held.find(m_name);
	if (held != g_held.end() && --held->second.times == 0)
		g_held.erase(held);
}


MidiClaim::MidiClaim(MidiClaim &&other) noexcept
    : m_name{std::exchange(other.m_name, {})}, m_way{other.m_way}
{
}
} // namespace Jettison::Input
