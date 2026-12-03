#pragma once

#include <jettison/jobs/WorkerPool.h>

#include <cstddef>

namespace Jettison::Jobs
{
// The jobs suite's ways into a pool, private to the module and its tests: not part of the pool's
// interface.
struct WorkerPoolSeams
{
	// Told on a worker's thread, each time it wakes for a pass, whether it was let in. noexcept: it
	// runs where nothing catches, inside the pass a worker let in has entered.
	using AdmissionSeen = void (*)(std::size_t worker, bool admitted) noexcept;

	// Sets the pool's observer; null clears it. Set before the loops it is to see.
	static void SeeAdmissions(WorkerPool &pool, AdmissionSeen seen);
};
} // namespace Jettison::Jobs
