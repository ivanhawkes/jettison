#include <jettison/platform/Cores.h>

#include <algorithm>
#include <charconv>
#include <fstream>
#include <map>
#include <string>
#include <string_view>
#include <system_error>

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


std::optional<unsigned> LowestInList(std::string_view list, unsigned member)
{
	if (list.ends_with('\n'))
		list.remove_suffix(1);
	const auto number = [&](unsigned &value)
	{
		const auto [end, error] = std::from_chars(list.data(), list.data() + list.size(), value);
		if (error != std::errc{})
			return false;
		list.remove_prefix(static_cast<std::size_t>(end - list.data()));
		return true;
	};
	std::optional<unsigned> lowest;
	bool named = false;
	for (;;)
	{
		unsigned first = 0;
		if (!number(first))
			return std::nullopt;
		unsigned last = first;
		if (!list.empty() && list.front() == '-')
		{
			list.remove_prefix(1);
			if (!number(last) || last < first)
				return std::nullopt;
		}
		lowest = std::min(lowest.value_or(first), first);
		named = named || (first <= member && member <= last);
		if (list.empty())
			return named ? lowest : std::nullopt;
		if (list.front() != ',')
			return std::nullopt;
		list.remove_prefix(1);
	}
}


namespace
{
std::optional<std::string> FirstLine(const std::filesystem::path &path)
{
	std::ifstream file{path};
	std::string line;
	if (!std::getline(file, line))
		return std::nullopt;
	return line;
}


bool Whole(std::string_view text, unsigned &value)
{
	const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
	return error == std::errc{} && end == text.data() + text.size();
}


std::optional<unsigned> LowestIn(const std::filesystem::path &path, unsigned member)
{
	const std::optional<std::string> line = FirstLine(path);
	return line ? LowestInList(*line, member) : std::nullopt;
}
} // namespace


std::vector<Processor> ReadProcessors(const std::filesystem::path &cpus, std::span<const unsigned> ids)
{
	std::vector<Processor> processors;
	processors.reserve(ids.size());
	for (const unsigned id : ids)
	{
		const std::filesystem::path base = cpus / ("cpu" + std::to_string(id));
		const std::optional<unsigned> core = LowestIn(base / "topology" / "thread_siblings_list", id);
		if (!core)
			return {};

		// The last-level cache is the highest data or unified one, whatever its index: index3 on most
		// machines, another where the second level is the last or the indices are numbered otherwise.
		// A directory that cannot be listed describes no cache.
		unsigned cache = *core;
		unsigned cacheLevel = 0;
		std::error_code error;
		for (const std::filesystem::directory_entry &cacheEntry :
		     std::filesystem::directory_iterator{base / "cache", error})
		{
			const std::filesystem::path &entry = cacheEntry.path();
			if (!entry.filename().string().starts_with("index"))
				continue;
			const std::optional<std::string> levelText = FirstLine(entry / "level");
			const std::optional<std::string> type = FirstLine(entry / "type");
			unsigned level = 0;
			if (!levelText || !type || !Whole(*levelText, level))
				return {};
			if ((*type != "Data" && *type != "Unified") || level <= cacheLevel)
				continue;
			const std::optional<unsigned> shared = LowestIn(entry / "shared_cpu_list", id);
			if (!shared)
				return {};
			cache = *shared;
			cacheLevel = level;
		}
		processors.push_back({id, *core, cache});
	}
	return processors;
}


#if defined(__linux__)
namespace
{
constexpr std::string_view kSysfsCpus = "/sys/devices/system/cpu";
} // namespace


std::vector<unsigned> CoresByCache(std::optional<unsigned> near)
{
	cpu_set_t allowed;
	CPU_ZERO(&allowed);
	if (sched_getaffinity(0, sizeof(allowed), &allowed) != 0)
		return {};
	std::vector<unsigned> ids;
	for (unsigned id = 0; id < CPU_SETSIZE; ++id)
		if (CPU_ISSET(id, &allowed) != 0)
			ids.push_back(id);
	return OrderCores(ReadProcessors(kSysfsCpus, ids), near);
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
