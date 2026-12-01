#include <jettison/jobs/WorkerPool.h>

#include <jettison/platform/Crash.h>

#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <exception>
#include <mutex>
#include <stop_token>
#include <thread>
#include <utility>
#include <vector>

namespace Jettison::Jobs
{
namespace
{
constexpr unsigned kChunkBits = 32;
constexpr std::uint64_t kChunkMask = (std::uint64_t{1} << kChunkBits) - 1;
constexpr unsigned kThreadsACore = 2;
} // namespace

struct WorkerPool::State
{
	// A loop: its body, its items and their chunks, as of its generation.
	struct Loop
	{
		std::uint64_t generation{0};
		const Body *pBody{nullptr};
		std::size_t count{0};
		std::size_t grain{1};
		std::uint64_t chunks{0};
	};

	std::mutex mutex;
	std::condition_variable_any start;
	std::condition_variable done;
	Loop loop;

	// The next chunk to take, with the loop's generation above it, so a worker that wakes late, after
	// its loop is over and another has begun, takes none of the new one's chunks with the old one's
	// body. And the chunks finished, run or skipped.
	std::atomic<std::uint64_t> next{0};
	std::atomic<std::uint64_t> finished{0};
	std::atomic<bool> failed{false};
	std::exception_ptr error;

	// Declared last, so they are joined first: they use everything above.
	std::vector<std::jthread> threads;


	// Takes the loop's chunks until none is left; once a chunk has thrown, the rest are skipped.
	void Work(const Loop &work)
	{
		for (;;)
		{
			std::uint64_t taken = next.load();
			do
			{
				if ((taken >> kChunkBits) != (work.generation & kChunkMask) ||
				    (taken & kChunkMask) >= work.chunks)
					return;
			} while (!next.compare_exchange_weak(taken, taken + 1));
			const std::size_t begin = static_cast<std::size_t>(taken & kChunkMask) * work.grain;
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


	void Run(const std::stop_token &stop)
	{
		const Platform::ThreadCrashStack crashStack;
		std::uint64_t seen = 0;
		std::unique_lock lock{mutex};
		for (;;)
		{
			start.wait(lock, stop, [&] { return loop.generation != seen; });
			if (stop.stop_requested())
				return;
			seen = loop.generation;
			const Loop work = loop;
			lock.unlock();
			Work(work);
			lock.lock();
		}
	}
};


WorkerPool::WorkerPool(std::size_t threads) : m_pState{std::make_unique<State>()}
{
	m_pState->threads.reserve(threads);
	for (std::size_t thread = 0; thread < threads; ++thread)
		m_pState->threads.emplace_back([state = m_pState.get()](const std::stop_token &stop)
		                               { state->Run(stop); });
}


// The jthreads request stop and join as State is destroyed; the wait above wakes on the request.
WorkerPool::~WorkerPool() = default;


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
	State::Loop work;
	{
		const std::scoped_lock lock{state.mutex};
		work = {state.loop.generation + 1, &body, count, grain, (count + grain - 1) / grain};
		state.loop = work;
		state.finished.store(0);
		state.failed.store(false);
		state.error = nullptr;
		state.next.store((work.generation & kChunkMask) << kChunkBits);
	}

	// As many workers as there are chunks beside the caller's first: waking every one for a loop of a
	// few chunks costs more than they save.
	const std::size_t wake = std::min<std::size_t>(state.threads.size(), work.chunks - 1);
	for (std::size_t worker = 0; worker < wake; ++worker)
		state.start.notify_one();
	state.Work(work);

	// A worker still on its way finds the loop's chunks gone, or the next loop's generation, and takes
	// nothing; so the body is not read once every chunk has finished.
	std::unique_lock lock{state.mutex};
	state.done.wait(lock, [&] { return state.finished.load() == work.chunks; });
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
	// 23 (2026-12-01). Two threads a core is assumed, as on the machines the engine is built for.
	const unsigned hardware = std::thread::hardware_concurrency();
	return hardware >= kThreadsACore * 2 ? (hardware / kThreadsACore) - 1 : hardware > 1 ? 1 : 0;
}
} // namespace Jettison::Jobs
