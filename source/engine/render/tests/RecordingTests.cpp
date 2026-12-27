// A recording's frames (docs/recording.md), offscreen on a device.

#include <doctest/doctest.h>

#include <algorithm>
#include <cstdint>
#include <vector>

#include <jettison/render/Screenshot.h>

#include "Stage.h"

using namespace Jettison;
using namespace Jettison::Render;

namespace
{
constexpr double kStep = 1.0 / 60.0;


// A frame drawn for a recording until it is whole, and its pixels.
Screenshot Recorded(Stage &stage, double step = kStep)
{
	constexpr int kMostDraws = 20;
	stage.pRenderer->SetSample({.written = true});
	stage.Frames(1, step);
	int draws = 1;
	for (; !stage.pRenderer->SampleWhole() && draws < kMostDraws; ++draws)
		stage.Frames(1, 0.0);
	REQUIRE(draws < kMostDraws);
	const Screenshot *const pFrame = stage.pRenderer->KeepSample();
	REQUIRE(pFrame != nullptr);
	return *pFrame;
}
} // namespace


TEST_CASE("Recording: a frame is read back as it was drawn, and one not to be written is not")
{
	Stage stage;
	if (!stage.pRenderer)
		return;
	stage.pRenderer->SetSample({.written = false});
	stage.Frames(1);
	CHECK(stage.pRenderer->SampleWhole());
	CHECK(stage.pRenderer->KeepSample() == nullptr);

	const Screenshot frame = Recorded(stage);
	CHECK(frame.width == stage.pRenderer->FrameWidth());
	CHECK(frame.height == stage.pRenderer->FrameHeight());
	CHECK(frame.order == PixelOrder::Bgra);

	// The box is white about the middle, and what is round it is not.
	const auto at = [&](std::uint32_t x, std::uint32_t y)
	{ return frame.pixels[(std::size_t{y} * frame.width + x) * 4]; };
	CHECK(at(frame.width / 2, frame.height / 2) > 200);
	CHECK(at(2, 2) < 50);
}


TEST_CASE("Recording: a frame drawn again at one time keeps the history it had")
{
	Stage stage;
	if (!stage.pRenderer)
		return;
	const Screenshot before = Recorded(stage);

	// Held, a run with no recording loses its history, and the box's edges what smooths them.
	for (int held = 0; held < 3; ++held)
	{
		stage.pRenderer->SetSample({.written = true});
		stage.Frames(1, 0.0);
		CHECK(stage.pRenderer->SampleWhole());
	}
	const Screenshot *const pAfter = stage.pRenderer->KeepSample();
	REQUIRE(pAfter != nullptr);
	int most = 0;
	for (std::size_t byte = 0; byte < before.pixels.size(); ++byte)
		most = std::max(most, std::abs(int{before.pixels[byte]} - int{pAfter->pixels[byte]}));
	CHECK(most <= 12);
}
