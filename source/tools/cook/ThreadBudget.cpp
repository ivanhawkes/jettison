#include "ThreadBudget.h"

#include <algorithm>
#include <exception>
#include <mutex>
#include <thread>
#include <vector>

namespace Jettison::Cook
{
ThreadBudget::ThreadBudget(std::size_t threads) : m_free{threads}
{
}


void ThreadBudget::ParallelFor(std::size_t count, const std::function<void(std::size_t index)> &body)
{
	std::atomic<std::size_t> next{0};
	std::atomic<bool> failed{false};
	std::mutex mutex;
	std::exception_ptr error;
	const auto run = [&](std::size_t index)
	{
		try
		{
			body(index);
		}
		catch (...)
		{
			const std::scoped_lock lock{mutex};
			if (!error)
				error = std::current_exception();
			failed = true;
		}
	};
	const auto work = [&]
	{
		for (std::size_t index = next++; index < count && !failed; index = next++)
			run(index);
		++m_free;
	};

	// Declared after what they use, so they are joined before it goes.
	std::vector<std::jthread> helpers;
	for (std::size_t index = next++; index < count && !failed; index = next++)
	{
		while (helpers.size() < count - std::min(count, next.load()) && Borrow())
			helpers.emplace_back(work);
		run(index);
	}
	helpers.clear();
	if (error)
		std::rethrow_exception(error);
}


bool ThreadBudget::Borrow()
{
	for (std::size_t free = m_free; free != 0;)
		if (m_free.compare_exchange_weak(free, free - 1))
			return true;
	return false;
}
} // namespace Jettison::Cook
