#include <jettison/platform/Cores.h>

#include <algorithm>
#include <charconv>
#include <fstream>
#include <map>
#include <string>

#if defined(__linux__)
#include <pthread.h>
#include <sched.h>
#endif

namespace Jettison::Platform
{
std::vector<unsigned> OrderCores(std::span<const Processor> processors, std::optional<unsigned> near)
{
	std::optional<Processor> nearest;
	if (near)
		for (const Processor &processor : processors)
			if (processor.id == *near)
				nearest = processor;

	// Each core once, by its lowest-numbered processor among those given, grouped by cache.
	std::map<unsigned, unsigned> lowestOfCore;
	std::map<unsigned, unsigned> cacheOfCore;
	for (const Processor &processor : processors)
	{
		const auto [found, added] = lowestOfCore.try_emplace(processor.core, processor.id);
		if (!added)
			found->second = std::min(found->second, processor.id);
		cacheOfCore[processor.core] = processor.cache;
	}
	struct Entry
	{
		bool otherCache;
		unsigned cache;
		bool otherCore;
		unsigned id;
		auto operator<=>(const Entry &) const = default;
	};
	std::vector<Entry> entries;
	for (const auto &[core, id] : lowestOfCore)
	{
		const unsigned cache = cacheOfCore[core];
		entries.push_back(
		    {nearest && cache != nearest->cache, cache, !nearest || core != nearest->core, id});
	}
	std::ranges::sort(entries);
	std::vector<unsigned> ordered;
	ordered.reserve(entries.size());
	for (const Entry &entry : entries)
		ordered.push_back(entry.id);
	return ordered;
}


std::vector<unsigned> ParseProcessorList(std::string_view list)
{
	std::vector<unsigned> processors;
	const auto number = [&](unsigned &value)
	{
		const auto [end, error] = std::from_chars(list.data(), list.data() + list.size(), value);
		if (error != std::errc{})
			return false;
		list.remove_prefix(static_cast<std::size_t>(end - list.data()));
		return true;
	};
	while (!list.empty() && list.front() != '\n')
	{
		unsigned first = 0;
		if (!number(first))
			break;
		unsigned last = first;
		if (!list.empty() && list.front() == '-')
		{
			list.remove_prefix(1);
			if (!number(last) || last < first)
				break;
		}
		for (unsigned processor = first; processor <= last; ++processor)
			processors.push_back(processor);
		if (list.empty() || list.front() != ',')
			break;
		list.remove_prefix(1);
	}
	return processors;
}


#if defined(__linux__)
namespace
{
// The lowest processor of a sysfs list file, or nothing when it cannot be read.
std::optional<unsigned> LowestIn(const std::string &path)
{
	std::ifstream file{path};
	std::string line;
	if (!std::getline(file, line))
		return std::nullopt;
	const std::vector<unsigned> processors = ParseProcessorList(line);
	if (processors.empty())
		return std::nullopt;
	return *std::ranges::min_element(processors);
}
} // namespace


std::vector<unsigned> CoresByCache(std::optional<unsigned> near)
{
	cpu_set_t allowed;
	CPU_ZERO(&allowed);
	if (sched_getaffinity(0, sizeof(allowed), &allowed) != 0)
		return {};
	std::vector<Processor> processors;
	for (unsigned id = 0; id < CPU_SETSIZE; ++id)
	{
		if (CPU_ISSET(id, &allowed) == 0)
			continue;
		const std::string base = "/sys/devices/system/cpu/cpu" + std::to_string(id);
		const std::optional<unsigned> core = LowestIn(base + "/topology/thread_siblings_list");
		if (!core)
			return {};

		// A machine with no third-level cache shares none: every core is a cache of its own.
		const std::optional<unsigned> cache = LowestIn(base + "/cache/index3/shared_cpu_list");
		processors.push_back({id, *core, cache.value_or(*core)});
	}
	return OrderCores(processors, near);
}


std::optional<unsigned> CurrentProcessor()
{
	const int processor = sched_getcpu();
	if (processor < 0)
		return std::nullopt;
	return static_cast<unsigned>(processor);
}


bool PinThread(unsigned processor)
{
	if (processor >= CPU_SETSIZE)
		return false;
	cpu_set_t set;
	CPU_ZERO(&set);
	CPU_SET(processor, &set);
	return pthread_setaffinity_np(pthread_self(), sizeof(set), &set) == 0;
}
#else
std::vector<unsigned> CoresByCache(std::optional<unsigned> /*near*/)
{
	return {};
}


std::optional<unsigned> CurrentProcessor()
{
	return std::nullopt;
}


bool PinThread(unsigned /*processor*/)
{
	return false;
}
#endif
} // namespace Jettison::Platform
