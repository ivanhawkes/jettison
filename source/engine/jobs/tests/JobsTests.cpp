#include <jettison/jobs/IoWorker.h>
#include <jettison/jobs/WorkerPool.h>

#include <doctest/doctest.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <future>
#include <mutex>
#include <set>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

using Jettison::Jobs::IoWorker;
using Jettison::Jobs::WorkerPool;


TEST_CASE("Jobs: an empty worker drains and waits for nothing")
{
	IoWorker worker;
	worker.Drain();
	worker.WaitIdle();
}


TEST_CASE("Jobs: work runs on the worker, completions on the thread that drains, both in order")
{
	IoWorker worker;
	const std::thread::id main = std::this_thread::get_id();
	std::vector<int> ran;      // Written by the worker only.
	std::vector<int> finished; // Written by Drain's thread only.
	std::atomic<bool> offMain{true};
	for (int index = 0; index < 100; ++index)
	{
		worker.Enqueue(
		    [&, index]
		    {
			    if (std::this_thread::get_id() == main)
				    offMain = false;
			    ran.push_back(index);
		    },
		    [&, index]
		    {
			    CHECK(std::this_thread::get_id() == main);
			    finished.push_back(index);
		    });
	}
	worker.WaitIdle();

	// WaitIdle has synchronised with the worker, so its writes are visible here.
	CHECK(offMain);
	REQUIRE(ran.size() == 100);
	CHECK(finished.empty());
	worker.Drain();
	REQUIRE(finished.size() == 100);
	for (int index = 0; index < 100; ++index)
	{
		CHECK(ran[static_cast<std::size_t>(index)] == index);
		CHECK(finished[static_cast<std::size_t>(index)] == index);
	}
}


TEST_CASE("Jobs: work that throws skips its completion, and Drain rethrows it on the main thread")
{
	IoWorker worker;
	std::vector<std::string> finished;
	worker.Enqueue([] {}, [&] { finished.emplace_back("before"); });
	worker.Enqueue(
	    [] { throw std::runtime_error{"disk on fire"}; }, [&] { finished.emplace_back("failed"); });
	worker.Enqueue([] {}, [&] { finished.emplace_back("after"); });
	worker.WaitIdle();

	CHECK_THROWS_WITH_AS(worker.Drain(), "disk on fire", std::runtime_error);
	CHECK(finished == std::vector<std::string>{"before"});

	// The worker survived, and the next drain carries on where the last stopped.
	worker.Drain();
	CHECK(finished == std::vector<std::string>{"before", "after"});
	worker.Enqueue([] {}, [&] { finished.emplace_back("later"); });
	worker.WaitIdle();
	worker.Drain();
	CHECK(finished.back() == "later");
}


TEST_CASE("Jobs: a completion can enqueue more work, which completes in the next drain")
{
	IoWorker worker;
	int stage = 0;
	worker.Enqueue(
	    [] {},
	    [&]
	    {
		    stage = 1;
		    worker.Enqueue([] {}, [&] { stage = 2; });

		    // The new work finishes before this drain ends, as a fast worker's can: it still waits.
		    worker.WaitIdle();
	    });
	worker.WaitIdle();
	worker.Drain();
	CHECK(stage == 1);
	worker.WaitIdle();
	worker.Drain();
	CHECK(stage == 2);
}


TEST_CASE("Jobs: destruction finishes the item in progress and drops the rest")
{
	std::atomic<int> started{0};
	std::promise<void> release;
	const std::shared_future<void> released = release.get_future().share();
	std::thread releaser;
	{
		IoWorker worker;
		worker.Enqueue(
		    [&]
		    {
			    ++started;
			    released.wait();
		    },
		    [] { FAIL("no completion runs after destruction"); });
		for (int index = 0; index < 10; ++index)
			worker.Enqueue([&] { ++started; }, [] { FAIL("no completion runs after destruction"); });
		while (started.load() == 0)
			std::this_thread::yield();

		// The first item is running. It is let go 100 ms from now, by which time the destructor
		// below has requested stop: the margin is for a loaded machine under the sanitisers.
		releaser = std::thread{[&]
		                       {
			                       std::this_thread::sleep_for(std::chrono::milliseconds{100});
			                       release.set_value();
		                       }};
	}
	releaser.join();

	// The destructor joined after the first item, before any of the other ten began.
	CHECK(started.load() == 1);
}


TEST_CASE("Jobs: a worker pool runs every item of a loop once, on several threads, loop after loop")
{
	WorkerPool pool{4};
	CHECK(pool.Threads() == 4);
	constexpr std::size_t kItems = 10007;
	std::vector<int> runs(kItems, 0);
	std::mutex mutex;
	std::set<std::thread::id> threads;
	for (int loop = 0; loop < 50; ++loop)
		pool.ParallelFor(
		    kItems, 16,
		    [&](std::size_t begin, std::size_t end)
		    {
			    for (std::size_t item = begin; item < end; ++item)
				    ++runs[item];
			    const std::scoped_lock lock{mutex};
			    threads.insert(std::this_thread::get_id());
		    });
	CHECK(std::ranges::all_of(runs, [](int count) { return count == 50; }));
	CHECK(threads.size() > 1);

	// A loop of no items, or of one chunk, runs on the caller.
	pool.ParallelFor(0, 16, [](std::size_t, std::size_t) { FAIL("no item to run"); });
	std::thread::id ran;
	pool.ParallelFor(3, 16, [&](std::size_t, std::size_t) { ran = std::this_thread::get_id(); });
	CHECK(ran == std::this_thread::get_id());
}


TEST_CASE("Jobs: a worker pool rethrows a chunk's exception, and runs the next loop whole")
{
	WorkerPool pool{3};
	CHECK_THROWS_WITH_AS(
	    pool.ParallelFor(
	        1000, 10,
	        [](std::size_t begin, std::size_t)
	        {
		        if (begin == 500)
			        throw std::runtime_error("chunk 50");
	        }),
	    "chunk 50", std::runtime_error);
	std::atomic<std::size_t> items{0};
	pool.ParallelFor(1000, 10, [&](std::size_t begin, std::size_t end) { items += end - begin; });
	CHECK(items == 1000);
}


TEST_CASE("Jobs: a worker pool's threads take the chunks of a thread held up in its own")
{
	// Seat 1's first chunk waits for every other chunk, its own seat's included: the loop ends only if
	// the other threads take the rest of seat 1's block from its end.
	WorkerPool pool{4};
	constexpr std::size_t kChunks = 50;
	constexpr std::size_t kHeld = kChunks * 1 / 5;
	std::atomic<std::size_t> others{0};
	std::atomic<bool> timedOut{false};
	pool.ParallelFor(
	    kChunks, 1,
	    [&](std::size_t begin, std::size_t)
	    {
		    if (begin != kHeld)
		    {
			    ++others;
			    return;
		    }
		    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds{10};
		    while (others.load() != kChunks - 1)
		    {
			    if (std::chrono::steady_clock::now() > deadline)
			    {
				    timedOut = true;
				    return;
			    }
			    std::this_thread::yield();
		    }
	    });
	CHECK_FALSE(timedOut);
	CHECK(others == kChunks - 1);
}


TEST_CASE("Jobs: a worker pool of no threads runs a loop on the caller")
{
	WorkerPool pool{0};
	std::size_t items = 0;
	pool.ParallelFor(100, 7, [&](std::size_t begin, std::size_t end) { items += end - begin; });
	CHECK(items == 100);
}
