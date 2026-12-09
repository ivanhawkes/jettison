#pragma once

#include <miniaudio.h>

namespace Jettison::Audio
{
// The allocation callbacks miniaudio is given as an AudioSystem starts, so that a test can make its
// allocations fail (tests/AudioTests.cpp): a machine with memory does not run out of it on demand. All
// null, the default, is miniaudio's own allocator. Production code never sets it. Not thread safe while
// a test has it set.
ma_allocation_callbacks &MiniaudioAllocator();
} // namespace Jettison::Audio
