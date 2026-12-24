#include <jettison/render/IRenderer.h>

#include <doctest/doctest.h>

using namespace Jettison::Render;

TEST_CASE("The debug key steps through every view in order and back to the shaded scene")
{
	DebugView view = DebugView::Shaded;
	for (std::size_t index = 1; index < kDebugViews.size(); ++index)
	{
		view = NextDebugView(view);
		CHECK(view == kDebugViews[index].second);
	}
	CHECK(view == DebugView::ShadowRays);
	CHECK(NextDebugView(view) == DebugView::Shaded);
}

TEST_CASE("Every view has a name in the table, each once")
{
	for (std::size_t first = 0; first < kDebugViews.size(); ++first)
		for (std::size_t second = first + 1; second < kDebugViews.size(); ++second)
		{
			CHECK(kDebugViews[first].first != kDebugViews[second].first);
			CHECK(kDebugViews[first].second != kDebugViews[second].second);
		}
}
