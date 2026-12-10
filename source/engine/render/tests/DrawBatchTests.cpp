// Instancing's grouping (render/DrawBatches.h): draws that share a model, a level and a material
// become one batch, deformed or not, and the batches go front to back.

#include <doctest/doctest.h>

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <vector>

#include <jettison/render/DrawBatches.h>

#include "vulkan/SceneDraws.h"

using namespace Jettison::Render;

namespace
{
// Stand-ins: the batching compares the addresses, and never reads through them.
const std::array<char, 4> kModels{};


const Model *ModelAt(std::size_t index)
{
	return reinterpret_cast<const Model *>(&kModels.at(index));
}
const int kMaterial = 0;
} // namespace


TEST_CASE("Draw batches: keys differing only in their primitives sort apart, each one batch")
{
	// Every pass's draws of one model and one pass's, as shadow batching keys them (no material):
	// an order that ignored the primitives would hold All, Opaque, All as one run, which no sort can.
	const BatchKey all{ModelAt(1), 0, nullptr, 0, BatchPrimitives::All};
	const BatchKey opaque{ModelAt(1), 0, nullptr, 0, BatchPrimitives::Opaque};
	const std::vector<BatchInput> inputs{
	    {all, 0, 10.0}, {opaque, 1, 20.0}, {all, 2, 30.0}, {opaque, 3, 40.0}};
	std::vector<DrawBatch> batches;
	std::vector<std::uint32_t> instances;
	BuildBatches(inputs, batches, instances);
	REQUIRE(batches.size() == 2);
	CHECK(batches[0].key == all);
	CHECK(batches[0].instanceCount == 2);
	CHECK(batches[1].key == opaque);
	CHECK(batches[1].instanceCount == 2);

	// Or only in being mirrored, whose front face is turned with its winding.
	const BatchKey mirrored{ModelAt(1), 0, nullptr, 0, BatchPrimitives::All, false, true};
	const std::vector<BatchInput> flipped{
	    {mirrored, 0, 10.0}, {all, 1, 20.0}, {mirrored, 2, 30.0}, {all, 3, 40.0}};
	batches.clear();
	instances.clear();
	BuildBatches(flipped, batches, instances);
	REQUIRE(batches.size() == 2);
	CHECK(batches[0].key == mirrored);
	CHECK(batches[0].instanceCount == 2);
	CHECK(batches[1].key == all);

	// Or only in being drawn by meshlets: a cascade's casters of one model, some of them through a
	// material with no meshlet program.
	const BatchKey meshlets{ModelAt(1), 0, nullptr, 0, BatchPrimitives::All, true};
	const std::vector<BatchInput> mixed{
	    {meshlets, 0, 10.0}, {all, 1, 20.0}, {meshlets, 2, 30.0}, {all, 3, 40.0}};
	batches.clear();
	instances.clear();
	BuildBatches(mixed, batches, instances);
	REQUIRE(batches.size() == 2);
	CHECK(batches[0].key == meshlets);
	CHECK(batches[0].instanceCount == 2);
	CHECK(batches[1].key == all);
	CHECK(batches[1].instanceCount == 2);
}


TEST_CASE("Draw batches: draws sharing a model, a level and a material are one instanced draw")
{
	const BatchKey crate{ModelAt(1), 0, nullptr};
	const BatchKey crateFar{ModelAt(1), 2, nullptr};
	const BatchKey crateNamed{ModelAt(1), 0, &kMaterial};
	const BatchKey hull{ModelAt(2), 0, &kMaterial};
	const std::vector<BatchInput> inputs{
	    {crate, 0, 30.0}, {crate, 1, 10.0}, {crateFar, 2, 900.0}, {crateNamed, 3, 40.0},
	    {crate, 4, 20.0}, {hull, 5, 5.0},   {hull, 6, 5.0},       {hull, 7, 1.0},
	};
	std::vector<DrawBatch> batches;
	std::vector<std::uint32_t> instances{99};
	BuildBatches(inputs, batches, instances);

	// By key, ordered by each batch's nearest.
	REQUIRE(batches.size() == 4);
	CHECK(batches[0].key == hull);
	CHECK(batches[0].instanceCount == 3);
	CHECK(instances[batches[0].firstInstance] == 7);

	// A tie on distance goes to the lower draw index.
	CHECK(instances[batches[0].firstInstance + 1] == 5);
	CHECK(instances[batches[0].firstInstance + 2] == 6);
	CHECK(batches[1].key == crate);
	CHECK(batches[1].instanceCount == 3);
	CHECK(batches[2].key == crateNamed);
	CHECK(batches[3].key == crateFar);

	// The instances are appended after what was there, nearest first within their batch.
	CHECK(instances.front() == 99);
	CHECK(batches[0].firstInstance == 1);
	const std::uint32_t first = batches[1].firstInstance;
	CHECK(instances[first] == 1);
	CHECK(instances[first + 1] == 4);
	CHECK(instances[first + 2] == 0);
	std::uint32_t total = 0;
	for (const DrawBatch &batch : batches)
		total += batch.instanceCount;
	CHECK(total == inputs.size());
	CHECK(instances.size() == inputs.size() + 1);
}


TEST_CASE("Draw batches: the order is the same whatever order the draws come in")
{
	const BatchKey a{ModelAt(1), 0, nullptr};
	const BatchKey b{ModelAt(2), 0, nullptr};
	std::vector<BatchInput> inputs{{a, 0, 5.0}, {b, 1, 5.0}, {a, 2, 7.0}, {b, 3, 1.0}};
	std::vector<DrawBatch> forwards;
	std::vector<std::uint32_t> forwardInstances;
	BuildBatches(inputs, forwards, forwardInstances);
	std::vector<BatchInput> reversed{inputs.rbegin(), inputs.rend()};
	std::vector<DrawBatch> backwards;
	std::vector<std::uint32_t> backwardInstances;
	BuildBatches(reversed, backwards, backwardInstances);
	CHECK(forwardInstances == backwardInstances);
	REQUIRE(forwards.size() == 2);
	CHECK(forwards[0].key == b);
	CHECK(forwardInstances == std::vector<std::uint32_t>{3, 1, 0, 2});
}


TEST_CASE("Draw batches: the transparent draws go back to front, neighbours of one key merged")
{
	const BatchKey glass{ModelAt(1), 0, &kMaterial};
	const BatchKey pane{ModelAt(2), 0, &kMaterial};
	const std::vector<SortedInput> inputs{
	    {glass, 0, 10.0, false, true}, {glass, 1, 30.0, false, true}, {{}, 0, 20.0, true, true},
	    {glass, 2, 40.0, false, true}, {pane, 3, 50.0, false, true},  {pane, 4, 5.0, false, false},
	    {pane, 5, 4.0, false, false},  {{}, 1, 10.0, true, true},
	};
	std::vector<SortedBatch> batches;
	std::vector<std::uint32_t> instances{99};
	BuildBackToFront(inputs, batches, instances);

	// 50 (pane), 40 and 30 (glass, merged), 20 (emitter 0), 10 (glass, then emitter 1 on the tie),
	// and the two panes that may not merge, each alone.
	REQUIRE(batches.size() == 7);
	CHECK(!batches[0].particles);
	CHECK(batches[0].batch.key == pane);
	CHECK(batches[1].batch.key == glass);
	CHECK(batches[1].batch.instanceCount == 2);
	CHECK(instances[batches[1].batch.firstInstance] == 2);
	CHECK(instances[batches[1].batch.firstInstance + 1] == 1);
	CHECK(batches[2].particles);
	CHECK(batches[2].emitter == 0);
	CHECK(instances[batches[3].batch.firstInstance] == 0);
	CHECK(batches[4].particles);
	CHECK(batches[4].emitter == 1);
	CHECK(batches[5].batch.instanceCount == 1);
	CHECK(instances[batches[5].batch.firstInstance] == 4);
	CHECK(instances[batches[6].batch.firstInstance] == 5);

	// Appended after what was there: one instance for each mesh draw, none for an emitter.
	CHECK(instances.front() == 99);
	CHECK(instances.size() == 1 + 6);

	// An emitter between two of one key keeps them apart.
	const std::vector<SortedInput> split{
	    {glass, 0, 30.0, false, true}, {{}, 0, 20.0, true, true}, {glass, 1, 10.0, false, true}};
	batches.clear();
	BuildBackToFront(split, batches, instances);
	CHECK(batches.size() == 3);
}


TEST_CASE("Draw batches: draws of one model at different glows are one draw, each instance its own")
{
	const BatchKey nozzle{ModelAt(1), 0, &kMaterial};
	const std::vector<BatchInput> inputs{{nozzle, 0, 10.0}, {nozzle, 1, 20.0}};
	std::vector<DrawBatch> batches;
	std::vector<std::uint32_t> instances;
	BuildBatches(inputs, batches, instances);
	REQUIRE(batches.size() == 1);
	CHECK(batches[0].instanceCount == 2);

	std::array<SceneDrawCommand, 2> draws{};
	draws[1].emissiveScale = {1.0f, 0.5f, 0.25f, 0.1f};
	const GpuInstance near = PackInstance(draws[instances[0]], {}, 0, 7, 1.0f);
	const GpuInstance far = PackInstance(draws[instances[1]], {}, 0, 8, 1.0f);
	CHECK(near.emissiveScale == glm::vec4{1.0f});
	CHECK(far.emissiveScale == glm::vec4{1.0f, 0.5f, 0.25f, 0.1f});
	CHECK(far.skin.w == 8u);
}


TEST_CASE("Draw batches: a draw fades in evenly from its first frame, each instance by its own")
{
	CHECK(FadeIn(2.0, 2.0, 0.5f) == 0.0f);
	CHECK(FadeIn(2.0, 2.25, 0.5f) == doctest::Approx(0.5f));
	CHECK(FadeIn(2.0, 2.5, 0.5f) == 1.0f);
	CHECK(FadeIn(2.0, 9.0, 0.5f) == 1.0f);
	// A clock that stepped back holds it at nothing rather than below.
	CHECK(FadeIn(2.0, 1.0, 0.5f) == 0.0f);
	// Whole from its first frame, or with no fade at all.
	CHECK(FadeIn(kShownWhole, 0.0, 0.5f) == 1.0f);
	CHECK(FadeIn(2.0, 2.0, 0.0f) == 1.0f);

	// Instances of one batch carry their own.
	const std::array<SceneDrawCommand, 2> draws{};
	CHECK(PackInstance(draws[0], {}, 0, 7, 0.25f).fadeIn == 0.25f);
	CHECK(PackInstance(draws[1], {}, 0, 8, 1.0f).fadeIn == 1.0f);
}


TEST_CASE("Draw batches: a fade retimed to another length is as far in, and whole at 0")
{
	// Half way through 1 s at 3.5 is a quarter in at 2 s.
	CHECK(RetimeFade(3.0, 3.5, 1.0f, 2.0f) == doctest::Approx(2.5));
	CHECK(FadeIn(RetimeFade(3.0, 3.5, 1.0f, 2.0f), 3.5, 2.0f) == doctest::Approx(0.5f));
	CHECK(FadeIn(RetimeFade(3.0, 3.5, 1.0f, 0.25f), 3.5, 0.25f) == doctest::Approx(0.5f));
	CHECK(RetimeFade(3.0, 3.5, 1.0f, 0.0f) == kShownWhole);
	CHECK(RetimeFade(kShownWhole, 3.5, 1.0f, 2.0f) == kShownWhole);
	CHECK(std::isnan(RetimeFade(std::numeric_limits<double>::quiet_NaN(), 3.5, 1.0f, 2.0f)));
}


TEST_CASE("Draw batches: a level that changes cross-fades, goes back as far in, and a third waits")
{
	constexpr float kSeconds = 1.0f;
	const auto change = [](const LevelChange &last, std::uint32_t level, double now)
	{ return ChangeLevel(last, level, 0, now, now, kSeconds, false); };

	// Level 2 to 1 at 10 s: 1 draws the share come in, 2 the rest.
	LevelChange steady{2};
	CHECK(change(steady, 2, 10.0).from == kNoLevel);
	LevelChange toFiner = change(steady, 1, 10.0);
	CHECK(toFiner.drawn == 1);
	CHECK(toFiner.from == 2);
	CHECK(toFiner.fade == 0.0f);
	toFiner = change(toFiner, 1, 10.3);
	CHECK(toFiner.fade == doctest::Approx(0.3f));

	// Back to 2 at 10.3: 2 keeps the 70% it drew, and 1 its 30%, each the same values of the dither,
	// whether the draw is whole or still fading in itself.
	const LevelChange back = change(toFiner, 2, 10.3);
	CHECK(back.drawn == 2);
	CHECK(back.from == 1);
	CHECK(back.fade == toFiner.fade);
	CHECK(back.reversed);
	const auto owner = [](const LevelChange &state, float fadeIn, float value)
	{
		for (const bool outgoing : {false, true})
		{
			const DitherRange range = LevelRange(fadeIn, state.fade, state.reversed, outgoing);
			if (value >= range.from && value < range.to)
				return outgoing ? state.from : state.drawn;
		}
		return kNoLevel;
	};
	for (const float fadeIn : {1.0f, 0.4f, 0.2f})
		for (int step = 0; step < 100; ++step)
		{
			const float value = (static_cast<float>(step) + 0.5f) / 100.0f;
			CAPTURE(fadeIn);
			CAPTURE(value);
			CHECK(owner(back, fadeIn, value) == owner(toFiner, fadeIn, value));
			CHECK((owner(back, fadeIn, value) == kNoLevel) == (value >= fadeIn));
		}

	// Run on to its end, 2 takes every value; and back again, 1 keeps its side once more.
	const LevelChange backAgain = change(change(back, 2, 10.5), 1, 10.5);
	CHECK(backAgain.drawn == 1);
	CHECK_FALSE(backAgain.reversed);
	CHECK(owner(backAgain, 1.0f, 0.05f) == 1);
	CHECK(owner(backAgain, 1.0f, 0.95f) == 2);
	CHECK(change(back, 2, 11.0).from == kNoLevel);

	// To the bit: turned at a value the dither takes, and turned again at the same instant, each value
	// keeps its level, the draw whole or fading in.
	const double turn = 0x1.0efbf2p-2;
	const LevelChange going = change(change(steady, 1, 10.0), 1, 10.0 + turn);
	const LevelChange turned = change(going, 2, 10.0 + turn);
	const LevelChange turnedBack = change(turned, 1, 10.0 + turn);
	CHECK(turned.fade == going.fade);
	CHECK(turnedBack.fade == going.fade);
	for (const float fadeIn : {1.0f, 0.3f})
		for (const float value :
		     {going.fade, std::nextafter(going.fade, 0.0f), std::nextafter(going.fade, 1.0f),
		      0x1.0efbfp-2f})
		{
			CAPTURE(fadeIn);
			CAPTURE(value);
			CHECK(owner(turned, fadeIn, value) == owner(going, fadeIn, value));
			CHECK(owner(turnedBack, fadeIn, value) == owner(going, fadeIn, value));
		}

	// A third level, 0, waits while 2 and 1 are drawn, then cross-fades from 1 once that is done.
	LevelChange third = change(toFiner, 0, 10.5);
	CHECK(third.drawn == 1);
	CHECK(third.from == 2);
	CHECK(third.fade == doctest::Approx(0.5f));
	third = change(third, 0, 11.0);
	CHECK(third.drawn == 1);
	CHECK(third.from == kNoLevel);
	third = change(third, 0, 11.0);
	CHECK(third.drawn == 0);
	CHECK(third.from == 1);
	CHECK(third.fade == 0.0f);

	// Unless the level drawn is no longer loaded: then the third is drawn at once, from it, which is
	// gone too, so whole.
	const LevelChange unloaded = ChangeLevel(toFiner, 3, 3, 10.5, 10.5, kSeconds, false);
	CHECK(unloaded.drawn == 3);
	CHECK(unloaded.from == kNoLevel);

	// Deformed, or begun on a frame shown whole, or with no fade, it changes at once, from a level
	// steady or a change under way alike.
	for (const LevelChange &last : {steady, toFiner})
	{
		const LevelChange cases[] = {
		    ChangeLevel(last, 0, 0, 10.3, 10.3, kSeconds, true),
		    ChangeLevel(last, 0, 0, 10.3, kShownWhole, kSeconds, false),
		    ChangeLevel(last, 0, 0, 10.3, 10.3, 0.0f, false)};
		for (const LevelChange &now : cases)
		{
			CHECK(now.drawn == 0);
			CHECK(now.from == kNoLevel);
			CHECK(now.fade == 1.0f);
		}
	}

	// A draw new, or whose levels are another model's, starts from none.
	CHECK(change({}, 1, 10.0).from == kNoLevel);
}


TEST_CASE(
    "Draw batches: two faces of one material posed differently are one draw, each its own weights")
{
	// Two morphed draws of one model, their shapes and their wrinkle regions weighed apart: the weights
	// go in the frame's palette, not the material, so the key, and the batch, is one.
	const BatchKey face{ModelAt(1), 0, &kMaterial};
	const std::vector<BatchInput> inputs{{face, 0, 10.0}, {face, 1, 20.0}};
	std::vector<DrawBatch> batches;
	std::vector<std::uint32_t> instances;
	BuildBatches(inputs, batches, instances);
	REQUIRE(batches.size() == 1);
	CHECK(batches[0].instanceCount == 2);

	std::array<Jettison::Animation::MeshPose, 2> poses{};
	poses[0].weights = {1.0f, 0.0f};
	poses[0].regions = {1.0f, 0.0f};
	poses[1].weights = {0.0f, 0.5f};
	poses[1].regions = {0.25f, 0.75f};
	std::array<SceneDrawCommand, 2> draws{};
	for (std::size_t index = 0; index < draws.size(); ++index)
	{
		draws[index].model = ModelAt(1);
		draws[index].pose = &poses[index];
	}
	std::vector<std::uint32_t> lods(draws.size(), 0);
	std::vector<DeformRange> ranges;
	std::vector<glm::mat4> palette;
	PlanDeforms({draws.begin(), draws.end()}, lods, 0, ranges, palette);
	REQUIRE(ranges.size() == 2);
	REQUIRE(palette.size() == 2 * kWrinkleMatrices);
	const GpuInstance near = PackInstance(draws[instances[0]], ranges[instances[0]], 0, 7, 1.0f);
	const GpuInstance far = PackInstance(draws[instances[1]], ranges[instances[1]], 0, 8, 1.0f);
	CHECK(near.wrinkles == 1u);
	CHECK(far.wrinkles == 1u + kWrinkleMatrices);
	CHECK(palette[0][0] == glm::vec4{1.0f, 0.0f, 0.0f, 0.0f});
	CHECK(palette[kWrinkleMatrices][0] == glm::vec4{0.25f, 0.75f, 0.0f, 0.0f});

	// A pose whose regions are all at rest takes no place, and draws without its wrinkles.
	poses[0].regions = {0.0f, 0.0f};
	palette.clear();
	PlanDeforms({draws.begin(), draws.end()}, lods, 0, ranges, palette);
	CHECK(ranges[0].wrinkles == 0u);
	CHECK(ranges[1].wrinkles == 1u);

	// A MetaHuman's 44 regions run on over three matrices, region r in matrix r / 16, column r % 16 /
	// 4, component r % 4, as wrinkles.glsl reads them; a region past the most is not held.
	poses[1].regions.assign(Jettison::Geometry::kMaxWrinkleRegions + 1, 0.0f);
	poses[1].regions[21] = 0.5f;
	poses[1].regions[43] = 0.125f;
	poses[1].regions.back() = 1.0f;
	palette.clear();
	PlanDeforms({draws.begin(), draws.end()}, lods, 0, ranges, palette);
	REQUIRE(palette.size() == kWrinkleMatrices);
	CHECK(palette[1][1] == glm::vec4{0.0f, 0.5f, 0.0f, 0.0f});
	CHECK(palette[2][2] == glm::vec4{0.0f, 0.0f, 0.0f, 0.125f});
	CHECK(palette[2][3] == glm::vec4{0.0f});
}
