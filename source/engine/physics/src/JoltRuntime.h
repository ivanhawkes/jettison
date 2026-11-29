#pragma once

#include <Jolt/Jolt.h>

namespace Jettison::Physics::Detail
{
// Jolt's process-wide set-up, once, before the first physics world: its allocator, the factory and
// the types it creates shapes through, and its trace and assertion hooks routed to the engine's log
// and assertions. Undone at exit. Every physics world calls it.
void EnsureJolt();
} // namespace Jettison::Physics::Detail
