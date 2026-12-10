#include <jettison/jobs/IoWorker.h>
#include <jettison/jobs/WorkerPool.h>

#include "IoWorkerSeams.h"
#include "WorkerPoolSeams.h"

#include <doctest/doctest.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <barrier>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <functional>
#include <future>
#include <latch>
#include <limits>
#include <memory>
#include <mutex>
#include <semaphore>
#include <set>
#include <stdexcept>
#include <stop_token>
#include <string>
#include <system_error>
#include <thread>
#include <type_traits>
#include <utility>
#include <vector>

#if defined(__linux__)
#include <filesystem>
#include <fstream>

#include <csignal>

#include <pthread.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

using Jettison::Jobs::IoWorker;
using Jettison::Jobs::IoWorkerSeams;
using Jettison::Jobs::WorkerPool;
using Jettison::Jobs::WorkerPoolSeams;

namespace
{
// Holds a worker's thread before it serves until opened, or until the thread is asked to stop, so a
// pool whose constructor fails, or that is destroyed, never waits in a join on a worker held here.
class Gate
{
  public:
	void Open()
	{
		{
			const std::scoped_lock lock{m_mutex};
			m_open = true;
		}
		m_opened.notify_all();
	}


	void Pass(const std::stop_token &stop)
	{
		std::unique_lock lock{m_mutex};
		m_opened.wait(lock, stop, [this] { return m_open; });
	}

  private:
	std::mutex m_mutex;
	std::condition_variable_any m_opened;
	bool m_open{false};
};


// A starter that holds worker n on gate n before it serves. A worker let through by its stop serves
// with the stop already requested, which ends it at once. The starter and its threads share the
// gates, so they outlive whatever case made them.
template <std::size_t Workers>
WorkerPoolSeams::Start HeldOn(std::shared_ptr<std::array<Gate, Workers>> gates)
{
	return [gates](std::size_t worker, WorkerPoolSeams::Serve serve)
	{
		return std::jthread{[gates, worker, serve = std::move(serve)](std::stop_token stop)
		                    {
			                    gates->at(worker).Pass(stop);
			                    serve(std::move(stop));
		                    }};
	};
}


// Whether the second worker was let into the pass it first woke for: -1 until it is told.
std::atomic<int> g_secondLetIn{-1};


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
	// The first item runs until the destructor asks the worker to stop, seen through the worker's own
	// stop token: then it ends, and the ten behind it are dropped.
	std::atomic<int> started{0};
	std::binary_semaphore stopped{0};
	{
		IoWorker worker;
		const std::stop_token stopping = IoWorkerSeams::Stopping(worker);
		worker.Enqueue(
		    [&]
		    {
			    ++started;
			    const std::stop_callback onStop{stopping, [&] { stopped.release(); }};
			    stopped.acquire();
		    },
		    [] { FAIL("no completion runs after destruction"); });
		for (int index = 0; index < 10; ++index)
			worker.Enqueue([&] { ++started; }, [] { FAIL("no completion runs after destruction"); });
		while (started.load() == 0)
			std::this_thread::yield();
	}

	// The destructor joined after the first item, before any of the other ten began.
	CHECK(started.load() == 1);
}


TEST_CASE("Jobs: a worker pool runs every item of a loop once, on several threads, loop after loop")
{
	WorkerPool pool{4};
	CHECK(pool.Threads() == 4);
	constexpr std::size_t kItems = 10007;
	std::vector<std::atomic<int>> runs(kItems);
	std::mutex mutex;
	std::set<std::thread::id> threads;

	// Each loop's counts are checked and cleared after it, so a chunk run twice in one loop and not
	// at all in the next does not pass as two runs over the two.
	int loopsNotOnce = 0;
	for (int loop = 0; loop < 50; ++loop)
	{
		pool.ParallelFor(
		    kItems, 16,
		    [&](std::size_t begin, std::size_t end)
		    {
			    for (std::size_t item = begin; item < end; ++item)
				    runs[item].fetch_add(1);
			    const std::scoped_lock lock{mutex};
			    threads.insert(std::this_thread::get_id());
		    });
		if (!std::ranges::all_of(runs, [](const std::atomic<int> &count) { return count.load() == 1; }))
			++loopsNotOnce;
		for (std::atomic<int> &count : runs)
			count.store(0);
	}
	CHECK(loopsNotOnce == 0);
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
	// let in: its wakes from the loops it missed are one, and admit it to nothing. The first is never
	// let go: the pool's stop ends it.
	// The observer runs where nothing catches, so its type takes no callable that may throw.
	static_assert(!std::is_convertible_v<void (*)(std::size_t, bool), WorkerPoolSeams::AdmissionSeen>);
	auto gates = std::make_shared<std::array<Gate, 2>>();
	g_secondLetIn = -1;
	const std::unique_ptr<WorkerPool> pool = WorkerPoolSeams::Started(2, HeldOn(gates));
	WorkerPoolSeams::SeeAdmissions(
	    *pool,
	    [](std::size_t worker, bool letIn) noexcept
	    {
		    int unseen = -1;
		    if (worker == 1)
			    g_secondLetIn.compare_exchange_strong(unseen, letIn ? 1 : 0);
	    });
	std::atomic<std::size_t> items{0};
	for (int loop = 0; loop < 100; ++loop)
		pool->ParallelFor(3, 1, [&](std::size_t begin, std::size_t end) { items += end - begin; });
	CHECK(items == 300);

	// Chunk 1's thread is recorded by its first run alone, so a second run is counted, not raced.
	const std::thread::id caller = std::this_thread::get_id();
	std::atomic<int> secondRuns{0};
	std::thread::id ranSecond;
	bool timedOut = false;
	pool->ParallelFor(
	    2, 1,
	    [&](std::size_t begin, std::size_t)
	    {
		    if (begin != 0)
		    {
			    if (secondRuns.fetch_add(1) == 0)
				    ranSecond = std::this_thread::get_id();
			    return;
		    }
		    gates->at(1).Open();
		    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds{10};
		    while (g_secondLetIn.load() == -1)
			    if (std::chrono::steady_clock::now() > deadline)
			    {
				    timedOut = true;
				    return;
			    }
			    else
				    std::this_thread::yield();
	    });
	CHECK_FALSE(timedOut);
	CHECK(g_secondLetIn == 0);
	CHECK(secondRuns == 1);
	CHECK(ranSecond == caller);
}


TEST_CASE("Jobs: a worker pool whose held workers cannot all start throws, its first stopped")
{
	// Worker 0 is held before it serves, as the case above holds it, and worker 1 fails to start: the
	// constructor stops worker 0 where it is held, joins it, and throws.
	std::future<bool> threw = Detached(
	    []
	    {
		    const WorkerPoolSeams::Start held = HeldOn(std::make_shared<std::array<Gate, 2>>());
		    try
		    {
			    WorkerPoolSeams::Started(
			        2,
			        [held](std::size_t worker, WorkerPoolSeams::Serve serve)
			        {
				        if (worker == 1)
					        throw std::system_error{
					            std::make_error_code(std::errc::resource_unavailable_try_again)};
				        return held(worker, std::move(serve));
			        });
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


TEST_CASE("Jobs: a worker pool asks every worker to stop before it joins any")
{
	// Each worker meets the other once it has stopped serving: joined one at a time, each asked only
	// as it is joined, the first would wait for a second never asked.
	std::future<bool> joined = Detached(
	    []
	    {
		    auto met = std::make_shared<std::barrier<>>(2);
		    {
			    const std::unique_ptr<WorkerPool> pool = WorkerPoolSeams::Started(
			        2,
			        [met](std::size_t, WorkerPoolSeams::Serve serve)
			        {
				        return std::jthread{[met, serve = std::move(serve)](std::stop_token stop)
				                            {
					                            serve(std::move(stop));
					                            met->arrive_and_wait();
				                            }};
			        });
		    }
		    return true;
	    });
	REQUIRE(joined.wait_for(std::chrono::seconds{10}) == std::future_status::ready);
	CHECK(joined.get());
}


TEST_CASE("Jobs: a worker pool stops every worker before a stop callback waits on a peer")
{
	// Worker 0's thread has a stop callback that waits until worker 1 has ended: asked to stop one
	// thread at a time, the pool would wait in worker 0's callback for a worker 1 not yet stopped.
	struct Shared
	{
		std::latch callbackSet{1};
		std::binary_semaphore secondEnded{0};
	};
	std::future<bool> joined = Detached(
	    []
	    {
		    auto shared = std::make_shared<Shared>();
		    {
			    const std::unique_ptr<WorkerPool> pool = WorkerPoolSeams::Started(
			        2,
			        [shared](std::size_t worker, WorkerPoolSeams::Serve serve)
			        {
				        return std::jthread{
				            [shared, worker, serve = std::move(serve)](std::stop_token stop)
				            {
					            if (worker == 1)
					            {
						            serve(std::move(stop));
						            shared->secondEnded.release();
						            return;
					            }
					            const std::stop_callback awaitSecond{
					                stop, [&shared] { shared->secondEnded.acquire(); }};
					            shared->callbackSet.count_down();
					            serve(std::move(stop));
				            }};
			        });
			    shared->callbackSet.wait();
		    }
		    return true;
	    });
	REQUIRE(joined.wait_for(std::chrono::seconds{10}) == std::future_status::ready);
	CHECK(joined.get());
}


TEST_CASE(
    "Jobs: a worker pool whose starter throws after starting a worker that waits on a peer throws")
{
	// Worker 1's starter starts its thread and throws before handing it over; that thread, ending as
	// the starter unwinds, waits for worker 0, which the pool holds: its stop must stop worker 0 too.
	std::future<bool> threw = Detached(
	    []
	    {
		    auto met = std::make_shared<std::barrier<>>(2);
		    try
		    {
			    WorkerPoolSeams::Started(
			        2,
			        [met](std::size_t worker, WorkerPoolSeams::Serve serve)
			        {
				        std::jthread started{[met, serve = std::move(serve)](std::stop_token stop)
				                             {
					                             serve(std::move(stop));
					                             met->arrive_and_wait();
				                             }};
				        if (worker == 1)
					        throw std::system_error{
					            std::make_error_code(std::errc::resource_unavailable_try_again)};
				        return started;
			        });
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


TEST_CASE("Jobs: a worker pool whose second worker cannot start stops the first and throws")
{
	// Worker 1 fails to start: worker 0, started and waiting, must be stopped and joined. Then a
	// starter that starts worker 1's thread itself and throws before handing it over: that thread
	// stops as it is destroyed, the pool never having had it to stop.
	const WorkerPoolSeams::Start notStarted = [](std::size_t worker, WorkerPoolSeams::Serve serve)
	{
		if (worker == 1)
			throw std::system_error{std::make_error_code(std::errc::resource_unavailable_try_again)};
		return std::jthread{std::move(serve)};
	};
	const WorkerPoolSeams::Start startedThenThrew = [](std::size_t worker, WorkerPoolSeams::Serve serve)
	{
		std::jthread started{std::move(serve)};
		if (worker == 1)
			throw std::system_error{std::make_error_code(std::errc::resource_unavailable_try_again)};
		return started;
	};
	for (const WorkerPoolSeams::Start &start : {notStarted, startedThenThrew})
	{
		std::future<bool> threw = Detached(
		    [start]
		    {
			    try
			    {
				    WorkerPoolSeams::Started(2, start);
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
	// its gate is let go by the pool's stop alone: it enters Serve with the stop already requested,
	// which must still end it.
	std::future<bool> ended = Detached(
	    []
	    {
		    {
			    const std::unique_ptr<WorkerPool> pool =
			        WorkerPoolSeams::Started(1, HeldOn(std::make_shared<std::array<Gate, 1>>()));
			    for (int loop = 0; loop < 3; ++loop)
				    pool->ParallelFor(3, 1, [](std::size_t, std::size_t) {});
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
	// The work is held until the case has seen the wait time out.
	auto go = std::make_shared<std::binary_semaphore>(0);
	std::future<bool> slow = Detached(
	    [go]
	    {
		    go->acquire();
		    return true;
	    });
	CHECK(slow.wait_for(std::chrono::milliseconds{1}) == std::future_status::timeout);
	go->release();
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


TEST_CASE("Jobs: the I/O worker and a pool's workers name their threads")
{
#if defined(__linux__)
	IoWorker worker;
	std::array<char, 16> ioName{};
	worker.Enqueue([&] { pthread_getname_np(pthread_self(), ioName.data(), ioName.size()); }, [] {});
	worker.WaitIdle();
	CHECK(std::string{ioName.data()} == "io");

	// Each worker names itself as it starts, which may be after the constructor returns.
	const WorkerPool pool{2};
	const auto names = []
	{
		std::set<std::string> found;
		for (const auto &task : std::filesystem::directory_iterator{"/proc/self/task"})
		{
			std::string name;
			std::getline(std::ifstream{task.path() / "comm"}, name);
			found.insert(name);
		}
		return found;
	};
	const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds{5};
	std::set<std::string> found = names();
	while (!(found.contains("pool 1") && found.contains("pool 2")) &&
	       std::chrono::steady_clock::now() < deadline)
	{
		std::this_thread::sleep_for(std::chrono::milliseconds{1});
		found = names();
	}
	CHECK(found.contains("pool 1"));
	CHECK(found.contains("pool 2"));
#endif
}


TEST_CASE("Jobs: a body that calls ParallelFor stops the run, where assertions are on")
{
#if defined(__linux__) && !defined(NDEBUG)
	// In a child of its own, as the assertion aborts; an alarm stops one that hangs instead.
	constexpr unsigned kSeconds = 10;
	const pid_t child = fork();
	REQUIRE(child >= 0);
	if (child == 0)
	{
		alarm(kSeconds);
		WorkerPool pool{2};
		pool.ParallelFor(
		    64, 1, [&pool](std::size_t, std::size_t)
		    { pool.ParallelFor(64, 1, [](std::size_t, std::size_t) {}); });
		_exit(0);
	}
	int status = 0;
	REQUIRE(waitpid(child, &status, 0) == child);
	CHECK(WIFSIGNALED(status));
	CHECK(WTERMSIG(status) == SIGABRT);
#endif
}
