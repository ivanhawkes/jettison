#pragma once

#include <miniaudio.h>

namespace Jettison::Audio
{
// What miniaudio is given to pitch a sound with: its own linear resampler, whose every sample this
// gives to the bit, and in a fraction of the time, since it is what a mix spends most on. At a pitch of
// 1, which most sounds are at, its frames are copied, one late as they always were.
ma_resampler_config PitchResampler();
} // namespace Jettison::Audio
