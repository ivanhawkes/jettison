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
// 3900X, four caches of three cores each), so a thread kept on one core finds its own data there
// next frame (docs/architecture.md, "Threading").

// A logical processor as the operating system numbers it, with the lowest-numbered processor of its
// physical core and of the last-level cache it shares.
struct Processor
{
	unsigned id{0};
	unsigned core{0};
	unsigned cache{0};
};

// One processor a physical core, the lowest-numbered of each, those sharing a last-level cache
// together: near's cache first, near's core first in it, then the others' by number. near is a
// processor id; an unknown one, or none, orders the caches by number.
std::vector<unsigned> OrderCores(std::span<const Processor> processors, std::optional<unsigned> near);

// The lowest processor of a list as Linux writes one in sysfs ("0-2,12-14", a newline after it),
// when the list is whole and names member, the processor whose file it is; nothing for a malformed,
// truncated or overflowing list. Its ranges are not expanded, so its numbers decide no allocation.
std::optional<unsigned> LowestInList(std::string_view list, unsigned member);

// The processors ids, read from a directory laid out as Linux's /sys/devices/system/cpu: a core by
// the lowest of its thread siblings, a last-level cache by the lowest sharing the highest-level data
// or unified cache the processor's cache directory describes, by each one's level and type, whatever
// its index. A processor whose caches are not described is a cache of its own. Empty when a list
// cannot be read, is malformed or leaves out its own processor, or a cache lacks its level or type.
std::vector<Processor> ReadProcessors(const std::filesystem::path &cpus, std::span<const unsigned> ids);

// The processors this process may run on (its affinity mask, sampled now), ordered by OrderCores
// around near; empty where the platform does not say or its description is refused
// (ReadProcessors). shortcut: Linux's sysfs only; Windows' GetLogicalProcessorInformationEx when the
// Windows build comes.
std::vector<unsigned> CoresByCache(std::optional<unsigned> near);

// The processor the calling thread runs on now, or nothing where the platform does not say.
std::optional<unsigned> CurrentProcessor();

// Keeps the calling thread on one processor; false where the platform refuses or cannot (a processor
// the process may run on can still be refused, as a container's policy does), and the thread then
// runs on where it was.
bool PinThread(unsigned processor);
} // namespace Jettison::Platform
