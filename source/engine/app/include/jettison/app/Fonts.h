#pragma once

#include <cstddef>

namespace Jettison::Ui
{
class UiSystem;
}

namespace Jettison::App
{
// Loads the shell's UI faces into the UI, as the shell does at its start: the engine's (Roboto for
// text and its italic for emphasis, Hack for figures, Droid Sans for a glyph none has), then the
// fallback faces a game or a mod supplies under fonts/ in the mounts above the engine's assets.
// Returns how many of those were loaded. Throws as UiSystem::LoadFont does for a face not found.
std::size_t LoadShellFonts(Ui::UiSystem &ui);
} // namespace Jettison::App
