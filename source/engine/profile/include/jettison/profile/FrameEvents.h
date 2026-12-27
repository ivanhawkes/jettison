#pragma once

#include <tracy/Tracy.hpp>

#include <chrono>
#include <source_location>
#include <span>
#include <string>
#include <string_view>

namespace Jettison::Profile
{
// What a frame waited for: an event at each place a frame can stall, compiled into every build, kept
// for the frame it ends in, and written out for the frames that took too long (docs/runtime.md, "Slow
// frames"). Every function here is thread-safe but where it says otherwise.

// An event that has ended.
struct FrameEvent
{
	std::string_view kind;
	std::string name;

	// Less what the events inside it on its thread took, so a frame's events add up to no more than it.
	double seconds{0.0};

	// Ended on another thread than the frame's, so the frame was not held up by it.
	bool beside{false};
};

// An event from here to the end of the block, and Tracy's zone of the name where the client is compiled
// in. The kind is a literal, what a slow frame's time is summed by ("pipelines"). The name, what it was
// of, is copied as the event ends, so it outlives the event.
class ScopedEvent
{
  public:
	ScopedEvent(
	    std::string_view kind, [[clang::lifetimebound]] std::string_view name,
	    const std::source_location &where = std::source_location::current());

	~ScopedEvent();

	ScopedEvent(const ScopedEvent &) = delete;

	ScopedEvent &operator=(const ScopedEvent &) = delete;

  private:
	using Clock = std::chrono::steady_clock;

	std::string_view m_kind;
	std::string_view m_name;
	ScopedEvent *m_pOuter;
	Clock::duration m_inner{};
#ifdef TRACY_ENABLE
	tracy::ScopedZone m_zone;
#endif
	Clock::time_point m_start;
};

struct Frame
{
	double seconds{0.0};

	// Every event that ended since the frame before ended, in the order they did.
	std::span<const FrameEvent> events;
};

// Begins a frame on this thread, whose events hold the frame up from then on. Nothing is kept before
// the first, so a program with no frames keeps none; nor is an event of this thread's between two
// frames.
void StartFrame();

// Ends the frame, whose events are there until the next one ends. The frame's thread only.
Frame EndFrame();

// "a frame of 2,340 ms at 60.99 s: pipelines 2,326 ms (mesh_rays 2,128, unlit 198), textures 6 ms (3),
// other 8 ms": the kinds longest first, the few longest events named and the rest of a kind counted,
// what no event covers said as other, and last what other threads did beside it.
std::string Describe(const Frame &frame, double at);
} // namespace Jettison::Profile
