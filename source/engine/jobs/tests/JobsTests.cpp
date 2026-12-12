#include <jettison/jobs/IoWorker.h>
#include <jettison/jobs/WorkerPool.h>

#include "IoWorkerSeams.h"
#include "WorkerPoolSeams.h"

#include <doctest/doctest.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <format>
#include <functional>
#include <future>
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


// A starter that holds worker n on gate n before it serves. A worker let through by its thread's stop
// serves with its seat already stopped, which ends it at once. The starter and its threads share the
// gates, so they outlive whatever case made them.
template <std::size_t Workers>
WorkerPoolSeams::Start HeldOn(std::shared_ptr<std::array<Gate, Workers>> gates)
{
	return [gates](std::size_t worker, WorkerPoolSeams::Serve serve)
	{
		return std::jthread{[gates, worker, serve = std::move(serve)](std::stop_token stop)
		                    {
			                    gates->at(worker).Pass(stop);
			                    serve();
		                    }};
	};
}


// Runs work on a thread that owns it outright, for a case that must not hang: the case waits on the
// result with a deadline, and a thread that outlives a failed case touches nothing the case freed.
std::future<bool> Detached(std::function<bool()> work)
{
	std::packaged_task<bool()> task{std::move(work)};
	std::future<bool> result = task.get_future();
	std::thread{std::move(task)}.detach();
	return result;
}


#if defined(__linux__) && !defined(NDEBUG)
// Whether work on a pool of two workers aborts, run in a child of its own since an assertion aborts;
// an alarm stops one that hangs instead.
bool Aborts(const std::function<void(WorkerPool &)> &work)
{
	constexpr unsigned kSeconds = 10;
	const pid_t child = fork();
	REQUIRE(child >= 0);
	if (child == 0)
	{
		alarm(kSeconds);
		WorkerPool pool{2};
		work(pool);
		_exit(0);
	}
	int status = 0;
	REQUIRE(waitpid(child, &status, 0) == child);
	return WIFSIGNALED(status) && WTERMSIG(status) == SIGABRT;
}
#endif


// An item's result after work of uneven cost, from none to 400 rounds by item, so chunks end out of
// order and threads steal from one another.
double UnevenWork(std::size_t item)
{
	double value = static_cast<double>(item) * 0.5;
	for (std::size_t round = 0; round < (item * 7919) % 400; ++round)
		value = std::sin(value) + 1.0 / (1.0 + value * value);
	return value;
}


// 1, 2 and many threads: no worker, one, and at least three.
std::vector<std::size_t> WorkerCounts()
{
	return {0, 1, std::max<std::size_t>(WorkerPool::DefaultThreads(), 3)};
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

	// The first loop's first chunk, the caller's, waits until a worker has run a chunk: on a loaded
	// machine a woken worker can miss all 50 loops before it is scheduled, and did in 30 of 1,200 runs
	// with other suites running, the pool's every wake sent.
	const std::thread::id caller = std::this_thread::get_id();
	std::atomic<bool> workerRan{false};
	bool timedOut = false;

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
			    if (std::this_thread::get_id() != caller)
				    workerRan = true;
			    else if (loop == 0 && begin == 0)
			    {
				    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds{10};
				    while (!workerRan.load() && !timedOut)
					    if (std::chrono::steady_clock::now() > deadline)
						    timedOut = true;
					    else
						    std::this_thread::yield();
			    }
			    const std::scoped_lock lock{mutex};
			    threads.insert(std::this_thread::get_id());
		    });
		if (!std::ranges::all_of(runs, [](const std::atomic<int> &count) { return count.load() == 1; }))
			++loopsNotOnce;
		for (std::atomic<int> &count : runs)
			count.store(0);
	}
	CHECK(loopsNotOnce == 0);
	CHECK_FALSE(timedOut);
	CHECK(threads.size() > 1);

	// A loop of no items, or of one chunk, runs on the caller.
	pool.ParallelFor(0, 16, [](std::size_t, std::size_t) { FAIL("no item to run"); });
	std::thread::id ran;
	pool.ParallelFor(3, 16, [&](std::size_t, std::size_t) { ran = std::this_thread::get_id(); });
	CHECK(ran == caller);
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


TEST_CASE("Jobs: a worker pool whose second worker cannot start stops the first and throws")
{
	// Worker 1 fails to start: worker 0, started and waiting, must be stopped and joined.
	std::future<bool> threw = Detached(
	    []
	    {
		    try
		    {
			    WorkerPoolSeams::Started(
			        2,
			        [](std::size_t worker, WorkerPoolSeams::Serve serve)
			        {
				        if (worker == 1)
					        throw std::system_error{
					            std::make_error_code(std::errc::resource_unavailable_try_again)};
				        return std::jthread{std::move(serve)};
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


TEST_CASE("Jobs: a worker pool stopped while a worker is held back with a wake pending ends")
{
	// The worker is held before it first waits through three loops, so a wake is pending for it, and
	// its gate is let go by its thread's stop alone: it enters Serve with its seat already stopped,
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
	// A loop of 2^32 - 1 chunks, the most there may be, whose first throws: claiming the rest one by
	// one took 9.7 s in the debug build, against well under a millisecond for a pass that stops.
	std::future<bool> threw = Detached(
	    []
	    {
		    WorkerPool pool{1};
		    try
		    {
			    pool.ParallelFor(
			        std::numeric_limits<std::uint32_t>::max(), 1,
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
	CHECK(Aborts(
	    [](WorkerPool &pool)
	    {
		    pool.ParallelFor(
		        64, 1, [&pool](std::size_t, std::size_t)
		        { pool.ParallelFor(64, 1, [](std::size_t, std::size_t) {}); });
	    }));
#endif
}


TEST_CASE("Jobs: a loop of more chunks than a range holds stops the run, where assertions are on")
{
#if defined(__linux__) && !defined(NDEBUG)
	CHECK(Aborts([](WorkerPool &pool)
	             { pool.ParallelFor(std::size_t{1} << 32U, 1, [](std::size_t, std::size_t) {}); }));
#endif
}


TEST_CASE("Jobs: compute-then-apply gives each item's result, in order, on 1, 2 and many threads")
{
	constexpr std::size_t kItems = 20011;
	std::vector<double> expected(kItems);
	double expectedSum = 0.0;
	for (std::size_t item = 0; item < kItems; ++item)
	{
		expected[item] = UnevenWork(item);
		expectedSum += expected[item];
	}
	for (const std::size_t workers : WorkerCounts())
	{
		CAPTURE(workers);
		WorkerPool pool{workers};

		// Loop after loop, so a stealing pattern that broke the order once has many chances to.
		for (int loop = 0; loop < 5; ++loop)
		{
			std::vector<double> applied;
			double sum = 0.0;
			std::size_t outOfOrder = 0;
			const std::thread::id caller = std::this_thread::get_id();
			std::size_t offCaller = 0;
			pool.ComputeThenApply(
			    kItems, 64, UnevenWork,
			    [&](std::size_t item, double result)
			    {
				    outOfOrder += item != applied.size() ? 1 : 0;
				    offCaller += std::this_thread::get_id() != caller ? 1 : 0;
				    applied.push_back(result);
				    sum += result;
			    });
			CHECK(outOfOrder == 0);
			CHECK(offCaller == 0);
			CHECK(applied == expected);
			CHECK(std::bit_cast<std::uint64_t>(sum) == std::bit_cast<std::uint64_t>(expectedSum));
		}
	}
}


TEST_CASE("Jobs: compute-then-apply rethrows the lowest item's exception on any number, applying none")
{
	for (const std::size_t workers : WorkerCounts())
	{
		CAPTURE(workers);
		WorkerPool pool{workers};
		for (int loop = 0; loop < 10; ++loop)
		{
			std::size_t applied = 0;

			// The lowest to throw is the last to, so on several threads a later item throws first.
			CHECK_THROWS_WITH_AS(
			    pool.ComputeThenApply(
			        1000, 8,
			        [](std::size_t item) -> std::size_t
			        {
				        if (item == 37)
				        {
					        std::this_thread::sleep_for(std::chrono::milliseconds{2});
					        throw std::runtime_error("item 37");
				        }
				        if (item == 38 || item % 100 == 99)
					        throw std::runtime_error(std::format("item {}", item));
				        return item;
			        },
			        [&](std::size_t, std::size_t) { ++applied; }),
			    "item 37", std::runtime_error);
			CHECK(applied == 0);
		}

		// The pool runs a whole loop after one that threw.
		const std::vector<std::size_t> results =
		    pool.ComputeInOrder(1000, 8, [](std::size_t item) { return item * 2; });
		CHECK(results.size() == 1000);
		CHECK(results[999] == 1998);
	}
}
