#pragma once

#include <jettison/jobs/WorkerPool.h>

#include <cstddef>
#include <functional>
#include <memory>
#include <stop_token>
#include <thread>

namespace Jettison::Jobs
{
// The jobs suite's ways into a pool, private to the module and its tests: not part of the pool's
// interface.
struct WorkerPoolSeams
{
	// A worker's work, run on its thread until the thread's stop is requested.
	using Serve = std::function<void(std::stop_token)>;

	// Starts the thread of the worker numbered worker, running serve, or throws, as a system out of
	// threads does. A thread it started and still holds as it throws stops as it is destroyed, and a
	// worker's stop stops every worker, so that thread may wait on a peer's ending before its own.
	using Start = std::function<std::jthread(std::size_t worker, Serve serve)>;

	// Told on a worker's thread, each time it wakes for a pass, whether it was let in. noexcept: it
	// runs where nothing catches, inside the pass a worker let in has entered.
	using AdmissionSeen = void (*)(std::size_t worker, bool admitted) noexcept;

	// A pool of threads workers, each one's thread started by start: a test's way to fail a start or
	// to hold a worker back. When start throws, the workers already started are stopped and joined,
	// and this throws what start threw.
	static std::unique_ptr<WorkerPool> Started(std::size_t threads, Start start);

	// Sets the pool's observer; null clears it. Set before the loops it is to see.
	static void SeeAdmissions(WorkerPool &pool, AdmissionSeen seen);
};


struct WorkerPool::Starter
{
	WorkerPoolSeams::Start start;
};
} // namespace Jettison::Jobs
