// Instancing's grouping (render/DrawBatches.h): draws that share a model, a level and a material
// become one batch, a skinned draw stays a batch of its own, and the batches go front to back.

#include <doctest/doctest.h>

#include <array>
#include <cstddef>
#include <cstdint>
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
	    {all, 0, 10.0, true}, {opaque, 1, 20.0, true}, {all, 2, 30.0, true}, {opaque, 3, 40.0, true}};
	std::vector<DrawBatch> batches;
	std::vector<std::uint32_t> instances;
	BuildBatches(inputs, batches, instances);
	REQUIRE(batches.size() == 2);
	CHECK(batches[0].key == all);
	CHECK(batches[0].instanceCount == 2);
	CHECK(batches[1].key == opaque);
	CHECK(batches[1].instanceCount == 2);

	// Or only in being drawn by meshlets: a cascade's casters of one model, some of them through a
	// material with no meshlet program.
	const BatchKey meshlets{ModelAt(1), 0, nullptr, 0, BatchPrimitives::All, true};
	const std::vector<BatchInput> mixed{
	    {meshlets, 0, 10.0, true},
	    {all, 1, 20.0, true},
	    {meshlets, 2, 30.0, true},
	    {all, 3, 40.0, true}};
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
	    {crate, 0, 30.0, true},      {crate, 1, 10.0, true}, {crateFar, 2, 900.0, true},
	    {crateNamed, 3, 40.0, true}, {crate, 4, 20.0, true}, {hull, 5, 5.0, true},
	    {hull, 6, 5.0, false},       {hull, 7, 1.0, false},
	};
	std::vector<DrawBatch> batches;
	std::vector<std::uint32_t> instances{99};
	BuildBatches(inputs, batches, instances);

	// The skinned draws (7 and 6) each alone, and the rest by key, ordered by each batch's nearest.
	REQUIRE(batches.size() == 6);
	CHECK(batches[0].key == hull);
	CHECK(batches[0].instanceCount == 1);
	CHECK(instances[batches[0].firstInstance] == 7);

	// A tie on distance goes to the lower draw index.
	CHECK(instances[batches[1].firstInstance] == 5);
	CHECK(instances[batches[2].firstInstance] == 6);
	CHECK(batches[3].key == crate);
	CHECK(batches[3].instanceCount == 3);
	CHECK(batches[4].key == crateNamed);
	CHECK(batches[5].key == crateFar);

	// The instances are appended after what was there, nearest first within their batch.
	CHECK(instances.front() == 99);
	CHECK(batches[0].firstInstance == 1);
	const std::uint32_t first = batches[3].firstInstance;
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
	std::vector<BatchInput> inputs{
	    {a, 0, 5.0, true}, {b, 1, 5.0, true}, {a, 2, 7.0, true}, {b, 3, 1.0, true}};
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
	const std::vector<BatchInput> inputs{{nozzle, 0, 10.0, true}, {nozzle, 1, 20.0, true}};
	std::vector<DrawBatch> batches;
	std::vector<std::uint32_t> instances;
	BuildBatches(inputs, batches, instances);
	REQUIRE(batches.size() == 1);
	CHECK(batches[0].instanceCount == 2);

	std::array<SceneDrawCommand, 2> draws{};
	draws[1].emissiveScale = {1.0f, 0.5f, 0.25f, 0.1f};
	const GpuInstance near = PackInstance(draws[instances[0]], {}, 0, 7);
	const GpuInstance far = PackInstance(draws[instances[1]], {}, 0, 8);
	CHECK(near.emissiveScale == glm::vec4{1.0f});
	CHECK(far.emissiveScale == glm::vec4{1.0f, 0.5f, 0.25f, 0.1f});
	CHECK(far.skin.w == 8u);
}
