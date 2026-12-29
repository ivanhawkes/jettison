#include <jettison/render/DrawBatches.h>

#include <algorithm>
#include <array>
#include <bit>
#include <cstdint>
#include <limits>
#include <tuple>
#include <utility>

namespace Jettison::Render
{
namespace
{
std::size_t HashOf(const BatchKey &key)
{
	// Whatever two keys share it, operator== tells them apart, so it need not read every member. An odd
	// factor, whose product's high bits every bit below them moves.
	constexpr std::uint64_t kSpread = 0x9e3779b97f4a7c15u;
	constexpr int kHighBits = 32;
	const std::uint64_t mixed = ((std::bit_cast<std::uintptr_t>(key.model) * kSpread) ^
	                             std::bit_cast<std::uintptr_t>(key.material)) *
	                                kSpread +
	                            key.lod;
	return static_cast<std::size_t>(mixed >> kHighBits) ^ static_cast<std::size_t>(mixed);
}


// An input's place in the order its batch is drawn in: by its distance and then its draw.
struct Place
{
	double distance{0.0};
	std::uint32_t draw{0};
	std::uint32_t input{0};
};


// Sorts places nearest first: by their distances as floats, whose bits are in the order of the floats,
// a digit at a time, which has no branch to guess wrong as comparing them would; and then what is as
// far as a float tells by all there is.
void SortPlaces(std::vector<Place> &places)
{
	constexpr std::uint32_t kDigitBits = 11;
	constexpr std::uint32_t kDigits = 3;
	constexpr std::uint32_t kValues = 1u << kDigitBits;
	const auto bitsOf = [](const Place &place)
	{ return std::bit_cast<std::uint32_t>(static_cast<float>(place.distance)); };
	const auto digitOf = [&](const Place &place, std::uint32_t digit)
	{ return (bitsOf(place) >> (digit * kDigitBits)) % kValues; };
	std::array<std::array<std::uint32_t, kValues>, kDigits> counts{};
	for (const Place &place : places)
		for (std::uint32_t digit = 0; digit < kDigits; ++digit)
			++counts[digit][digitOf(place, digit)];
	std::vector<Place> sorted(places.size());
	for (std::uint32_t digit = 0; digit < kDigits; ++digit)
	{
		std::uint32_t before = 0;
		for (std::uint32_t &count : counts[digit])
			before += std::exchange(count, before);
		for (const Place &place : places)
			sorted[counts[digit][digitOf(place, digit)]++] = place;
		places.swap(sorted);
	}
	for (auto begin = places.begin(); begin != places.end();)
	{
		const auto end = std::find_if(
		    begin, places.end(), [&](const Place &place) { return bitsOf(place) != bitsOf(*begin); });
		if (end - begin > 1)
			std::ranges::sort(
			    begin, end, {},
			    [](const Place &place) { return std::tuple{place.distance, place.draw, place.input}; });
		begin = end;
	}
}
} // namespace


void BuildBatches(
    std::span<const BatchInput> inputs, std::vector<DrawBatch> &batches,
    std::vector<std::uint32_t> &instances)
{
	if (inputs.empty())
		return;
	std::vector<Place> places(inputs.size());
	for (std::uint32_t index = 0; index < inputs.size(); ++index)
		places[index] = {inputs[index].distance, inputs[index].draw, index};
	SortPlaces(places);

	// Each to its key's batch, nearest first, so a batch begins at its nearest and the batches come in
	// that order too. The keys met are in a table of at least twice as many places, each in the first
	// free from the one its hash picks.
	constexpr std::uint32_t kFree = std::numeric_limits<std::uint32_t>::max();
	std::vector<std::uint32_t> table(std::bit_ceil(places.size() * 2), kFree);
	const std::size_t first = batches.size();
	std::vector<std::uint32_t> batchOf(places.size());
	for (std::size_t index = 0; index < places.size(); ++index)
	{
		const BatchKey &key = inputs[places[index].input].key;
		std::size_t at = HashOf(key) % table.size();
		while (table[at] != kFree && !(batches[table[at]].key == key))
			at = (at + 1) % table.size();
		if (table[at] == kFree)
		{
			table[at] = static_cast<std::uint32_t>(batches.size());
			batches.push_back({key, 0, 0, places[index].distance});
		}
		batchOf[index] = table[at];
		++batches[table[at]].instanceCount;
	}

	// Each batch's instances after those of the one before it; its count is made again as they are put
	// in.
	std::size_t end = instances.size();
	for (std::size_t index = first; index < batches.size(); ++index)
	{
		batches[index].firstInstance = static_cast<std::uint32_t>(end);
		end += std::exchange(batches[index].instanceCount, 0u);
	}
	instances.resize(end);
	for (std::size_t index = 0; index < places.size(); ++index)
	{
		DrawBatch &batch = batches[batchOf[index]];
		instances[batch.firstInstance + batch.instanceCount++] = places[index].draw;
	}
}


void BuildBackToFront(
    std::span<const SortedInput> inputs, std::vector<SortedBatch> &batches,
    std::vector<std::uint32_t> &instances)
{
	std::vector<SortedInput> sorted{inputs.begin(), inputs.end()};
	std::sort(
	    sorted.begin(), sorted.end(),
	    [](const SortedInput &left, const SortedInput &right)
	    {
		    return std::tuple{-left.distance, left.particles, left.index} <
		           std::tuple{-right.distance, right.particles, right.index};
	    });
	for (std::size_t index = 0; index < sorted.size(); ++index)
	{
		const SortedInput &input = sorted[index];
		if (input.particles)
		{
			batches.push_back({true, input.index, {}});
			continue;
		}
		const bool joins = index > 0 && !batches.empty() && !batches.back().particles &&
		                   input.mergeable && sorted[index - 1].mergeable &&
		                   !sorted[index - 1].particles && batches.back().batch.key == input.key;
		if (joins)
			++batches.back().batch.instanceCount;
		else
			batches.push_back({false, 0, {input.key, static_cast<std::uint32_t>(instances.size()), 1}});
		instances.push_back(input.index);
	}
}
} // namespace Jettison::Render
