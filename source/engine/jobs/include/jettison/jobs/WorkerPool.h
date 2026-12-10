#pragma once

#include <cstddef>
#include <functional>
#include <memory>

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

	std::size_t Threads() const;

	static std::size_t DefaultThreads();

  private:
	friend struct WorkerPoolSeams;
	struct State;
	struct Starter;

	// threads workers, each one's thread started by start (WorkerPoolSeams, the tests' alone).
	WorkerPool(std::size_t threads, const Starter &start);

	std::unique_ptr<State> m_pState;
};
} // namespace Jettison::Jobs
