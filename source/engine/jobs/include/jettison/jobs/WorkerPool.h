#pragma once

#include <cstddef>
#include <functional>
#include <memory>
#include <stop_token>
#include <thread>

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
// One caller at a time, and a body does not call ParallelFor.
class WorkerPool
{
  public:
	using Body = std::function<void(std::size_t begin, std::size_t end)>;

	// A worker's work, run on its thread until the stop token is requested.
	using Serve = std::function<void(std::stop_token)>;

	// Starts the thread of the worker numbered worker, running serve.
	using Start = std::function<std::jthread(std::size_t worker, Serve serve)>;

	// Told on a worker's thread, each time it wakes for a pass, whether it was let in.
	using Admitted = std::function<void(std::size_t worker, bool admitted)>;

	// threads workers beside the caller: by default one fewer than the cores, so with the caller each
	// core has one (DefaultThreads). With none, ParallelFor runs every item on the caller. Fewer
	// workers than the other cores are pinned to them; more are left to the scheduler.
	explicit WorkerPool(std::size_t threads = DefaultThreads());

	// As above, each worker's thread started by start, and admitted, if given, told of each wake: a
	// test's way to fail a start, as a system out of threads does, to hold a worker back, and to see
	// it turned away. When start throws, the workers already started are stopped and joined, and one
	// it started itself stops when its thread is destroyed; the constructor throws what start threw.
	WorkerPool(std::size_t threads, const Start &start, Admitted admitted = {});

	// Stops and joins the workers, which wait between loops.
	~WorkerPool();

	WorkerPool(const WorkerPool &) = delete;

	WorkerPool &operator=(const WorkerPool &) = delete;

	// Runs body over [0, count) in chunks of grain items, the last shorter, and waits for all of
	// them, waking as many workers as there are chunks beside the caller's. The caller runs the first
	// chunk itself, claimed before any worker wakes. The first exception a chunk throws is rethrown
	// here, after the chunks under way have finished; the chunks not yet started are skipped.
	void ParallelFor(std::size_t count, std::size_t grain, const Body &body);

	std::size_t Threads() const;

	static std::size_t DefaultThreads();

  private:
	struct State;
	std::unique_ptr<State> m_pState;
};
} // namespace Jettison::Jobs
