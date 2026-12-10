#pragma once

#include <optional>
#include <string_view>
#include <vector>

namespace Jettison::Platform
{
// The machine's cores, for pinning one thread to each: the work a thread does on a core leaves its
// data in that core's caches, and in the last-level cache its core shares with others (on a Ryzen
// 3900X, four caches of three cores each), so a thread kept on one core is likely to find the data it
// wrote there next frame, if it works on the same items again (docs/architecture.md, "Threading").

// One processor a physical core of those the calling thread may run on (its own affinity mask,
// sampled now, which a thread it starts inherits), the lowest-numbered of each, those sharing a
// last-level cache together: near's core first, then the rest of near's cache, then the other caches
// by number. Empty where the platform does not say, the mask cannot be read, or the platform's
// description of the cores is malformed. A thread pinned to one processor sees that processor alone.
// shortcut: Linux's sysfs only; Windows' GetLogicalProcessorInformationEx when the Windows build
// comes.
std::vector<unsigned> CoresByCache(std::optional<unsigned> near);

// The processor the calling thread runs on now, or nothing where the platform does not say.
std::optional<unsigned> CurrentProcessor();

// Keeps the calling thread on one processor; false where the platform refuses or cannot (a processor
// the process may run on can still be refused, as a container's policy does), and the thread then
// runs on where it was.
bool PinThread(unsigned processor);

// Names the calling thread for whatever reads it from the system: the profiler, the crash report, perf
// and a debugger. Linux keeps the first 15 bytes; a platform with no thread names keeps none.
void NameThread(std::string_view name);
} // namespace Jettison::Platform
