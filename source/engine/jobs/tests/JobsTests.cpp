#include <jettison/jobs/IoWorker.h>
#include <jettison/jobs/WorkerPool.h>

#include <doctest/doctest.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <functional>
#include <future>
#include <limits>
#include <memory>
#include <mutex>
#include <semaphore>
#include <set>
#include <stdexcept>
#include <string>
#include <system_error>
#include <thread>
#include <utility>
#include <vector>

using Jettison::Jobs::IoWorker;
using Jettison::Jobs::WorkerPool;

namespace
{
// Runs work on a thread that owns it outright, for a case that must not hang: the case waits on the
// result with a deadline, and a thread that outlives a failed case touches nothing the case freed.
std::future<bool> Detached(std::function<bool()> work)
{
	std::packaged_task<bool()> task{std::move(work)};
	std::future<bool> result = task.get_future();
	std::thread{std::move(task)}.detach();
	return result;
}
} // namespace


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


TEST_CASE("Jobs: a worker pool's owner takes its block from the front and another from the back")
{
	// One worker: the caller's block is chunks 0 and 1, the worker's 2 to 4. The caller holds chunk 0
	// until the worker is in chunk 2, the front of its block, and the worker holds chunk 2 until the
	// caller, done with its own, is in chunk 4, the back of the worker's: then both reach for chunk 3,
	// and one of them runs it.
	WorkerPool pool{1};
	constexpr std::size_t kChunks = 5;
	const std::thread::id caller = std::this_thread::get_id();
	for (int loop = 0; loop < 100; ++loop)
	{
		std::array<std::atomic<int>, kChunks> runs{};
		std::array<std::thread::id, kChunks> ranOn{};
		std::atomic<bool> ownerIn{false};
		std::atomic<bool> contenderIn{false};
		std::atomic<bool> timedOut{false};
		const auto await = [&](const std::atomic<bool> &flag)
		{
			const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds{10};
			while (!flag.load())
				if (std::chrono::steady_clock::now() > deadline)
				{
					timedOut = true;
					return;
				}
				else
					std::this_thread::yield();
		};
		pool.ParallelFor(
		    kChunks, 1,
		    [&](std::size_t chunk, std::size_t)
		    {
			    // The first to run a chunk records where; a second run is only counted, so a scheduler
			    // that ran one twice fails the count below rather than racing on the record.
			    if (runs.at(chunk).fetch_add(1) == 0)
				    ranOn.at(chunk) = std::this_thread::get_id();
			    if (chunk == 0)
				    await(ownerIn);
			    else if (chunk == 2)
			    {
				    ownerIn = true;
				    await(contenderIn);
			    }
			    else if (chunk == 4)
				    contenderIn = true;
		    });
		REQUIRE_FALSE(timedOut);
		CHECK(ranOn[0] == caller);
		CHECK(ranOn[1] == caller);
		CHECK(ranOn[2] != caller);
		CHECK(ranOn[4] == caller);
		for (const std::atomic<int> &ran : runs)
			CHECK(ran == 1);
	}
}


TEST_CASE("Jobs: a worker pool's caller runs each loop's first chunk")
{
	// A worker done with its own chunk would otherwise take the caller's first, which it can reach
	// before the caller does: it did in 544 of 30,000 such loops (round 1 of J75's review).
	WorkerPool pool{4};
	const std::thread::id caller = std::this_thread::get_id();
	std::atomic<int> elsewhere{0};
	for (int loop = 0; loop < 10000; ++loop)
		pool.ParallelFor(
		    2, 1,
		    [&](std::size_t begin, std::size_t)
		    {
			    if (begin == 0 && std::this_thread::get_id() != caller)
				    ++elsewhere;
		    });
	CHECK(elsewhere == 0);
}


TEST_CASE("Jobs: a worker that missed its loops takes no seat in a later loop with none for it")
{
	// Both workers are held before they first wait, through 100 loops of three chunks, which the
	// caller runs alone. Then, in a loop of two, whose seats are the caller's and the first worker's,
	// the second is let go, and the caller holds chunk 0 until the second has been told whether it was
	// let in: its wakes from the loops it missed are one, and admit it to nothing.
	std::binary_semaphore firstGo{0};
	std::binary_semaphore secondGo{0};
	std::atomic<int> secondLetIn{-1};
	const WorkerPool::Start start = [&](std::size_t worker, WorkerPool::Serve serve)
	{
		return std::jthread{[&, worker, serve = std::move(serve)](std::stop_token stop)
		                    {
			                    (worker == 0 ? firstGo : secondGo).acquire();
			                    serve(std::move(stop));
		                    }};
	};
	const WorkerPool::Admitted admitted = [&](std::size_t worker, bool letIn)
	{
		if (worker == 1 && secondLetIn.load() == -1)
			secondLetIn = letIn ? 1 : 0;
	};
	WorkerPool pool{2, start, admitted};
	std::atomic<std::size_t> items{0};
	for (int loop = 0; loop < 100; ++loop)
		pool.ParallelFor(3, 1, [&](std::size_t begin, std::size_t end) { items += end - begin; });
	CHECK(items == 300);

	const std::thread::id caller = std::this_thread::get_id();
	std::thread::id ranSecond;
	bool timedOut = false;
	pool.ParallelFor(
	    2, 1,
	    [&](std::size_t begin, std::size_t)
	    {
		    if (begin != 0)
		    {
			    ranSecond = std::this_thread::get_id();
			    return;
		    }
		    secondGo.release();
		    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds{10};
		    while (secondLetIn.load() == -1)
			    if (std::chrono::steady_clock::now() > deadline)
			    {
				    timedOut = true;
				    return;
			    }
			    else
				    std::this_thread::yield();
	    });

	// Let go before anything here can end the case, so the pool's destructor can join it.
	firstGo.release();
	CHECK_FALSE(timedOut);
	CHECK(secondLetIn == 0);
	CHECK(ranSecond == caller);
}


TEST_CASE("Jobs: a worker pool whose second worker cannot start stops the first and throws")
{
	// Worker 1 fails to start: worker 0, started and waiting, must be stopped and joined. Then a
	// starter that starts worker 1's thread itself and throws before handing it over: that thread
	// stops as it is destroyed, the pool never having had it to stop.
	const WorkerPool::Start notStarted = [](std::size_t worker, WorkerPool::Serve serve)
	{
		if (worker == 1)
			throw std::system_error{std::make_error_code(std::errc::resource_unavailable_try_again)};
		return std::jthread{std::move(serve)};
	};
	const WorkerPool::Start startedThenThrew = [](std::size_t worker, WorkerPool::Serve serve)
	{
		std::jthread started{std::move(serve)};
		if (worker == 1)
			throw std::system_error{std::make_error_code(std::errc::resource_unavailable_try_again)};
		return started;
	};
	for (const WorkerPool::Start &start : {notStarted, startedThenThrew})
	{
		std::future<bool> threw = Detached(
		    [start]
		    {
			    try
			    {
				    const WorkerPool pool{2, start};
				    return false;
			    }
			    catch (const std::system_error &)
			    {
				    return true;
			    }
		    });
		REQUIRE(threw.wait_for(std::chrono::seconds{10}) == std::future_status::ready);
		CHECK(threw.get());
	}
}


TEST_CASE("Jobs: a worker pool stopped while a worker is held back with a wake pending ends")
{
	// The worker is held before it first waits through three loops, so a wake is pending for it, and
	// is let go only once the pool is being destroyed: the stop requested before it ever waited must
	// still end it.
	std::future<bool> ended = Detached(
	    []
	    {
		    auto go = std::make_shared<std::binary_semaphore>(0);
		    {
			    WorkerPool pool{
			        1, [go](std::size_t, WorkerPool::Serve serve)
			        {
				        return std::jthread{[go, serve = std::move(serve)](std::stop_token stop)
				                            {
					                            go->acquire();
					                            serve(std::move(stop));
				                            }};
			        }};
			    for (int loop = 0; loop < 3; ++loop)
				    pool.ParallelFor(3, 1, [](std::size_t, std::size_t) {});
			    std::thread{[go]
			                {
				                std::this_thread::sleep_for(std::chrono::milliseconds{50});
				                go->release();
			                }}
			        .detach();
		    }
		    return true;
	    });
	REQUIRE(ended.wait_for(std::chrono::seconds{10}) == std::future_status::ready);
	CHECK(ended.get());
}


TEST_CASE("Jobs: a worker pool's pass stops claiming chunks once one has thrown")
{
	// A pass of 2^32 - 1 chunks whose first throws: claiming the rest one by one took 9.7 s in the
	// debug build, against well under a millisecond for a pass that stops.
	std::future<bool> threw = Detached(
	    []
	    {
		    WorkerPool pool{1};
		    try
		    {
			    pool.ParallelFor(
			        std::numeric_limits<std::size_t>::max(), 1,
			        [](std::size_t begin, std::size_t)
			        {
				        if (begin == 0)
					        throw std::runtime_error{"chunk 0"};
			        });
			    return false;
		    }
		    catch (const std::runtime_error &)
		    {
			    return true;
		    }
	    });
	REQUIRE(threw.wait_for(std::chrono::seconds{2}) == std::future_status::ready);
	CHECK(threw.get());
}


TEST_CASE("Jobs: work that outlives its case's deadline finishes on what it owns")
{
	// The guard the cases above share: the wait times out, and the work, owning everything it
	// touches, finishes afterwards with nothing of the case's freed under it.
	std::future<bool> slow = Detached(
	    []
	    {
		    std::this_thread::sleep_for(std::chrono::milliseconds{200});
		    return true;
	    });
	CHECK(slow.wait_for(std::chrono::milliseconds{1}) == std::future_status::timeout);
	CHECK(slow.get());
}


TEST_CASE("Jobs: a worker pool's chunks cover a range whose ends near SIZE_MAX")
{
	// Two and three chunks whose count, grain and ends would overflow reckoned as count + grain - 1
	// and begin + grain; the body allocates nothing, so a range it cannot hold is no matter.
	WorkerPool pool{2};
	constexpr std::size_t kMax = std::numeric_limits<std::size_t>::max();
	std::mutex mutex;
	std::vector<std::pair<std::size_t, std::size_t>> chunks;
	chunks.reserve(4);
	const auto record = [&](std::size_t begin, std::size_t end)
	{
		const std::scoped_lock lock{mutex};
		chunks.emplace_back(begin, end);
	};
	pool.ParallelFor(kMax, kMax - 1, record);
	std::ranges::sort(chunks);
	CHECK(chunks == std::vector<std::pair<std::size_t, std::size_t>>{{0, kMax - 1}, {kMax - 1, kMax}});

	chunks.clear();
	constexpr std::size_t kHalf = kMax / 2;
	pool.ParallelFor(kMax, kHalf, record);
	std::ranges::sort(chunks);
	CHECK(
	    chunks == std::vector<std::pair<std::size_t, std::size_t>>{
	                  {0, kHalf}, {kHalf, 2 * kHalf}, {2 * kHalf, kMax}});
}


TEST_CASE("Jobs: a worker pool of no threads runs a loop on the caller")
{
	WorkerPool pool{0};
	std::size_t items = 0;
	pool.ParallelFor(100, 7, [&](std::size_t begin, std::size_t end) { items += end - begin; });
	CHECK(items == 100);
}
