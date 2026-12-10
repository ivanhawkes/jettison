#include <jettison/jobs/WorkerPool.h>

#include "WorkerPoolSeams.h"

#include <jettison/core/Assert.h>
#include <jettison/math/Integer.h>
#include <jettison/platform/Cores.h>
#include <jettison/platform/Crash.h>
#include <jettison/profile/Profile.h>

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <exception>
#include <format>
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

// The pass's gate, one word: the workers inside it in the low bits, whether it is open above them,
// and its generation above that. A worker enters and leaves with one atomic operation each, where a
// mutex taken twice a pass made the workers woken together meet at its lock (the module review's
// benchmark: 29 µs a loop of 10,000 items with the mutex, 20 µs with the gate, on twelve threads).
// Sixteen bits of count leave 47 of generation, which no run wraps.
constexpr unsigned kInsideBits = 16;
constexpr std::uint64_t kInsideMask = (std::uint64_t{1} << kInsideBits) - 1;
constexpr std::uint64_t kOpen = std::uint64_t{1} << kInsideBits;
constexpr unsigned kGenerationShift = kInsideBits + 1;


constexpr std::uint64_t Inside(std::uint64_t gate)
{
	return gate & kInsideMask;
}


constexpr std::uint64_t Generation(std::uint64_t gate)
{
	return gate >> kGenerationShift;
}

// A seat's wake: idle, woken for a pass (wakes missed fold into one), or stopped, which is final.
constexpr std::uint32_t kIdle = 0;
constexpr std::uint32_t kWoken = 1;
constexpr std::uint32_t kStopped = 2;


// A seat's chunks not yet taken, [front, back), in one word, so taking one is one exchange.
constexpr std::uint64_t PackRange(std::uint64_t front, std::uint64_t back)
{
	return (back << kRangeBits) | front;
}

} // namespace

struct WorkerPool::State
{
	// A pass of a loop: its body and items, its chunks [first, first + chunks) of the loop's, and
	// the seats among which they are shared. The caller writes it only while the gate is shut and no
	// worker is inside, so a worker inside reads it in place.
	struct Loop
	{
		const Body *pBody{nullptr};
		std::size_t count{0};
		std::size_t grain{1};
		std::size_t first{0};
		std::size_t chunks{0};
		std::size_t seats{0};
	};

	// A thread's place in a pass: the caller's is seat 0, worker n's seat n + 1.
	struct alignas(kCacheLine) Seat
	{
		std::atomic<std::uint64_t> range{0};

		// Its worker waits while this is kIdle. Admission is decided by the pass open when the worker
		// looks, so a wake it took late admits it to nothing it has no seat in.
		std::atomic<std::uint32_t> wake{kIdle};
	};

	// Its count of workers inside: a pass ends once none is, so a worker never takes the next pass's
	// chunks with this one's body.
	std::atomic<std::uint64_t> gate{0};
	Loop loop;
	std::unique_ptr<Seat[]> seats;
	std::size_t workerCount{0};
	std::atomic<bool> failed{false};

	// Guards error, the first exception a chunk threw.
	std::mutex mutex;
	std::exception_ptr error;

	// The jobs suite's observer of admissions (WorkerPoolSeams), null outside it.
	std::atomic<WorkerPoolSeams::AdmissionSeen> admissionSeen{nullptr};

	// Declared last, so they are joined first: they use everything above. A stop request wakes its
	// worker (Serve).
	std::vector<std::jthread> threads;


	explicit State(std::size_t workers)
	    : seats{std::make_unique<Seat[]>(workers + 1)}, workerCount{workers}
	{
		JETTISON_ASSERT(workers <= kInsideMask);
	}


	// Every worker is stopped before any thread is asked to stop or joined, as the jthreads are after
	// this: a stop callback, or a worker's thread, that waits on a peer's ending finds it ended or
	// ending, whether the pool is done with or its constructor failed part-way.
	~State()
	{
		StopAll();
		for (std::jthread &thread : threads)
			thread.request_stop();
	}


	State(const State &) = delete;


	State &operator=(const State &) = delete;


	State(State &&) = delete;


	State &operator=(State &&) = delete;


	// Each worker's seat stopped, then each woken: none waits on a stop that a peer's has to come
	// first. Final, so nothing a pass's wake does undoes it.
	void StopAll()
	{
		for (std::size_t seat = 1; seat <= workerCount; ++seat)
			seats[seat].wake.store(kStopped, std::memory_order_release);
		for (std::size_t seat = 1; seat <= workerCount; ++seat)
			seats[seat].wake.notify_one();
	}


	// Wakes a seat's worker for the pass just opened, unless it is woken already or stopped. Release
	// pairs with the worker's acquire; the pass itself it reads through the gate.
	void Wake(std::size_t seat)
	{
		std::uint32_t idle = kIdle;
		if (seats[seat].wake.compare_exchange_strong(
		        idle, kWoken, std::memory_order_release, std::memory_order_relaxed))
			seats[seat].wake.notify_one();
	}


	// The next chunk from a seat's home: its front for the thread that sits there, its back for
	// another, so a thread done with its own takes what the owner would have reached last. Relaxed:
	// the exchange alone settles whose a chunk is, and what a chunk reads was published by the gate
	// its thread entered the pass through.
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
	// cores beside this one. Returns once every chunk of the pass is taken, or once one has thrown:
	// the rest are not claimed, so a cancelled pass of billions of chunks ends at once.
	void Work(const Loop &work, std::size_t seat)
	{
		while (!failed.load(std::memory_order_relaxed))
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
		Platform::NameThread(std::format("pool {}", seat));

		// A refused pin leaves the worker where the scheduler puts it.
		if (core)
			Platform::PinThread(*core);

		// Whoever stops this worker's thread stops every worker: the pool, or a starter that threw
		// after starting it, whose thread may wait on a peer as it ends. A stop is a state of its own,
		// which no wake overwrites, so none is lost.
		std::atomic<std::uint32_t> &wake = seats[seat].wake;
		const std::stop_callback onStop{stop, [this] { StopAll(); }};
		std::uint64_t served = 0;
		for (;;)
		{
			wake.wait(kIdle, std::memory_order_acquire);

			// Back to idle before the pass is read, so a pass opened after this wakes it again.
			std::uint32_t woken = kWoken;
			if (!wake.compare_exchange_strong(woken, kIdle, std::memory_order_acquire))
				return;

			// A wake can outlive its pass: one that has closed, one this worker has served, or a later
			// one with fewer seats than this worker's, which it enters only to leave.
			bool entered = false;
			for (std::uint64_t seen = gate.load(std::memory_order_acquire);
			     !entered && (seen & kOpen) != 0 && Generation(seen) != served;)
			{
				entered = gate.compare_exchange_weak(seen, seen + 1, std::memory_order_acquire);
				if (entered)
					served = Generation(seen);
			}
			const bool admit = entered && seat < loop.seats;
			if (entered && !admit)
				Leave();
			if (const WorkerPoolSeams::AdmissionSeen seen =
			        admissionSeen.load(std::memory_order_acquire))
				seen(seat - 1, admit);
			if (!admit)
				continue;
			{
				ZoneScopedN("jobs.work");
				Work(loop, seat);
			}
			Leave();
		}
	}


	// A worker out of the pass: release, so what it read and wrote is done before the caller, which
	// acquires the count, writes the next pass. The last out wakes the caller.
	void Leave()
	{
		if (Inside(gate.fetch_sub(1, std::memory_order_acq_rel)) == 1)
			gate.notify_all();
	}


	// Runs a pass on the caller and the workers it wakes: as many seats as chunks, up to every
	// worker's and the caller's, since waking every worker for a few chunks costs more than they save.
	// Each seat's home is its share of the chunks in order, the caller's first, and the caller claims
	// the first chunk before any worker wakes.
	void Pass(
	    const Body &body, std::size_t count, std::size_t grain, std::size_t first, std::size_t chunks)
	{
		// One caller at a time, and a body does not call ParallelFor (WorkerPool.h): a pass opened over
		// another would rewrite the loop its workers are reading.
		const std::uint64_t shut = gate.load(std::memory_order_acquire);
		JETTISON_ASSERT((shut & kOpen) == 0);
		const std::size_t seatCount = std::min(threads.size() + 1, chunks);
		loop = {&body, count, grain, first, chunks, seatCount};
		for (std::size_t seat = 0; seat <= threads.size(); ++seat)
		{
			const std::size_t front = seat == 0 ? 1 : chunks * seat / seatCount;
			seats[seat].range.store(
			    seat < seatCount ? PackRange(front, chunks * (seat + 1) / seatCount) : 0,
			    std::memory_order_relaxed);
		}
		gate.store(((Generation(shut) + 1) << kGenerationShift) | kOpen, std::memory_order_release);
		for (std::size_t seat = 1; seat < seatCount; ++seat)
			Wake(seat);
		Run(loop, 0);
		Work(loop, 0);

		// Every chunk is taken, or one has thrown. The pass closes, so a worker still on its way takes
		// nothing, and ends once the workers inside it have left, their chunks run, so none reads its
		// body after.
		for (std::uint64_t now = gate.fetch_and(~kOpen, std::memory_order_acq_rel) & ~kOpen;
		     Inside(now) != 0; now = gate.load(std::memory_order_acquire))
			gate.wait(now, std::memory_order_acquire);
	}
};


WorkerPool::WorkerPool(std::size_t threads)
    : WorkerPool{
          threads, Starter{[](std::size_t, WorkerPoolSeams::Serve serve)
                           { return std::jthread{std::move(serve)}; }}}
{
}


WorkerPool::WorkerPool(std::size_t threads, const Starter &start)
    : m_pState{std::make_unique<State>(threads)}
{
	State &state = *m_pState;

	// One worker a core, from the core this thread is on now outwards, its own cache's cores first,
	// among the processors this thread may run on, whose mask the workers inherit. The caller is not
	// pinned: it is the game's thread, whose placement is the game's. With as many workers as cores
	// or more, none is pinned: two pinned to one core would take turns on it.
	const std::vector<unsigned> cores = Platform::CoresByCache(Platform::CurrentProcessor());
	const bool pin = threads < cores.size();
	state.threads.reserve(threads);
	for (std::size_t worker = 0; worker < threads; ++worker)
	{
		const std::optional<unsigned> core = pin ? std::optional{cores[worker + 1]} : std::nullopt;
		state.threads.push_back(start.start(
		    worker, [&state, worker, core](const std::stop_token &stop)
		    { state.Serve(stop, worker + 1, core); }));
	}
}


WorkerPool::~WorkerPool() = default;


std::unique_ptr<WorkerPool> WorkerPoolSeams::Started(std::size_t threads, Start start)
{
	return std::unique_ptr<WorkerPool>{new WorkerPool{threads, WorkerPool::Starter{std::move(start)}}};
}


void WorkerPoolSeams::SeeAdmissions(WorkerPool &pool, AdmissionSeen seen)
{
	pool.m_pState->admissionSeen.store(seen, std::memory_order_release);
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

	// No worker is inside a pass between loops, and one let into the next sees this through the gate.
	state.failed.store(false, std::memory_order_relaxed);
	const std::size_t chunks = Math::DivideUp(count, grain);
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
