#pragma once

#include <filesystem>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

namespace Jettison::Platform
{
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

// The processors ids, read from a directory laid out as Linux's /sys/devices/system/cpu, each from
// its own files alone: a core by the lowest of its thread siblings, a last-level cache by the lowest
// sharing the highest-level data or unified cache its cache directory describes, whatever its index;
// a processor whose cache directory is absent, or describes no such cache, is its core's cache. Of
// two at that level, the lower, so the directory's order changes nothing. Empty, so nothing is
// pinned, when an attribute is unreadable, of more than one line or malformed, a list leaves out its
// own processor, a cache is of level 0 or of no known type, or a directory cannot be listed to its
// end. Processors are not checked against each other: Linux sets every list from both ends, and its
// lists disagree only while a processor goes offline, when the pin to it is refused anyway
// (docs/decisions.md, "Topology is read as the kernel writes it").
std::vector<Processor> ReadProcessors(const std::filesystem::path &cpus, std::span<const unsigned> ids);
} // namespace Jettison::Platform
