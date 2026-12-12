#pragma once

#include <atomic>
#include <cstddef>
#include <exception>
#include <functional>
#include <limits>
#include <memory>
#include <mutex>
#include <type_traits>
#include <utility>
#include <vector>

namespace Jettison::Jobs
{
// Threads that share out one loop's items, so work done item by item (a draw, a mesh, an entity)
// runs on every core: the frame's CPU side is spread so a machine of many slower cores keeps a fast
// GPU fed (docs/architecture.md, "Threading"). ParallelFor hands the items out in chunks;
// the calling thread takes chunks too, and returns once every item has run. A body writes only what
// is its own item's, so the result is the same however the chunks fall, on any number of threads.
//
// Each thread has a home block of a loop's chunks, the same block in every loop of the same count
// and grain, and takes from the end of the others' once its own is done. Each worker is kept on a
// core of its own where the platform allows, those sharing a cache with the core the constructing
// thread was on as the pool was made first, among the processors that thread may run on (its own
// affinity mask, which the workers inherit: a thread pinned to one processor before making the pool
// confines its workers to it too). The caller is not pinned, and the scheduler may move it onto a
// worker's core. So an item's data is often, not always, in the cache of the core that wrote it last
// frame: which thread steals which chunks differs from loop to loop, and a loop of another count or
// grain has other blocks.
//
// One caller at a time, and a body does not call ParallelFor: a debug build asserts both.
class WorkerPool
{
  public:
	using Body = std::function<void(std::size_t begin, std::size_t end)>;

	// threads workers beside the caller: by default one fewer than the cores, so with the caller each
	// core has one (DefaultThreads). With none, ParallelFor runs every item on the caller. Fewer
	// workers than the other cores are pinned to them; more are left to the scheduler.
	explicit WorkerPool(std::size_t threads = DefaultThreads());

	// Stops and joins the workers, which wait between loops.
	~WorkerPool();

	WorkerPool(const WorkerPool &) = delete;

	WorkerPool &operator=(const WorkerPool &) = delete;

	// Runs body over [0, count) in chunks of grain items, the last shorter, at most 2^32 - 1 chunks
	// (a debug build asserts it), and waits for all of them, waking as many workers as there are chunks
	// beside the caller's. The caller runs the first chunk itself, claimed before any worker wakes. The
	// first exception a chunk throws is rethrown here, after the chunks under way have finished; the
	// chunks not yet started are skipped.
	void ParallelFor(std::size_t count, std::size_t grain, const Body &body);

	// Computes compute(item) for every item of [0, count), in chunks of grain, each into a slot of its
	// own, and returns the results in item order: the same on any number of threads, so a
	// deterministic system can share out its per-item work (docs/simulation.md, "Work over
	// threads"). compute runs on several threads at once, so it reads only what no thread writes and
	// writes nothing but its result. Where items throw, the lowest item's exception is rethrown,
	// whichever threw first in time, and no result is returned; an item after one known to have thrown
	// is skipped, since it cannot change which is rethrown. The result type is default-constructible,
	// and not bool, which std::vector packs several to a word.
	template <typename Compute>
	auto ComputeInOrder(std::size_t count, std::size_t grain, const Compute &compute)
	    -> std::vector<std::invoke_result_t<const Compute &, std::size_t>>;

	// ComputeInOrder, then apply(item, result) for each item on the calling thread, in item order:
	// where results reach shared state, a sum among them, they arrive in one order on any number of
	// threads. No result is applied if an item throws.
	template <typename Compute, typename Apply>
	void ComputeThenApply(std::size_t count, std::size_t grain, const Compute &compute, Apply &&apply);

	std::size_t Threads() const;

	static std::size_t DefaultThreads();

  private:
	friend struct WorkerPoolSeams;
	struct State;
	struct Starter;

	// The items of a ComputeInOrder that threw, of which the lowest is rethrown.
	class Failures
	{
	  public:
		bool After(std::size_t item) const
		{
			return item > m_lowest.load(std::memory_order_relaxed);
		}

		void Record(std::size_t item, std::exception_ptr error);

		void RethrowLowest();

	  private:
		std::atomic<std::size_t> m_lowest{std::numeric_limits<std::size_t>::max()};

		// Guards m_error, and m_lowest's writes.
		std::mutex m_mutex;
		std::exception_ptr m_error;
	};

	// threads workers, each one's thread started by start (WorkerPoolSeams, the tests' alone).
	WorkerPool(std::size_t threads, const Starter &start);

	std::unique_ptr<State> m_pState;
};


template <typename Compute>
auto WorkerPool::ComputeInOrder(std::size_t count, std::size_t grain, const Compute &compute)
    -> std::vector<std::invoke_result_t<const Compute &, std::size_t>>
{
	using Result = std::invoke_result_t<const Compute &, std::size_t>;
	static_assert(!std::is_same_v<Result, bool>, "std::vector<bool> shares a word among its items");
	std::vector<Result> results(count);
	Failures failures;

	// Each item's exception is caught here, so ParallelFor skips no chunk: one below a failure may
	// still throw, and is then the one rethrown.
	ParallelFor(
	    count, grain,
	    [&](std::size_t begin, std::size_t end)
	    {
		    for (std::size_t item = begin; item < end && !failures.After(item); ++item)
		    {
			    try
			    {
				    results[item] = compute(item);
			    }
			    catch (...)
			    {
				    failures.Record(item, std::current_exception());
			    }
		    }
	    });
	failures.RethrowLowest();
	return results;
}


template <typename Compute, typename Apply>
void WorkerPool::ComputeThenApply(
    std::size_t count, std::size_t grain, const Compute &compute, Apply &&apply)
{
	auto results = ComputeInOrder(count, grain, compute);
	for (std::size_t item = 0; item < count; ++item)
		apply(item, std::move(results[item]));
}
} // namespace Jettison::Jobs
