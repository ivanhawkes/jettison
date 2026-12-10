#include <jettison/platform/Cores.h>

#include <doctest/doctest.h>

#include <algorithm>
#include <array>
#include <filesystem>
#include <fstream>
#include <optional>
#include <set>
#include <string>
#include <thread>
#include <tuple>
#include <vector>

#if defined(__linux__)
#include <atomic>
#include <cerrno>
#include <dirent.h>
#include <dlfcn.h>
#include <pthread.h>
#include <sched.h>
#include <sstream>
#include <string_view>
#include <unistd.h>
#endif

using namespace Jettison::Platform;

#if defined(__linux__)
namespace
{
// While set, a directory read fails with EIO once it has given an entry: a cache directory that
// cannot be listed to its end.
std::atomic<bool> g_failAfterEntry{false};
std::atomic<bool> g_entryGiven{false};

// While set, the n-th entry listed named index0 to index2 is renamed index<order[n]>, so a case
// chooses the order a cache directory is read in, whatever order the file system keeps.
std::atomic<const char *> g_indexOrder{nullptr};
std::atomic<std::size_t> g_indexListed{0};
} // namespace


// Stands in for the C library's, which it calls, so a directory listing can fail part-way.
extern "C" dirent *readdir(DIR *directory)
{
	using Readdir = dirent *(*)(DIR *);
	static const auto real = reinterpret_cast<Readdir>(dlsym(RTLD_NEXT, "readdir"));
	if (g_failAfterEntry && g_entryGiven)
	{
		errno = EIO;
		return nullptr;
	}
	dirent *entry = real(directory);
	if (g_failAfterEntry && entry != nullptr && entry->d_name[0] != '.')
		g_entryGiven = true;
	const char *order = g_indexOrder;
	if (order != nullptr && entry != nullptr && std::string_view{entry->d_name}.size() == 6 &&
	    std::string_view{entry->d_name}.starts_with("index") && entry->d_name[5] >= '0' &&
	    entry->d_name[5] <= '2')
		entry->d_name[5] = order[g_indexListed++];
	return entry;
}
#endif

namespace
{
// A Ryzen 3900X as Linux numbers it: 12 cores in four caches of three, each core's second thread
// numbered 12 on.
std::vector<Processor> Ryzen3900X()
{
	std::vector<Processor> processors;
	for (unsigned id = 0; id < 24; ++id)
	{
		const unsigned core = id % 12;
		processors.push_back({id, core, core / 3 * 3});
	}
	return processors;
}


// A sysfs cpu directory of its own for a case, its files written as given (a path and its text).
std::filesystem::path Sysfs(
    const std::string &name, const std::vector<std::pair<std::string, std::string>> &files)
{
	const std::filesystem::path root = std::filesystem::temp_directory_path() /
	                                   ("jettison-cores-tests-" + std::to_string(getpid())) / name;
	std::filesystem::remove_all(root);
	for (const auto &[path, text] : files)
	{
		std::filesystem::create_directories((root / path).parent_path());
		std::ofstream{root / path} << text << '\n';
	}
	return root;
}
} // namespace


TEST_CASE("Cores: a sysfs list gives its lowest processor when it is whole and names its own")
{
	CHECK(LowestInList("0-2,12-14\n", 13) == 0u);
	CHECK(LowestInList("12-14,3", 3) == 3u);
	CHECK(LowestInList("5", 5) == 5u);

	// The highest number and the widest range are read without expanding them.
	CHECK(LowestInList("4294967295", 4294967295u) == 4294967295u);
	CHECK(LowestInList("0-4294967295\n", 7) == 0u);

	// Truncated, malformed, overflowing or leaving out its own processor: refused.
	CHECK_FALSE(LowestInList("0,", 0));
	CHECK_FALSE(LowestInList("0-", 0));
	CHECK_FALSE(LowestInList("0", 1));
	CHECK_FALSE(LowestInList("", 0));
	CHECK_FALSE(LowestInList("3,x", 3));
	CHECK_FALSE(LowestInList("4-2", 3));
	CHECK_FALSE(LowestInList("4294967296", 0));
	CHECK_FALSE(LowestInList("1 ", 1));
}


TEST_CASE("Cores: sysfs gives a core by its siblings and a cache by its level and type, any index")
{
	// Three cores, 1 and 2 sharing their second-level cache, the last level here, at index 2; the
	// instruction cache all three share at a higher level is not the one the data shares.
	const std::filesystem::path shared = Sysfs(
	    "shared-l2", {{"cpu0/topology/thread_siblings_list", "0"},
	                  {"cpu0/cache/index0/level", "1"},
	                  {"cpu0/cache/index0/type", "Data"},
	                  {"cpu0/cache/index0/shared_cpu_list", "0"},
	                  {"cpu0/cache/index1/level", "3"},
	                  {"cpu0/cache/index1/type", "Instruction"},
	                  {"cpu0/cache/index1/shared_cpu_list", "0-2"},
	                  {"cpu0/cache/index2/level", "2"},
	                  {"cpu0/cache/index2/type", "Unified"},
	                  {"cpu0/cache/index2/shared_cpu_list", "0"},
	                  {"cpu1/topology/thread_siblings_list", "1"},
	                  {"cpu1/cache/index1/level", "3"},
	                  {"cpu1/cache/index1/type", "Instruction"},
	                  {"cpu1/cache/index1/shared_cpu_list", "0-2"},
	                  {"cpu1/cache/index2/level", "2"},
	                  {"cpu1/cache/index2/type", "Unified"},
	                  {"cpu1/cache/index2/shared_cpu_list", "1-2"},
	                  {"cpu2/topology/thread_siblings_list", "2"},
	                  {"cpu2/cache/index1/level", "3"},
	                  {"cpu2/cache/index1/type", "Instruction"},
	                  {"cpu2/cache/index1/shared_cpu_list", "0-2"},
	                  {"cpu2/cache/index2/level", "2"},
	                  {"cpu2/cache/index2/type", "Unified"},
	                  {"cpu2/cache/index2/shared_cpu_list", "1-2"}});
	const std::vector<unsigned> ids{0, 1, 2};
	CHECK(OrderCores(ReadProcessors(shared, ids), 2u) == std::vector<unsigned>{2, 1, 0});

	// No cache described: each core is a cache of its own.
	const std::filesystem::path bare = Sysfs(
	    "no-caches", {{"cpu0/topology/thread_siblings_list", "0"},
	                  {"cpu1/topology/thread_siblings_list", "1"},
	                  {"cpu2/topology/thread_siblings_list", "2"}});
	CHECK(OrderCores(ReadProcessors(bare, ids), 2u) == std::vector<unsigned>{2, 0, 1});

	// A sibling list truncated, or one leaving out its own processor, refuses the whole: two cores
	// would otherwise be taken for one.
	for (const std::string siblings : {"0,", "0"})
		CHECK(ReadProcessors(
		          Sysfs(
		              "truncated", {{"cpu0/topology/thread_siblings_list", "0"},
		                            {"cpu1/topology/thread_siblings_list", siblings},
		                            {"cpu2/topology/thread_siblings_list", "2"}}),
		          ids)
		          .empty());

	// A cache without its type is refused too, rather than guessed at.
	CHECK(ReadProcessors(
	          Sysfs(
	              "untyped", {{"cpu0/topology/thread_siblings_list", "0"},
	                          {"cpu0/cache/index0/level", "2"},
	                          {"cpu0/cache/index0/shared_cpu_list", "0"}}),
	          std::vector<unsigned>{0})
	          .empty());
	std::filesystem::remove_all(shared.parent_path());
}


TEST_CASE("Cores: sysfs that is partial, contradicts itself or cannot be read to its end pins nothing")
{
	const std::vector<unsigned> two{0, 1};
	const auto refused = [](const std::filesystem::path &cpus, const std::vector<unsigned> &ids)
	{ return ReadProcessors(cpus, ids).empty(); };

	// An attribute of more than one line.
	CHECK(refused(
	    Sysfs(
	        "trailing-line", {{"cpu0/topology/thread_siblings_list", "0\nextra"},
	                          {"cpu1/topology/thread_siblings_list", "1"}}),
	    two));

	// Siblings that disagree: 1 names 0 as its sibling, which 0 does not.
	CHECK(refused(
	    Sysfs(
	        "one-way-siblings", {{"cpu0/topology/thread_siblings_list", "0"},
	                             {"cpu1/topology/thread_siblings_list", "0-1"}}),
	    two));

	// Cache metadata on 2 but not on its sibling 3: core 2 would be given two caches. With it on both,
	// core 2 shares 0's cache, and comes first around 2.
	std::vector<std::pair<std::string, std::string>> partial{
	    {"cpu0/topology/thread_siblings_list", "0"},
	    {"cpu2/topology/thread_siblings_list", "2-3"},
	    {"cpu3/topology/thread_siblings_list", "2-3"}};
	for (const char *cpu : {"cpu0", "cpu2"})
	{
		partial.emplace_back(std::string{cpu} + "/cache/index2/level", "3");
		partial.emplace_back(std::string{cpu} + "/cache/index2/type", "Unified");
		partial.emplace_back(std::string{cpu} + "/cache/index2/shared_cpu_list", "0,2-3");
	}
	const std::vector<unsigned> three{0, 2, 3};
	CHECK(refused(Sysfs("partial-cache", partial), three));
	partial.emplace_back("cpu3/cache/index2/level", "3");
	partial.emplace_back("cpu3/cache/index2/type", "Unified");
	partial.emplace_back("cpu3/cache/index2/shared_cpu_list", "0,2-3");
	CHECK(
	    OrderCores(ReadProcessors(Sysfs("whole-cache", partial), three), 2u) ==
	    std::vector<unsigned>{2, 0});

	// Siblings that agree, and caches whose lists agree, but 2 and its sibling 3 name different caches.
	CHECK(refused(
	    Sysfs(
	        "sibling-caches", {{"cpu0/topology/thread_siblings_list", "0"},
	                           {"cpu0/cache/index3/level", "3"},
	                           {"cpu0/cache/index3/type", "Unified"},
	                           {"cpu0/cache/index3/shared_cpu_list", "0,2"},
	                           {"cpu2/topology/thread_siblings_list", "2-3"},
	                           {"cpu2/cache/index3/level", "3"},
	                           {"cpu2/cache/index3/type", "Unified"},
	                           {"cpu2/cache/index3/shared_cpu_list", "0,2"},
	                           {"cpu3/topology/thread_siblings_list", "2-3"},
	                           {"cpu3/cache/index3/level", "3"},
	                           {"cpu3/cache/index3/type", "Unified"},
	                           {"cpu3/cache/index3/shared_cpu_list", "3"}}),
	    three));

	// A cache of no known type.
	CHECK(refused(
	    Sysfs(
	        "bad-type", {{"cpu0/topology/thread_siblings_list", "0"},
	                     {"cpu0/cache/index0/level", "3"},
	                     {"cpu0/cache/index0/type", "Unifi"},
	                     {"cpu0/cache/index0/shared_cpu_list", "0"}}),
	    std::vector<unsigned>{0}));

	// A malformed list at the lower level, whichever index holds it, so in either order the directory
	// lists them.
	for (const auto &[lower, higher] : {std::pair{"index0", "index1"}, std::pair{"index1", "index0"}})
	{
		std::vector<std::pair<std::string, std::string>> files;
		for (const std::string cpu : {"0", "1"})
		{
			files.emplace_back("cpu" + cpu + "/topology/thread_siblings_list", cpu);
			const std::string cache = "cpu" + cpu + "/cache/";
			files.emplace_back(cache + lower + "/level", "1");
			files.emplace_back(cache + lower + "/type", "Unified");
			files.emplace_back(cache + lower + "/shared_cpu_list", cpu + ",");
			files.emplace_back(cache + higher + "/level", "2");
			files.emplace_back(cache + higher + "/type", "Unified");
			files.emplace_back(cache + higher + "/shared_cpu_list", "0-1");
		}
		CHECK(refused(Sysfs(std::string{"lower-"} + lower, files), two));
	}

	// Two caches of one level and type that disagree, beside a higher one that does not: refused
	// whichever the directory lists first.
	std::vector<std::pair<std::string, std::string>> twoFirsts{
	    {"cpu0/topology/thread_siblings_list", "0"},
	    {"cpu1/topology/thread_siblings_list", "1"},
	    {"cpu0/cache/index0/level", "1"},
	    {"cpu0/cache/index0/type", "Unified"},
	    {"cpu0/cache/index0/shared_cpu_list", "0"},
	    {"cpu0/cache/index1/level", "1"},
	    {"cpu0/cache/index1/type", "Unified"},
	    {"cpu0/cache/index1/shared_cpu_list", "0-1"},
	    {"cpu0/cache/index2/level", "2"},
	    {"cpu0/cache/index2/type", "Unified"},
	    {"cpu0/cache/index2/shared_cpu_list", "0-1"},
	    {"cpu1/cache/index3/level", "2"},
	    {"cpu1/cache/index3/type", "Unified"},
	    {"cpu1/cache/index3/shared_cpu_list", "0-1"}};
	const std::filesystem::path twoFirstsRoot = Sysfs("two-firsts", twoFirsts);
#if defined(__linux__)
	for (const char *order : {"012", "201"})
	{
		g_indexListed = 0;
		g_indexOrder = order;
		const bool orderRefused = refused(twoFirstsRoot, two);
		g_indexOrder = nullptr;
		CHECK(g_indexListed.load() >= 2u);
		CHECK(orderRefused);
	}
#else
	CHECK(refused(twoFirstsRoot, two));
#endif

	// One cache list named by two processors at different levels: 0's third level is 1's second.
	CHECK(refused(
	    Sysfs(
	        "other-level", {{"cpu0/topology/thread_siblings_list", "0"},
	                        {"cpu1/topology/thread_siblings_list", "1"},
	                        {"cpu0/cache/index0/level", "3"},
	                        {"cpu0/cache/index0/type", "Unified"},
	                        {"cpu0/cache/index0/shared_cpu_list", "0-1"},
	                        {"cpu1/cache/index0/level", "2"},
	                        {"cpu1/cache/index0/type", "Unified"},
	                        {"cpu1/cache/index0/shared_cpu_list", "0-1"}}),
	    two));

	// A last level that agrees above a first that does not: 1's first-level cache names 0, whose
	// does not name 1.
	std::vector<std::pair<std::string, std::string>> oneWay{
	    {"cpu0/topology/thread_siblings_list", "0"}, {"cpu1/topology/thread_siblings_list", "1"}};
	for (const std::string cpu : {"0", "1"})
	{
		const std::string cache = "cpu" + cpu + "/cache/";
		oneWay.emplace_back(cache + "index0/level", "1");
		oneWay.emplace_back(cache + "index0/type", "Unified");
		oneWay.emplace_back(cache + "index0/shared_cpu_list", cpu == "0" ? "0" : "0-1");
		oneWay.emplace_back(cache + "index1/level", "3");
		oneWay.emplace_back(cache + "index1/type", "Unified");
		oneWay.emplace_back(cache + "index1/shared_cpu_list", "0-1");
	}
	CHECK(refused(Sysfs("one-way-first", oneWay), two));

	// The caches of a sysfs given as (level, type, list) by processor, each processor its own core
	// unless siblings are given.
	using Cache = std::tuple<std::string, std::string, std::string>;
	const auto described = [](const std::string &name, const std::vector<std::string> &siblingLists,
	                          const std::vector<std::vector<Cache>> &cachesOf)
	{
		std::vector<std::pair<std::string, std::string>> files;
		for (std::size_t cpu = 0; cpu < cachesOf.size(); ++cpu)
		{
			const std::string base = "cpu" + std::to_string(cpu) + "/";
			files.emplace_back(base + "topology/thread_siblings_list", siblingLists[cpu]);
			for (std::size_t index = 0; index < cachesOf[cpu].size(); ++index)
			{
				const auto &[level, type, list] = cachesOf[cpu][index];
				const std::string entry = base + "cache/index" + std::to_string(index) + "/";
				files.emplace_back(entry + "level", level);
				files.emplace_back(entry + "type", type);
				files.emplace_back(entry + "shared_cpu_list", list);
			}
		}
		return Sysfs(name, files);
	};

	// A private first-level data cache, a shared first-level unified one and a shared third level: the
	// first level's two types differ, which is no matter below the last level, chosen as the third.
	const std::filesystem::path lowerTypes = described(
	    "lower-types", {"0", "1"},
	    {{{"1", "Data", "0"}, {"1", "Unified", "0-1"}, {"3", "Unified", "0-1"}},
	     {{"1", "Data", "1"}, {"1", "Unified", "0-1"}, {"3", "Unified", "0-1"}}});
	const std::vector<Processor> lower = ReadProcessors(lowerTypes, two);
	REQUIRE(lower.size() == 2);
	CHECK(lower[0].cache == lower[1].cache);

	// The same disagreement at the last level: refused.
	CHECK(refused(
	    described(
	        "last-level-types", {"0", "1"},
	        {{{"3", "Data", "0"}, {"3", "Unified", "0-1"}},
	         {{"3", "Data", "1"}, {"3", "Unified", "0-1"}}}),
	    two));

	// Siblings, sharing their third level, whose first-level data caches are each their own.
	CHECK(refused(
	    described(
	        "split-sibling-first", {"0-1", "0-1"},
	        {{{"1", "Data", "0"}, {"3", "Unified", "0-1"}},
	         {{"1", "Data", "1"}, {"3", "Unified", "0-1"}}}),
	    two));

	// A cache of level 0, alone or below a last level that is whole.
	CHECK(refused(
	    described("level-zero", {"0", "1"}, {{{"0", "Data", "0-1"}}, {{"0", "Data", "0-1"}}}), two));
	CHECK(refused(
	    described(
	        "level-zero-below", {"0", "1"},
	        {{{"0", "Data", "0"}, {"3", "Unified", "0-1"}},
	         {{"0", "Data", "1"}, {"3", "Unified", "0-1"}}}),
	    two));

#if defined(__linux__)
	// A cache directory whose listing fails after its first entry.
	const std::filesystem::path failing = Sysfs(
	    "listing-fails", {{"cpu0/topology/thread_siblings_list", "0"},
	                      {"cpu0/cache/index0/level", "1"},
	                      {"cpu0/cache/index0/type", "Data"},
	                      {"cpu0/cache/index0/shared_cpu_list", "0"},
	                      {"cpu0/cache/index1/level", "2"},
	                      {"cpu0/cache/index1/type", "Unified"},
	                      {"cpu0/cache/index1/shared_cpu_list", "0"}});
	g_entryGiven = false;
	g_failAfterEntry = true;
	std::vector<Processor> listed{{}};
	CHECK_NOTHROW(listed = ReadProcessors(failing, std::vector<unsigned>{0}));
	g_failAfterEntry = false;
	CHECK(g_entryGiven);
	CHECK(listed.empty());
	std::filesystem::remove_all(failing.parent_path());
#endif
}


TEST_CASE("Cores: one processor a core, the caller's core first, then the rest of its cache")
{
	const std::vector<Processor> processors = Ryzen3900X();
	CHECK(
	    OrderCores(processors, std::nullopt) ==
	    std::vector<unsigned>{0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11});

	// The caller on core 7's second thread: core 7, then its cache's others, then the caches by number.
	CHECK(OrderCores(processors, 19u) == std::vector<unsigned>{7, 6, 8, 0, 1, 2, 3, 4, 5, 9, 10, 11});

	// A process kept off some processors orders only those it has.
	std::vector<Processor> some;
	std::ranges::copy_if(
	    processors, std::back_inserter(some),
	    [](const Processor &processor) { return processor.id % 12 >= 4; });
	CHECK(OrderCores(some, 4u) == std::vector<unsigned>{4, 5, 6, 7, 8, 9, 10, 11});
	CHECK(OrderCores(some, 99u) == std::vector<unsigned>{4, 5, 6, 7, 8, 9, 10, 11});

	// near's core first even where its processors name different caches.
	const std::vector<Processor> split{{0, 0, 0}, {2, 2, 0}, {3, 2, 3}};
	CHECK(OrderCores(split, 2u).front() == 2u);
}


TEST_CASE("Cores: this machine's cores are distinct processors it may run on, a pin kept or refused")
{
	const std::vector<unsigned> cores = CoresByCache(CurrentProcessor());
	CHECK(std::set<unsigned>(cores.begin(), cores.end()).size() == cores.size());
#if defined(__linux__)
	CHECK_FALSE(PinThread(CPU_SETSIZE));

	// A mask the platform will not give is no topology: nothing is pinned.
	cpu_set_t allowed;
	CPU_ZERO(&allowed);
	if (sched_getaffinity(0, sizeof(allowed), &allowed) != 0)
	{
		CHECK(cores.empty());
		return;
	}
	for (const unsigned core : cores)
		CHECK(CPU_ISSET(core, &allowed) != 0);
	if (cores.empty())
		return;

	// The processor past the highest this machine could ever have, if a set can name it: a pin to it
	// is refused by the system.
	std::optional<unsigned> absent;
	std::ifstream possibleFile{"/sys/devices/system/cpu/possible"};
	std::string possible;
	if (std::getline(possibleFile, possible))
	{
		std::ranges::replace(possible, '-', ' ');
		std::ranges::replace(possible, ',', ' ');
		std::istringstream numbers{possible};
		unsigned highest = 0;
		for (unsigned number = 0; numbers >> number;)
			highest = std::max(highest, number);
		if (highest + 1 < CPU_SETSIZE)
			absent = highest + 1;
	}

	// On a thread of its own, so the suite's thread stays free to run anywhere. The platform may refuse
	// a pin to a processor the process may run on, so where the pin is placed is checked only where it
	// took; the thread runs on after either refusal, where it was.
	bool pinned = false;
	bool placed = false;
	bool refused = true;
	bool ranOn = false;
	std::thread{[&]
	            {
		            pinned = PinThread(cores.front());
		            placed = !pinned || CurrentProcessor() == cores.front();
		            if (absent)
			            refused = !PinThread(*absent);
		            ranOn = !pinned || CurrentProcessor() == cores.front();
	            }}
	    .join();
	CHECK(placed);
	CHECK(refused);
	CHECK(ranOn);
#endif
}


TEST_CASE("Cores: a thread names itself, and a long name keeps what Linux keeps")
{
#if defined(__linux__)
	std::array<char, 64> named{};
	std::array<char, 64> cut{};
	std::thread{[&]
	            {
		            NameThread("pool 3");
		            pthread_getname_np(pthread_self(), named.data(), named.size());
		            NameThread("a name longer than Linux keeps");
		            pthread_getname_np(pthread_self(), cut.data(), cut.size());
	            }}
	    .join();
	CHECK(std::string_view{named.data()} == "pool 3");
	CHECK(std::string_view{cut.data()} == "a name longer t");
#endif
}
