#include "StepThread.h"

#include <utility>

#include <jettison/platform/Cores.h>
#include <jettison/platform/Crash.h>

namespace Jettison::App
{
StepThread::StepThread(const char *pName) : m_pName{pName}, m_thread{[this] { Run(); }}
{
}


StepThread::~StepThread()
{
	{
		std::unique_lock lock{m_mutex};
		m_changed.wait(lock, [this] { return !m_busy; });
		m_stopping = true;
	}
	m_changed.notify_all();
	m_thread.join();
}


void StepThread::Start(std::function<void()> work)
{
	{
		const std::scoped_lock lock{m_mutex};
		m_work = std::move(work);
		m_busy = true;
	}
	m_changed.notify_all();
}


bool StepThread::Busy()
{
	const std::scoped_lock lock{m_mutex};
	return m_busy;
}


void StepThread::Wait()
{
	std::unique_lock lock{m_mutex};
	m_changed.wait(lock, [this] { return !m_busy; });
	if (m_error)
		std::rethrow_exception(std::exchange(m_error, nullptr));
}


void StepThread::Run()
{
	const Platform::ThreadCrashStack crashStack;
	Platform::NameThread(m_pName);
	std::unique_lock lock{m_mutex};
	while (true)
	{
		m_changed.wait(lock, [this] { return m_busy || m_stopping; });
		if (!m_busy)
			return;
		std::function<void()> work = std::exchange(m_work, {});
		lock.unlock();
		std::exception_ptr error;
		try
		{
			work();
		}
		catch (...)
		{
			error = std::current_exception();
		}
		lock.lock();
		m_error = error;
		m_busy = false;
		m_changed.notify_all();
	}
}
} // namespace Jettison::App
