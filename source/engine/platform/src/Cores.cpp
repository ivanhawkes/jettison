#include <jettison/platform/Cores.h>

#include <algorithm>
#include <charconv>
#include <fstream>
#include <map>
#include <set>
#include <string>
#include <string_view>
#include <system_error>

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


// A list of processors read, each with its own lowest: a core's siblings, or a cache's sharers.
struct Listed
{
	std::string list;
	unsigned lowest{0};


	bool operator==(const Listed &) const = default;
};


// Whether the processors read agree on the groups their lists make: those given one lowest wrote
// the same list, and every processor read that a list names has such a list and was given that
// list's lowest. A list one processor writes and another contradicts would otherwise merge two cores
// or caches, or split one. listed is by processor, as ids; a processor without such a list has none.
bool Agree(std::span<const unsigned> ids, std::span<const std::optional<Listed>> listed)
{
	std::map<unsigned, std::size_t> firstOfGroup;
	for (std::size_t index = 0; index < ids.size(); ++index)
	{
		if (!listed[index])
			continue;
		const auto [found, added] = firstOfGroup.try_emplace(listed[index]->lowest, index);
		if (!added)
		{
			if (listed[found->second]->list != listed[index]->list)
				return false;
			continue;
		}
		for (std::size_t other = 0; other < ids.size(); ++other)
			if (LowestInList(listed[index]->list, ids[other]) &&
			    (!listed[other] || listed[other]->lowest != listed[index]->lowest))
				return false;
	}
	return true;
}


// A cache among a processor's: its level and its type.
using CacheKey = std::pair<unsigned, std::string>;


// Every cache a processor's cache directory describes, by level and type, each entry checked and
// gathered before any is chosen, so the result is the same in any order the directory lists them:
// none when the directory is absent; nothing when an entry is malformed, two of one level and type
// disagree, or the directory cannot be listed to its end.
std::optional<std::map<CacheKey, Listed>> Caches(const std::filesystem::path &base, unsigned id)
{
	std::map<CacheKey, Listed> caches;
	std::error_code error;
	std::filesystem::directory_iterator entries{base / "cache", error};
	if (error == std::errc::no_such_file_or_directory)
		return caches;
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
		if (!level || !type || !shared || *level == 0 ||
		    (*type != "Data" && *type != "Unified" && *type != "Instruction"))
			return std::nullopt;
		const std::optional<unsigned> lowest = LowestInList(*shared, id);
		if (!lowest)
			return std::nullopt;
		const auto [found, added] = caches.try_emplace({*level, *type}, Listed{*shared, *lowest});
		if (!added && found->second.list != *shared)
			return std::nullopt;
	}
	if (error)
		return std::nullopt;
	return caches;
}


// The last-level cache of those described: the highest-level data or unified one, whatever its
// index (index3 on most machines; another where the second level is the last, or the indices are
// numbered otherwise), a data and a unified one at that level agreeing; with none, the core's own.
// Caches below that level may differ by type as they like.
std::optional<Listed> LastLevel(const std::map<CacheKey, Listed> &caches, unsigned core)
{
	const auto eligible = [](const CacheKey &key) { return key.second != "Instruction"; };
	unsigned top = 0;
	for (const auto &[key, listed] : caches)
		if (eligible(key))
			top = std::max(top, key.first);
	if (top == 0)
		return Listed{.list = {}, .lowest = core};
	std::optional<Listed> chosen;
	for (const auto &[key, listed] : caches)
		if (eligible(key) && key.first == top)
		{
			if (chosen && *chosen != listed)
				return std::nullopt;
			chosen = listed;
		}
	return chosen;
}
} // namespace


std::vector<Processor> ReadProcessors(const std::filesystem::path &cpus, std::span<const unsigned> ids)
{
	std::vector<std::optional<Listed>> siblings;
	std::vector<std::map<CacheKey, Listed>> caches;
	std::vector<std::optional<Listed>> lastLevels;
	siblings.reserve(ids.size());
	caches.reserve(ids.size());
	lastLevels.reserve(ids.size());
	std::set<CacheKey> keys;
	for (const unsigned id : ids)
	{
		const std::filesystem::path base = cpus / ("cpu" + std::to_string(id));
		const std::optional<std::string> list = Attribute(base / "topology" / "thread_siblings_list");
		const std::optional<unsigned> core = list ? LowestInList(*list, id) : std::nullopt;
		if (!core)
			return {};
		std::optional<std::map<CacheKey, Listed>> described = Caches(base, id);
		if (!described)
			return {};
		std::optional<Listed> lastLevel = LastLevel(*described, *core);
		if (!lastLevel)
			return {};
		for (const auto &[key, listed] : *described)
			keys.insert(key);
		siblings.emplace_back(Listed{*list, *core});
		caches.push_back(std::move(*described));
		lastLevels.push_back(std::move(lastLevel));
	}

	// Siblings, each cache by its level and type, and the caches chosen as the last level, each agree
	// among the processors: one processor's cache that names another names one the other describes
	// at the same level and of the same type.
	if (!Agree(ids, siblings) || !Agree(ids, lastLevels))
		return {};
	std::vector<std::optional<Listed>> atKey(ids.size());
	for (const CacheKey &key : keys)
	{
		for (std::size_t index = 0; index < ids.size(); ++index)
		{
			const auto found = caches[index].find(key);
			atKey[index] = found != caches[index].end() ? std::optional{found->second} : std::nullopt;
		}
		if (!Agree(ids, atKey))
			return {};
	}

	// A core's processors share its caches, every level and type of them: siblings that describe
	// different ones, at the last level or below it, contradict each other.
	std::map<unsigned, std::size_t> firstOfCore;
	std::vector<Processor> processors;
	processors.reserve(ids.size());
	for (std::size_t index = 0; index < ids.size(); ++index)
	{
		const unsigned core = siblings[index]->lowest;
		if (caches[firstOfCore.try_emplace(core, index).first->second] != caches[index])
			return {};
		processors.push_back({ids[index], core, lastLevels[index]->lowest});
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
	pthread_setname_np(pthread_self(), std::string{name.substr(0, kThreadNameBytes)}.c_str());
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
