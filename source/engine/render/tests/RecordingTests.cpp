// A recording's frames (docs/recording.md), offscreen on a device.

#include <doctest/doctest.h>

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <optional>
#include <set>
#include <utility>
#include <vector>

#include <glm/ext/matrix_transform.hpp>

#include <jettison/render/Screenshot.h>
#include <jettison/scene/Components.h>

#include "Stage.h"

using namespace Jettison;
using namespace Jettison::Render;

namespace
{
constexpr double kStep = 1.0 / 60.0;


// The frame just drawn, kept, and what was read back of it, or null.
const Screenshot *Kept(Stage &stage)
{
	stage.pRenderer->KeepSample();
	const std::optional<TakenSample> taken = stage.pRenderer->TakeSample(true);
	REQUIRE(taken);
	CHECK_FALSE(taken->wanting);
	CHECK_FALSE(stage.pRenderer->TakeSample(true));
	return taken->pPicture;
}


// A sample drawn until it is whole, again at its own time, as the first after a cut has no history.
void DrawWhole(Stage &stage, const FrameSample &sample, double step)
{
	constexpr int kMostDraws = 20;
	stage.pRenderer->SetSample(sample);
	stage.Frames(1, step);
	int draws = 1;
	for (; !stage.pRenderer->SampleWants(true).empty() && draws < kMostDraws; ++draws)
		stage.Frames(1, 0.0);
	REQUIRE(draws < kMostDraws);
}


// A frame drawn for a recording until it is whole, and its pixels.
Screenshot Recorded(Stage &stage, double step = kStep)
{
	DrawWhole(stage, {.written = true, .turn = 1}, step);
	const Screenshot *const pFrame = Kept(stage);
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
	CHECK(stage.pRenderer->SampleWants(true).empty());
	CHECK(Kept(stage) == nullptr);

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


TEST_CASE("Recording: frames drawn with no wait between them are taken in their order, each as it was")
{
	Stage stage;
	if (!stage.pRenderer)
		return;
	(void)Recorded(stage);
	const auto middle = [](const Screenshot &frame)
	{ return int{frame.pixels[(std::size_t{frame.height / 2} * frame.width + frame.width / 2) * 4]}; };
	const auto shade = [](std::uint32_t turn) { return 0.1f + 0.1f * static_cast<float>(turn % 4); };

	// Each of a light of its own, first waited for and then not.
	std::vector<int> waited;
	std::vector<int> taken;
	std::uint32_t turns = 0;
	const auto take = [&](bool all)
	{
		while (const std::optional<TakenSample> sample = stage.pRenderer->TakeSample(all))
		{
			CHECK(sample->sample.turn == turns++);
			CHECK_FALSE(sample->wanting);
			REQUIRE(sample->pPicture != nullptr);
			taken.push_back(middle(*sample->pPicture));
		}
	};
	for (const bool wait : {true, false})
	{
		turns = 0;
		for (std::uint32_t turn = 0; turn < 8; ++turn)
		{
			take(false);

			// Two are in flight, so the one before is not taken yet.
			CHECK(turns == (wait || turn == 0 ? turn : turn - 1));
			stage.pRenderer->SetExposure(ExposureShowing(shade(turn)), 1.0f);
			stage.pRenderer->SetSample({.written = true, .turn = turn});
			stage.Frames(1, kStep);
			CHECK(stage.pRenderer->SampleWants(wait).empty());
			stage.pRenderer->KeepSample();
			if (wait)
				take(true);
		}
		take(true);
		CHECK(turns == 8);
		if (wait)
			waited = std::exchange(taken, {});
	}
	CHECK(taken == waited);
	CHECK(waited[1] > waited[0] + 10);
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
		CHECK(stage.pRenderer->SampleWants(true).empty());
	}
	const Screenshot *const pAfter = Kept(stage);
	REQUIRE(pAfter != nullptr);
	int most = 0;
	for (std::size_t byte = 0; byte < before.pixels.size(); ++byte)
		most = std::max(most, std::abs(int{before.pixels[byte]} - int{pAfter->pixels[byte]}));
	CHECK(most <= 12);
}


TEST_CASE(
    "Recording: a picture is the mean of its samples' light, each counted once however often drawn")
{
	Stage stage;
	if (!stage.pRenderer)
		return;

	// The box is a light of one before nothing, so the light of a pixel within it is the exposure, by
	// as many of the samples as have it there. Enough of them that none takes a history.
	const auto middle = [&](const Screenshot &frame)
	{ return int{frame.pixels[(std::size_t{frame.height / 2} * frame.width + frame.width / 2) * 4]}; };
	const auto sample = [&](std::uint32_t index, std::uint32_t count, bool there, bool kept)
	{
		stage.scene.Registry().get<Scene::WorldTransformComponent>(stage.box).matrix =
		    glm::translate(glm::dmat4{1.0}, {there ? 0.0 : 100.0, 0.0, 0.0});
		stage.pRenderer->SetSample({.written = index + 1 == count, .index = index, .count = count});
		stage.Frames(1, kStep / 16.0);
		CHECK(stage.pRenderer->SampleWants(true).empty());
		return kept ? Kept(stage) : nullptr;
	};
	const auto picture = [&](std::uint32_t with)
	{
		constexpr std::uint32_t kSamples = 8;
		const Screenshot *pMean = nullptr;
		for (std::uint32_t index = 0; index < kSamples; ++index)
		{
			// Not whole at first, and drawn again: only the last time counts.
			if (index == 1)
				sample(index, kSamples, index >= with, false);

			// The exposure is the last sample's for all of them.
			stage.pRenderer->SetExposure(ExposureShowing(index + 1 < kSamples ? 0.1f : 0.8f), 1.0f);
			pMean = sample(index, kSamples, index < with, true);
			CHECK((pMean != nullptr) == (index + 1 == kSamples));
		}
		return middle(*pMean);
	};

	// The same light at once, for each of them: the second picture has nothing of the first.
	stage.pRenderer->SetExposure(ExposureShowing(0.4f), 1.0f);
	const int half = middle(Recorded(stage));
	stage.pRenderer->SetExposure(ExposureShowing(0.2f), 1.0f);
	const int quarter = middle(Recorded(stage));
	CHECK(half > quarter + 20);
	CHECK(std::abs(picture(4) - half) <= 1);
	CHECK(std::abs(picture(2) - quarter) <= 1);
}


TEST_CASE("Recording: a picture that a cut falls in is of the view cut to alone")
{
	Stage stage;
	if (!stage.pRenderer)
		return;
	const auto sample = [&](std::uint32_t index, float yaw)
	{
		stage.scene.Registry().get<Scene::CameraComponent>(stage.camera).rotation = {0.0f, 0.0f, yaw};
		DrawWhole(stage, {.written = index == 3, .index = index, .count = 4}, kStep / 16.0);
		const Screenshot *const pFrame = Kept(stage);
		return pFrame != nullptr
		           ? pFrame->pixels
		                 [(std::size_t{pFrame->height / 2} * pFrame->width + pFrame->width / 2) * 4]
		           : std::uint8_t{0};
	};
	const auto picture = [&](float turned)
	{
		sample(0, 0.0f);
		sample(1, turned);
		sample(2, turned);
		return sample(3, turned);
	};

	// The box fills the middle until the camera is turned from it; a turn as fast as a whip pan is a
	// blur.
	CHECK(picture(0.0f) > 200);
	CHECK(picture(1.0f) < 10);
	CHECK(picture(0.005f) > 200);
}


TEST_CASE("Recording: an edge of many samples is as even as they are many")
{
	Stage stage;
	if (!stage.pRenderer)
		return;
	stage.scene.Registry().get<Scene::CameraComponent>(stage.camera).rotation = {0.0f, 0.1f, 0.0f};
	const Screenshot *pFrame = nullptr;
	constexpr std::uint32_t kSamples = 16;
	for (std::uint32_t index = 0; index < kSamples; ++index)
	{
		DrawWhole(
		    stage, {.written = index + 1 == kSamples, .index = index, .count = kSamples}, kStep / 32.0);
		pFrame = Kept(stage);
	}
	REQUIRE(pFrame != nullptr);

	// Across the box's side: each shade between, and never more than two pixels of them.
	std::set<int> shades;
	for (std::uint32_t y = pFrame->height * 31 / 64; y < pFrame->height * 33 / 64; ++y)
	{
		int between = 0;
		for (std::uint32_t x = pFrame->width / 2; x < pFrame->width; ++x)
		{
			const int shade = pFrame->pixels[(std::size_t{y} * pFrame->width + x) * 4];
			if (shade > 60 && shade < 225)
			{
				++between;
				shades.insert(shade);
			}
		}
		CHECK(between <= 2);
	}
	CHECK(shades.size() >= 5);
}
