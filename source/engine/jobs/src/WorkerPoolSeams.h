#pragma once

#include <jettison/jobs/WorkerPool.h>

#include <cstddef>
#include <functional>
#include <memory>
#include <thread>

namespace Jettison::Jobs
{
// The jobs suite's ways into a pool, private to the module and its tests: not part of the pool's
// interface.
struct WorkerPoolSeams
{
	// A worker's work, run on its thread until the pool stops it.
	using Serve = std::function<void()>;

	// Starts the thread of the worker numbered worker, running serve, or throws, as a system out of
	// threads does.
	using Start = std::function<std::jthread(std::size_t worker, Serve serve)>;

	// A pool of threads workers, each one's thread started by start: a test's way to fail a start or
	// to hold a worker back. When start throws, the workers already started are stopped and joined,
	// and this throws what start threw.
	static std::unique_ptr<WorkerPool> Started(std::size_t threads, Start start);
};


struct WorkerPool::Starter
{
	WorkerPoolSeams::Start start;
};
} // namespace Jettison::Jobs
