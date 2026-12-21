#pragma once

#include <atomic>
#include <cstddef>
#include <functional>

namespace Jettison::Cook
{
// The cook's threads, shared between its sources and the work inside one: a loop runs on its caller
// and borrows as many of the budget's threads as are free, up to one an item left beside the caller's,
// so a cold cook of many sources is held to the budget, and a source cooked alone, a MetaHuman's head
// and its morph targets, takes the threads the others leave idle. The caller borrows again between its
// items, as threads come free. A loop inside another's body borrows from the same budget, which
// Jobs::WorkerPool, one caller at a time running a loop inside another in place, cannot do.
//
// Items are taken one at a time in index order, as sources and targets differ widely in their cost.
// A body writes only its own item's, so the result does not depend on which thread ran which.
class ThreadBudget
{
  public:
	// threads beside the callers' own.
	explicit ThreadBudget(std::size_t threads);

	ThreadBudget(const ThreadBudget &) = delete;

	ThreadBudget &operator=(const ThreadBudget &) = delete;

	// Runs body for each index in [0, count) and returns once each has run, on any thread, a body
	// included. The first exception a body throws is rethrown here, after the bodies under way have
	// finished; the items not yet started are skipped.
	void ParallelFor(std::size_t count, const std::function<void(std::size_t index)> &body);

  private:
	bool Borrow();

	std::atomic<std::size_t> m_free;
};
} // namespace Jettison::Cook
