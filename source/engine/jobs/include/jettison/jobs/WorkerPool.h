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
// Each thread has a home block of a loop's chunks, the same block in every loop of the same count,
// and each worker is kept on a core of its own where the platform allows, the caller's cache's cores
// first: a frame's loops over the same draws or entities then find each item's data in the cache of
// the core that wrote it last frame. A thread done with its block takes chunks from the end of the
// others'.
//
// One caller at a time, and a body does not call ParallelFor.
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

	// Runs body over [0, count) in chunks of grain items, the last shorter, and waits for all of
	// them, waking as many workers as there are chunks beside the caller's. The caller's block is the
	// first, so a loop of as many chunks as threads or fewer runs its first chunk on the caller. The
	// first exception a chunk throws is rethrown here, after the chunks under way have finished; the
	// chunks not yet started are skipped.
	void ParallelFor(std::size_t count, std::size_t grain, const Body &body);

	std::size_t Threads() const;

	static std::size_t DefaultThreads();

  private:
	struct State;
	std::unique_ptr<State> m_pState;
};
} // namespace Jettison::Jobs
