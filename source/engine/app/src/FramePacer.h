#pragma once

#include <algorithm>
#include <chrono>
#include <optional>

namespace Jettison::App
{
// When each frame may begin under a limit on the frames a second (render.frameLimit): a period after
// the one before was due, so a sleep that ends late does not slow the frames after it, or at once for
// a frame already later than that, so a slow frame is not made up for by a burst. It neither waits nor
// reads a clock: the shell sleeps until the time it gives, before the frame reads its own.
class FramePacer
{
  public:
	using Clock = std::chrono::steady_clock;

	// The frame that would begin now; no limit for 0.
	Clock::time_point Due(Clock::time_point now, double framesPerSecond)
	{
		if (!(framesPerSecond > 0.0))
		{
			m_last.reset();
			return now;
		}
		const auto period = std::chrono::duration_cast<Clock::duration>(
		    std::chrono::duration<double>{1.0 / framesPerSecond});
		m_last = m_last ? std::max(now, *m_last + period) : now;
		return *m_last;
	}

  private:
	std::optional<Clock::time_point> m_last;
};
} // namespace Jettison::App
