#pragma once

#include <filesystem>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

namespace Jettison::Platform
{
// The machine's cores, for pinning one thread to each: the work a thread does on a core leaves its
// data in that core's caches, and in the last-level cache its core shares with others (on a Ryzen
// 3900X, four caches of three cores each), so a thread kept on one core is likely to find the data it
// wrote there next frame, if it works on the same items again (docs/architecture.md, "Threading").

// A logical processor as the operating system numbers it, with the lowest-numbered processor of its
// physical core and of the last-level cache it shares.
struct Processor
{
	unsigned id{0};
	unsigned core{0};
	unsigned cache{0};
};

// One processor a physical core, the lowest-numbered of each, those sharing a last-level cache
// together: near's core first, then the rest of near's cache, then the other caches by number. near
// is a processor id; an unknown one, or none, orders the caches by number.
std::vector<unsigned> OrderCores(std::span<const Processor> processors, std::optional<unsigned> near);

// The lowest processor of a list as Linux writes one in sysfs ("0-2,12-14", a newline after it),
// when the list is whole and names member, the processor whose file it is; nothing for a malformed,
// truncated or overflowing list. Its ranges are not expanded, so its numbers decide no allocation.
std::optional<unsigned> LowestInList(std::string_view list, unsigned member);

// The processors ids, read from a directory laid out as Linux's /sys/devices/system/cpu: a core by
// the lowest of its thread siblings, a last-level cache by the lowest sharing the highest-level data
// or unified cache the processor's cache directory describes, by each one's level and type, whatever
// its index. A processor whose cache directory is absent is a cache of its own. Empty, so nothing is
// pinned, on any description it cannot trust: an attribute unreadable, of more than one line or
// malformed; a list that leaves out its own processor; a cache of level 0 or of no known type; a
// directory that cannot be listed to its end; two caches of one level and type, or a data and a
// unified one at the last level, that disagree; or processors that disagree, one's list naming
// another that has no such list at the same level and type or names a different group, or two
// siblings describing different caches at any level and type. The directory's order changes nothing.
std::vector<Processor> ReadProcessors(const std::filesystem::path &cpus, std::span<const unsigned> ids);

// The processors the calling thread may run on (its own affinity mask, sampled now, which a thread
// it starts inherits), ordered by OrderCores around near; empty where the platform does not say, the
// mask cannot be read, or the description is refused (ReadProcessors). A thread pinned to one
// processor sees that processor alone. shortcut: Linux's sysfs only; Windows'
// GetLogicalProcessorInformationEx when the Windows build comes.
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
