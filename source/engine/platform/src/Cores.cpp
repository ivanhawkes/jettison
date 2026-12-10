#include <jettison/platform/Cores.h>

#include <algorithm>
#include <charconv>
#include <fstream>
#include <map>
#include <string>
#include <string_view>
#include <system_error>

#include "Processors.h"

#if defined(__linux__)
#include <pthread.h>
#include <sched.h>

#include <jettison/core/Text.h>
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

	// near's core first whatever its cache's number, so no worker is put on it.
	struct Entry
	{
		bool otherCore;
		bool otherCache;
		unsigned cache;
		unsigned id;
		auto operator<=>(const Entry &) const = default;
	};
	std::vector<Entry> entries;
	for (const auto &[core, id] : lowestOfCore)
	{
		const unsigned cache = cacheOfCore[core];
		entries.push_back(
		    {!nearest || core != nearest->core, nearest && cache != nearest->cache, cache, id});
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
// The most bytes a sysfs attribute is read for: the kernel writes one within a page.
constexpr std::size_t kAttributeBytes = 4096;


// A sysfs attribute's text without its closing newline; nothing when it cannot be read, is longer
// than a page, or holds more than one line.
std::optional<std::string> Attribute(const std::filesystem::path &path)
{
	std::ifstream file{path, std::ios::binary};
	if (!file)
		return std::nullopt;
	std::string text(kAttributeBytes + 1, '\0');
	file.read(text.data(), static_cast<std::streamsize>(text.size()));
	if (file.bad())
		return std::nullopt;
	text.resize(static_cast<std::size_t>(file.gcount()));
	if (text.size() > kAttributeBytes)
		return std::nullopt;
	if (text.ends_with('\n'))
		text.pop_back();
	if (text.find('\n') != std::string::npos)
		return std::nullopt;
	return text;
}


// The lowest processor sharing the highest-level data or unified cache a processor's cache directory
// describes; the core's when the directory is absent or describes none. Every entry is checked before
// one is chosen, so a malformed one is refused wherever the directory lists it.
std::optional<unsigned> LastLevelCache(const std::filesystem::path &base, unsigned id, unsigned core)
{
	unsigned top = 0;
	unsigned chosen = core;
	std::error_code error;
	std::filesystem::directory_iterator entries{base / "cache", error};
	if (error == std::errc::no_such_file_or_directory)
		return core;
	for (; !error && entries != std::filesystem::directory_iterator{}; entries.increment(error))
	{
		const std::filesystem::path &entry = entries->path();
		if (!entry.filename().string().starts_with("index"))
			continue;
		const std::optional<std::string> levelText = Attribute(entry / "level");
		const std::optional<std::string> type = Attribute(entry / "type");
		const std::optional<std::string> shared = Attribute(entry / "shared_cpu_list");
		const std::optional<unsigned> level =
		    levelText ? Core::ParseNumber<unsigned>(*levelText) : std::nullopt;
		const std::optional<unsigned> lowest = shared ? LowestInList(*shared, id) : std::nullopt;
		if (!level || !type || !lowest || *level == 0 ||
		    (*type != "Data" && *type != "Unified" && *type != "Instruction"))
			return std::nullopt;
		if (*type == "Instruction" || *level < top)
			continue;
		chosen = *level > top ? *lowest : std::min(chosen, *lowest);
		top = *level;
	}
	if (error)
		return std::nullopt;
	return chosen;
}
} // namespace


std::vector<Processor> ReadProcessors(const std::filesystem::path &cpus, std::span<const unsigned> ids)
{
	std::vector<Processor> processors;
	processors.reserve(ids.size());
	for (const unsigned id : ids)
	{
		const std::filesystem::path base = cpus / ("cpu" + std::to_string(id));
		const std::optional<std::string> siblings =
		    Attribute(base / "topology" / "thread_siblings_list");
		const std::optional<unsigned> core = siblings ? LowestInList(*siblings, id) : std::nullopt;
		const std::optional<unsigned> cache = core ? LastLevelCache(base, id, *core) : std::nullopt;
		if (!cache)
			return {};
		processors.push_back({id, *core, *cache});
	}
	return processors;
}


#if defined(__linux__)
namespace
{
constexpr std::string_view kSysfsCpus = "/sys/devices/system/cpu";

// The longest thread name Linux keeps, its 16 bytes less the terminator; a longer one is refused.
constexpr std::size_t kThreadNameBytes = 15;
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


void NameThread(std::string_view name)
{
	// Its result is not looked at: what reads the name (Cores.h) shows a thread without one, and the
	// only failure Linux gives for the calling thread, ERANGE for a name past kThreadNameBytes, the
	// cut rules out.
	(void)pthread_setname_np(pthread_self(), std::string{name.substr(0, kThreadNameBytes)}.c_str());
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


void NameThread(std::string_view /*name*/)
{
}
#endif
} // namespace Jettison::Platform
