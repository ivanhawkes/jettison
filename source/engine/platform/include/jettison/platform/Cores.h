#pragma once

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

// The processors of a list as Linux writes one in sysfs ("0-2,12-14"); a malformed list gives
// what was read before the fault.
std::vector<unsigned> ParseProcessorList(std::string_view list);

// This process's processors, ordered by OrderCores around near; empty where the platform does not
// say (shortcut: Linux's sysfs only; Windows' GetLogicalProcessorInformationEx when the Windows
// build comes).
std::vector<unsigned> CoresByCache(std::optional<unsigned> near);

// The processor the calling thread runs on now, or nothing where the platform does not say.
std::optional<unsigned> CurrentProcessor();

// Keeps the calling thread on one processor; false where the platform refuses or cannot.
bool PinThread(unsigned processor);
} // namespace Jettison::Platform
