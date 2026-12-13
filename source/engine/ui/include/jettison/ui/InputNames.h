#pragma once

#include <string>

#include <jettison/input/Actions.h>

namespace Jettison::Ui
{
class StringTable;

// An input in the player's words, from the string table's input.* (docs/ui.md, "Naming an input"): a
// letter, a digit or an F-key as itself, the rest by its name in the settings (Key.Space), a stick's or
// the mouse's axis with the way it is moved. A joystick's are numbered as the settings number them.
std::string InputName(const StringTable &strings, const Input::HeardInput &input);
} // namespace Jettison::Ui
