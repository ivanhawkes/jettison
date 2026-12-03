#pragma once

#include <jettison/jobs/IoWorker.h>

#include <stop_token>

namespace Jettison::Jobs
{
// The jobs suite's way into a worker, private to the module and its tests.
struct IoWorkerSeams
{
	// The worker thread's stop token: a test's way to see the destructor's stop request.
	static std::stop_token Stopping(IoWorker &worker);
};
} // namespace Jettison::Jobs
