#pragma once

#include <string>

namespace Jettison::Script
{
// The host's own events, registered with Reflect as the names they have in a definition's events, and
// each given to the script it is of alone. Those of a script's screens are in Screens.h.

// The script's handlers may act from now on: at the first ScriptHost::Advance after its instance is
// made, as it loads, as its module is loaded again and as a save is loaded, when what it held and its
// timers are gone. Not after a trap, which would trap again. "Script.Ready".
struct ScriptReady
{
};

// A timer the script started is due. "Time.Due".
struct TimerDue
{
	std::string name;

	bool operator==(const TimerDue &) const = default;
};
} // namespace Jettison::Script
