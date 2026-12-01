#include <jettison/jobs/WorkerPool.h>

#include <jettison/platform/Cores.h>
#include <jettison/platform/Crash.h>

#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <exception>
#include <limits>
#include <mutex>
#include <optional>
#include <semaphore>
#include <stop_token>
#include <thread>
#include <utility>
#include <vector>

namespace Jettison::Jobs
{
namespace
{
constexpr unsigned kRangeBits = 32;
constexpr std::uint64_t kRangeMask = (std::uint64_t{1} << kRangeBits) - 1;
constexpr std::size_t kMaxChunks = std::numeric_limits<std::uint32_t>::max();
constexpr unsigned kThreadsACore = 2;

// A cache line on the machines the engine is built for, so no two seats share one.
constexpr std::size_t kCacheLine = 64;


// A seat's chunks not yet taken, [front, back), in one word, so taking one is one exchange.
constexpr std::uint64_t PackRange(std::uint64_t front, std::uint64_t back)
{
	return (back << kRangeBits) | front;
}
} // namespace

struct WorkerPool::State
{
	// A loop: its body, its items and their chunks, and the seats among which they are shared.
	struct Loop
	{
		std::uint64_t generation{0};
		const Body *pBody{nullptr};
		std::size_t count{0};
		std::size_t grain{1};
		std::size_t chunks{0};
		std::size_t seats{0};
		bool open{false};
	};

	// A thread's place in a loop: the caller's is seat 0, worker n's seat n + 1. A seat's home is the
	// same block of chunks in every loop of the same count, so the thread that sits there, kept on
	// one core, finds the items it wrote last frame in that core's caches.
	struct alignas(kCacheLine) Seat
	{
		std::atomic<std::uint64_t> range{0};
		std::counting_semaphore<> wake{0};
	};

	std::mutex mutex;
	std::condition_variable done;
	Loop loop;

	// The workers inside the open loop: a loop ends once none is, so a worker never takes the next
	// loop's chunks with this one's body.
	std::size_t inside{0};
	std::unique_ptr<Seat[]> seats;
	std::atomic<std::size_t> finished{0};
	std::atomic<bool> failed{false};
	std::exception_ptr error;

	// Declared last, so they are joined first: they use everything above.
	std::vector<std::jthread> threads;


	// The next chunk from a seat's home: its front for the thread that sits there, its back for
	// another, so a thread done with its own takes what the owner would have reached last.
	static bool Take(Seat &seat, bool own, std::size_t &chunk)
	{
		std::uint64_t range = seat.range.load();
		for (;;)
		{
			const std::uint64_t front = range & kRangeMask;
			const std::uint64_t back = range >> kRangeBits;
			if (front >= back)
				return false;
			if (seat.range.compare_exchange_weak(
			        range, own ? PackRange(front + 1, back) : PackRange(front, back - 1)))
			{
				chunk = static_cast<std::size_t>(own ? front : back - 1);
				return true;
			}
		}
	}


	// Runs the seat's own chunks, then the others', the next seats first: their threads are on the
	// cores beside this one. Once a chunk has thrown, the rest are skipped.
	void Work(const Loop &work, std::size_t seat)
	{
		for (;;)
		{
			std::size_t chunk = 0;
			bool took = seat < work.seats && Take(seats[seat], true, chunk);
			for (std::size_t step = 1; !took && step <= work.seats; ++step)
				took = Take(seats[(seat + step) % work.seats], false, chunk);
			if (!took)
				return;
			const std::size_t begin = chunk * work.grain;
			if (!failed.load())
			{
				try
				{
					(*work.pBody)(begin, std::min(begin + work.grain, work.count));
				}
				catch (...)
				{
					const std::scoped_lock lock{mutex};
					if (!error)
						error = std::current_exception();
					failed.store(true);
				}
			}
			if (finished.fetch_add(1) + 1 == work.chunks)
			{
				const std::scoped_lock lock{mutex};
				done.notify_one();
			}
		}
	}


	void Run(const std::stop_token &stop, std::size_t seat, std::optional<unsigned> core)
	{
		const Platform::ThreadCrashStack crashStack;
		if (core)
			Platform::PinThread(*core);
		std::uint64_t seen = 0;
		for (;;)
		{
			seats[seat].wake.acquire();
			if (stop.stop_requested())
				return;

			// A wake can outlive its loop: one that has closed, or one this worker has served.
			Loop work;
			{
				const std::scoped_lock lock{mutex};
				if (!loop.open || loop.generation == seen)
					continue;
				seen = loop.generation;
				work = loop;
				++inside;
			}
			Work(work, seat);
			const std::scoped_lock lock{mutex};
			if (--inside == 0 && !loop.open)
				done.notify_one();
		}
	}
};


WorkerPool::WorkerPool(std::size_t threads) : m_pState{std::make_unique<State>()}
{
	State &state = *m_pState;
	state.seats = std::make_unique<State::Seat[]>(threads + 1);

	// One worker a core, from the caller's core outwards, its own cache's cores first. With as many
	// workers as cores or more, none is pinned: two pinned to one core would take turns on it.
	const std::vector<unsigned> cores = Platform::CoresByCache(Platform::CurrentProcessor());
	const bool pin = threads < cores.size();
	state.threads.reserve(threads);
	for (std::size_t thread = 0; thread < threads; ++thread)
	{
		const std::optional<unsigned> core = pin ? std::optional{cores[thread + 1]} : std::nullopt;
		state.threads.emplace_back([&state, thread, core](const std::stop_token &stop)
		                           { state.Run(stop, thread + 1, core); });
	}
}


WorkerPool::~WorkerPool()
{
	// Each worker waits on its own seat's wake, which a stop request alone does not end; the jthreads
	// join as State is destroyed.
	State &state = *m_pState;
	for (std::size_t thread = 0; thread < state.threads.size(); ++thread)
	{
		state.threads[thread].request_stop();
		state.seats[thread + 1].wake.release();
	}
}


void WorkerPool::ParallelFor(std::size_t count, std::size_t grain, const Body &body)
{
	grain = std::max<std::size_t>(grain, 1);
	if (count == 0)
		return;
	State &state = *m_pState;
	if (state.threads.empty() || count <= grain)
	{
		body(0, count);
		return;
	}

	// As many seats as there are chunks, up to every worker's and the caller's: waking every worker
	// for a loop of a few chunks costs more than they save. Each seat's home is its share of the
	// chunks in order, the caller's first.
	grain = std::max(grain, (count + kMaxChunks - 1) / kMaxChunks);
	State::Loop work;
	{
		const std::scoped_lock lock{state.mutex};
		const std::size_t chunks = (count + grain - 1) / grain;
		const std::size_t seats = std::min(state.threads.size() + 1, chunks);
		work = {state.loop.generation + 1, &body, count, grain, chunks, seats, true};
		state.loop = work;
		state.finished.store(0);
		state.failed.store(false);
		state.error = nullptr;
		for (std::size_t seat = 0; seat <= state.threads.size(); ++seat)
			state.seats[seat].range.store(
			    seat < seats ? PackRange(chunks * seat / seats, chunks * (seat + 1) / seats) : 0);
	}
	for (std::size_t seat = 1; seat < work.seats; ++seat)
		state.seats[seat].wake.release();
	state.Work(work, 0);

	// Every chunk has run. The loop closes, so a worker still on its way takes nothing, and returns
	// once the workers inside it have left, so none reads its body after.
	std::unique_lock lock{state.mutex};
	state.done.wait(lock, [&] { return state.finished.load() == work.chunks; });
	state.loop.open = false;
	state.done.wait(lock, [&] { return state.inside == 0; });
	if (state.error)
		std::rethrow_exception(std::exchange(state.error, nullptr));
}


std::size_t WorkerPool::Threads() const
{
	return m_pState->threads.size();
}


std::size_t WorkerPool::DefaultThreads()
{
	// A core's second hardware thread adds little to this work and costs a wake: on the 3900X (12
	// cores, 24 threads) the benchmark scene's frame took 2.25 ms with 7 or 11 workers and 2.35 ms with
	// 23 (2026-12-01). So one worker a core beside the caller's where the platform names the cores, and
	// two threads a core assumed where it does not.
	if (const std::size_t cores = Platform::CoresByCache(std::nullopt).size(); cores != 0)
		return cores - 1;
	const unsigned hardware = std::thread::hardware_concurrency();
	return hardware >= kThreadsACore * 2 ? (hardware / kThreadsACore) - 1 : hardware > 1 ? 1 : 0;
}
} // namespace Jettison::Jobs
