#include <jettison/platform/Cores.h>

#include <doctest/doctest.h>

#include <algorithm>
#include <optional>
#include <set>
#include <thread>
#include <vector>

using namespace Jettison::Platform;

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
} // namespace


TEST_CASE("Cores: a sysfs list reads as its processors, ranges and single ones")
{
	CHECK(ParseProcessorList("0-2,12-14\n") == std::vector<unsigned>{0, 1, 2, 12, 13, 14});
	CHECK(ParseProcessorList("5") == std::vector<unsigned>{5});
	CHECK(ParseProcessorList("").empty());

	// A fault keeps what came before it.
	CHECK(ParseProcessorList("3,x") == std::vector<unsigned>{3});
	CHECK(ParseProcessorList("4-2").empty());
}


TEST_CASE("Cores: one processor a core, the caller's cache first and its core first in it")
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
}


TEST_CASE("Cores: this machine's cores are distinct processors it may run on")
{
	const std::vector<unsigned> cores = CoresByCache(CurrentProcessor());
	CHECK(std::set<unsigned>(cores.begin(), cores.end()).size() == cores.size());
	if (cores.empty())
		return;

	// On a thread of its own, so the suite's thread stays free to run anywhere.
	bool pinned = false;
	std::thread{[&] { pinned = PinThread(cores.front()) && CurrentProcessor() == cores.front(); }}
	    .join();
	CHECK(pinned);
}
