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

// The most chunks a pass of a loop shares out: a seat's range holds its ends in 32 bits each. A loop
// of more runs in passes, so its grain is kept.
constexpr std::size_t kMaxChunks = kRangeMask;
constexpr unsigned kThreadsACore = 2;

// A cache line on the machines the engine is built for, so no two seats share one.
constexpr std::size_t kCacheLine = 64;


// A seat's chunks not yet taken, [front, back), in one word, so taking one is one exchange.
constexpr std::uint64_t PackRange(std::uint64_t front, std::uint64_t back)
{
	return (back << kRangeBits) | front;
}


// count / grain rounded up, which count + grain - 1 would overflow near SIZE_MAX.
constexpr std::size_t DivideUp(std::size_t count, std::size_t grain)
{
	return (count / grain) + (count % grain != 0 ? 1 : 0);
}
} // namespace

struct WorkerPool::State
{
	// A pass of a loop: its body and items, its chunks [first, first + chunks) of the loop's, and
	// the seats among which they are shared.
	struct Loop
	{
		std::uint64_t generation{0};
		const Body *pBody{nullptr};
		std::size_t count{0};
		std::size_t grain{1};
		std::size_t first{0};
		std::size_t chunks{0};
		std::size_t seats{0};
		bool open{false};
	};

	// A thread's place in a pass: the caller's is seat 0, worker n's seat n + 1.
	struct alignas(kCacheLine) Seat
	{
		std::atomic<std::uint64_t> range{0};

		// Raised for a pass with this seat, or to stop its worker, which waits for it to change: wakes
		// it missed fold into one, so none is counted up, and admission is decided by the pass open
		// when it looks.
		std::atomic<std::uint32_t> signal{0};
	};

	std::mutex mutex;
	std::condition_variable left;
	Loop loop;

	// The workers inside the open pass: a pass ends once none is, so a worker never takes the next
	// pass's chunks with this one's body.
	std::size_t inside{0};
	std::unique_ptr<Seat[]> seats;
	std::atomic<bool> failed{false};
	std::exception_ptr error;

	// Declared last, so they are joined first: they use everything above.
	std::vector<std::jthread> threads;


	explicit State(std::size_t workers) : seats{std::make_unique<Seat[]>(workers + 1)}
	{
	}


	// Stops the workers started, whether the pool is done with or its constructor failed part-way.
	~State()
	{
		for (std::size_t worker = 0; worker < threads.size(); ++worker)
		{
			threads[worker].request_stop();
			Signal(worker + 1);
		}
	}


	State(const State &) = delete;


	State &operator=(const State &) = delete;


	State(State &&) = delete;


	State &operator=(State &&) = delete;


	void Signal(std::size_t seat)
	{
		// Release: what was done before (a pass opened, a stop requested) is seen by the worker whose
		// acquiring load reads this value.
		seats[seat].signal.fetch_add(1, std::memory_order_release);
		seats[seat].signal.notify_one();
	}


	// The next chunk from a seat's home: its front for the thread that sits there, its back for
	// another, so a thread done with its own takes what the owner would have reached last. Relaxed:
	// the exchange alone settles whose a chunk is, and what a chunk reads was published by the mutex
	// its thread took to enter the pass.
	static bool Take(Seat &seat, bool own, std::size_t &chunk)
	{
		std::uint64_t range = seat.range.load(std::memory_order_relaxed);
		for (;;)
		{
			const std::uint64_t front = range & kRangeMask;
			const std::uint64_t back = range >> kRangeBits;
			if (front >= back)
				return false;
			if (seat.range.compare_exchange_weak(
			        range, own ? PackRange(front + 1, back) : PackRange(front, back - 1),
			        std::memory_order_relaxed))
			{
				chunk = static_cast<std::size_t>(own ? front : back - 1);
				return true;
			}
		}
	}


	// Runs one chunk of a pass, unless one has thrown. Its end is reckoned from the items left, which
	// begin + grain could overflow.
	void Run(const Loop &work, std::size_t chunk)
	{
		if (failed.load(std::memory_order_relaxed))
			return;
		const std::size_t begin = (work.first + chunk) * work.grain;
		try
		{
			(*work.pBody)(begin, begin + std::min(work.grain, work.count - begin));
		}
		catch (...)
		{
			const std::scoped_lock lock{mutex};
			if (!error)
				error = std::current_exception();
			failed.store(true, std::memory_order_relaxed);
		}
	}


	// Runs the seat's own chunks, then the others', the next seats first: their threads are on the
	// cores beside this one. Returns once every chunk of the pass is taken.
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
			Run(work, chunk);
		}
	}


	void Serve(const std::stop_token &stop, std::size_t seat, std::optional<unsigned> core)
	{
		const Platform::ThreadCrashStack crashStack;

		// A refused pin leaves the worker where the scheduler puts it.
		if (core)
			Platform::PinThread(*core);
		std::uint32_t heard = 0;
		std::uint64_t served = 0;
		for (;;)
		{
			seats[seat].signal.wait(heard, std::memory_order_acquire);
			heard = seats[seat].signal.load(std::memory_order_acquire);
			if (stop.stop_requested())
				return;

			// A signal can outlive its pass: one that has closed, one this worker has served, or a
			// later one with fewer seats than this worker's.
			Loop work;
			{
				const std::scoped_lock lock{mutex};
				if (!loop.open || loop.generation == served || seat >= loop.seats)
					continue;
				served = loop.generation;
				work = loop;
				++inside;
			}
			Work(work, seat);
			const std::scoped_lock lock{mutex};
			if (--inside == 0)
				left.notify_one();
		}
	}


	// Runs a pass on the caller and the workers it wakes: as many seats as chunks, up to every
	// worker's and the caller's, since waking every worker for a few chunks costs more than they save.
	// Each seat's home is its share of the chunks in order, the caller's first, and the caller claims
	// the first chunk before any worker wakes.
	void Pass(
	    const Body &body, std::size_t count, std::size_t grain, std::size_t first, std::size_t chunks)
	{
		Loop work;
		{
			const std::scoped_lock lock{mutex};
			const std::size_t seatCount = std::min(threads.size() + 1, chunks);
			work = {loop.generation + 1, &body, count, grain, first, chunks, seatCount, true};
			loop = work;
			for (std::size_t seat = 0; seat <= threads.size(); ++seat)
			{
				const std::size_t front = seat == 0 ? 1 : chunks * seat / seatCount;
				seats[seat].range.store(
				    seat < seatCount ? PackRange(front, chunks * (seat + 1) / seatCount) : 0,
				    std::memory_order_relaxed);
			}
		}
		for (std::size_t seat = 1; seat < work.seats; ++seat)
			Signal(seat);
		Run(work, 0);
		Work(work, 0);

		// Every chunk is taken. The pass closes, so a worker still on its way takes nothing, and ends
		// once the workers inside it have left, their chunks run, so none reads its body after.
		std::unique_lock lock{mutex};
		loop.open = false;
		left.wait(lock, [&] { return inside == 0; });
	}
};


WorkerPool::WorkerPool(std::size_t threads)
    : WorkerPool{threads, [](std::size_t, Serve serve) { return std::jthread{std::move(serve)}; }}
{
}


WorkerPool::WorkerPool(std::size_t threads, const Start &start)
    : m_pState{std::make_unique<State>(threads)}
{
	State &state = *m_pState;

	// One worker a core, from the core this thread is on now outwards, its own cache's cores first.
	// The caller is not pinned: it is the game's thread, whose placement is the game's. With as many
	// workers as cores or more, none is pinned: two pinned to one core would take turns on it.
	const std::vector<unsigned> cores = Platform::CoresByCache(Platform::CurrentProcessor());
	const bool pin = threads < cores.size();
	state.threads.reserve(threads);
	for (std::size_t worker = 0; worker < threads; ++worker)
	{
		const std::optional<unsigned> core = pin ? std::optional{cores[worker + 1]} : std::nullopt;
		state.threads.push_back(start(
		    worker, [&state, worker, core](const std::stop_token &stop)
		    { state.Serve(stop, worker + 1, core); }));
	}
}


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

	// No worker is inside a pass between loops, and one let into the next sees this through the mutex.
	state.failed.store(false, std::memory_order_relaxed);
	const std::size_t chunks = DivideUp(count, grain);
	for (std::size_t first = 0, pass = 0; first < chunks && !state.error; first += pass)
	{
		pass = std::min(kMaxChunks, chunks - first);
		state.Pass(body, count, grain, first, pass);
	}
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
