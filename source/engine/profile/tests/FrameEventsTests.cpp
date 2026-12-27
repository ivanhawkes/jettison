#include <jettison/profile/FrameEvents.h>

#include <doctest/doctest.h>

#include <chrono>
#include <string>
#include <thread>
#include <vector>

using namespace Jettison::Profile;

namespace
{
std::string Said(double seconds, const std::vector<FrameEvent> &events)
{
	return Describe({seconds, events}, 60.994);
}
} // namespace


TEST_CASE(
    "FrameEvents: a slow frame's kinds are summed, longest first, and its few longest events named")
{
	CHECK(
	    Said(
	        2.340, {{"textures", "a.ktx2", 0.003},
	                {"textures", "b.ktx2", 0.002},
	                {"pipelines", "unlit", 0.198},
	                {"textures", "c.ktx2", 0.001},
	                {"pipelines", "mesh_rays", 2.128}}) ==
	    "a frame of 2,340 ms at 60.99 s: pipelines 2,326 ms (mesh_rays 2,128, unlit 198), "
	    "textures 6 ms (3), other 8 ms");
}


TEST_CASE("FrameEvents: a name that comes again is one, and what of a kind is not named is counted")
{
	CHECK(
	    Said(
	        0.1, {{"systems", "sim.step", 0.02},
	              {"systems", "render", 0.002},
	              {"systems", "sim.step", 0.03},
	              {"systems", "audio", 0.001}}) ==
	    "a frame of 100 ms at 60.99 s: systems 53 ms (sim.step 50, 2 more), other 47 ms");

	// No more than four, however long the fifth.
	CHECK(
	    Said(
	        0.05, {{"models", "a", 0.01},
	               {"models", "b", 0.01},
	               {"models", "c", 0.01},
	               {"models", "d", 0.01},
	               {"models", "e", 0.01}}) ==
	    "a frame of 50 ms at 60.99 s: models 50 ms (a 10, b 10, c 10, d 10, 1 more), other 0 ms");
}


TEST_CASE("FrameEvents: what no event covers is other, and what is too short to say goes with it")
{
	CHECK(Said(0.0604, {}) == "a frame of 60 ms at 60.99 s: other 60 ms");
	CHECK(Said(1.0, {{"textures", "a", 0.0009}}) == "a frame of 1,000 ms at 60.99 s: other 1,000 ms");
	CHECK(Said(0.002, {{"textures", "a", 0.00009}}) == "a frame of 2 ms at 60.99 s: other 2 ms");
}


TEST_CASE("FrameEvents: a worker's event is told apart, and not counted against the frame")
{
	CHECK(
	    Said(0.1, {{"reads", "a.ktx2", 0.4, true}, {"models", "ship", 0.09}}) ==
	    "a frame of 100 ms at 60.99 s: models 90 ms (ship 90), other 10 ms; beside it, on other "
	    "threads: reads 400 ms (a.ktx2 400)");
}


TEST_CASE("FrameEvents: a frame has the events that ended in it, each less those inside it")
{
	using namespace std::chrono_literals;
	StartFrame();
	(void)EndFrame();
	{
		const ScopedEvent between{"test", "between frames"};
	}
	StartFrame();
	{
		const ScopedEvent outer{"test", "outer"};
		{
			const ScopedEvent inner{"test", "inner"};
			std::this_thread::sleep_for(20ms);
		}
		std::jthread{[] { const ScopedEvent worker{"test", "worker"}; }}.join();
	}
	const Frame frame = EndFrame();
	REQUIRE(frame.events.size() == 3);
	CHECK(frame.events[0].name == "inner");
	CHECK_FALSE(frame.events[0].beside);
	CHECK(frame.events[0].seconds >= 0.02);
	CHECK(frame.events[1].name == "worker");
	CHECK(frame.events[1].beside);
	CHECK(frame.events[2].name == "outer");
	CHECK(frame.events[0].seconds + frame.events[2].seconds <= frame.seconds);

	// The next frame has none of them.
	StartFrame();
	CHECK(EndFrame().events.empty());
}
