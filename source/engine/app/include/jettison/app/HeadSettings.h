#pragma once

#include <jettison/audio/AudioSystem.h>

namespace Jettison::Core
{
class Config;
}

namespace Jettison::App
{
// The head the player hears by with headphones on, as their settings hold it: audio.head by its name,
// and audio.head_size and audio.head_shadow in hundredths of what was measured. The first there is, as
// it was measured, for what is not set or is none.
Audio::Head SavedHead(const Core::Config &settings);

void KeepHead(Core::Config &settings, const Audio::Head &head);
} // namespace Jettison::App
