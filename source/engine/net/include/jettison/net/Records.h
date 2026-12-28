#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <vector>

namespace Jettison::Net
{
// The game's name for a thing, to one session. It is the thing's for as long as the session lives:
// given at once to another, the client takes the one for the other, since nothing is said to have left.
// It is told to the client, so a contact the player has not identified needs a number of its own, or
// the number says what it is.
enum class RecordId : std::uint32_t
{
};

// For a RecordRate's times: a thing sent only when its revision changes.
inline constexpr std::chrono::milliseconds kWhenChanged = std::chrono::milliseconds::max();

// How often a session would have a thing: a game's classes of thing are constants of this.
struct RecordRate
{
	// Between two sends, to the nearest update (ServerConfig::recordInterval); 0 is every update.
	std::chrono::milliseconds interval{};

	// Unsent for this long it is late, and goes ahead of all that is not. It holds while what is late
	// fits the budget; past that the weight decides, and waiting adds to it.
	std::chrono::milliseconds longest{};

	// Its share of a budget too small for everything: above 0.
	float weight{1.0f};
};

// A thing a session knows of. One known in two ways may be listed twice: it is one thing, at the
// shorter of each time, the greater weight and the greater revision.
struct KnownThing
{
	RecordId id{};
	RecordRate rate;

	// Changed by the game when the thing does what the client could not foresee (a turn, a shot, a
	// target taken) or is known better or worse: it is late there and then. It is not for a move the
	// client carries on by itself (Course.h): changed at every step for everything, all is late and
	// the rates say nothing, which the log says once at Debug.
	std::uint32_t revision{};
};

// A thing as a client is given it.
struct Record
{
	RecordId id{};

	// As the server's game encoded it; none for a thing that has left what the session knows.
	std::optional<std::vector<std::byte>> body;
};

// How long a thing that may begin to accelerate by agility (m/s2) stays within angle (radians) of where
// a client carries it, seen from distance (m): a rate's interval, by the angle of a pixel for an eye
// and by its resolution for a sensor. How fast it goes makes no odds, as the client carries that.
std::chrono::milliseconds UnseenFor(double distance, double agility, double angle);
} // namespace Jettison::Net
