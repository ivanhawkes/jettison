#pragma once

#include <string>
#include <vector>

#include <jettison/script/Screens.h>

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

// An action its definition declares: the key the player has put it on went down, or the console was
// given it by the mod's name, with what values followed it. "Action.Pressed".
struct ActionPressed
{
	std::string name;
	std::vector<ScreenArgument> arguments;

	bool operator==(const ActionPressed &) const = default;
};

// No event: a shape for what one mod hands another where the game has none that fits, a list of texts
// and numbers. "Script.Values".
struct ScriptValues
{
	std::vector<ScreenArgument> values;

	bool operator==(const ScriptValues &) const = default;
};
} // namespace Jettison::Script
