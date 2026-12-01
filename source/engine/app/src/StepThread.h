#pragma once

#include <condition_variable>
#include <exception>
#include <functional>
#include <mutex>
#include <thread>

namespace Jettison::App
{
// The thread a world's steps run on beside the frame (Game::StepsBesideFrame): one piece of work at
// a time, which Start hands it and Wait waits for, rethrowing what it threw. It holds a crash stack,
// as the engine's other threads do.
class StepThread
{
  public:
	StepThread();

	// Waits for the work under way, dropping what it threw, then stops the thread.
	~StepThread();

	StepThread(const StepThread &) = delete;

	StepThread &operator=(const StepThread &) = delete;

	// The work given to the thread; one at a time, so after the last Start's Wait.
	void Start(std::function<void()> work);

	// Returns once the work started last is done, rethrowing what it threw; at once with none.
	void Wait();

  private:
	void Run();

	std::mutex m_mutex;
	std::condition_variable m_changed;
	std::function<void()> m_work;
	bool m_busy{false};
	bool m_stopping{false};
	std::exception_ptr m_error;

	// Last, so it starts once the rest is made and is joined before the rest goes.
	std::thread m_thread;
};
} // namespace Jettison::App
