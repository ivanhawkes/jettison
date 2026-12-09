#include <jettison/spatial/Queries.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <span>
#include <utility>

namespace Jettison::Spatial::Detail
{
void SortByIdentifier(std::vector<entt::entity> &entities)
{
	static_assert(sizeof(entt::id_type) == 4);
	constexpr std::size_t kRadixFrom = 512;
	if (entities.size() < kRadixFrom)
	{
		std::ranges::sort(entities, IdentifierLess);
		return;
	}

	// Least significant byte first, each pass stable, from one half of the vector to the other, the
	// bytes all counted in one walk. A byte every identifier shares (the version's, mostly) is skipped.
	const std::size_t count = entities.size();
	constexpr std::size_t kBytes = sizeof(entt::id_type);
	const auto byteOf = [](entt::entity entity, std::size_t byte)
	{ return (entt::to_integral(entity) >> (8 * byte)) & 0xFFU; };
	std::array<std::array<std::uint32_t, 256>, kBytes> counts{};
	for (const entt::entity entity : entities)
		for (std::size_t byte = 0; byte < kBytes; ++byte)
			++counts[byte][byteOf(entity, byte)];
	entities.resize(2 * count);
	std::span<entt::entity> from = std::span{entities}.first(count);
	std::span<entt::entity> to = std::span{entities}.last(count);
	for (std::size_t byte = 0; byte < kBytes; ++byte)
	{
		std::array<std::uint32_t, 256> &offsets = counts[byte];
		if (offsets[byteOf(from.front(), byte)] == count)
			continue;
		std::uint32_t total = 0;
		for (std::uint32_t &offset : offsets)
			total += std::exchange(offset, total);
		for (const entt::entity entity : from)
			to[offsets[byteOf(entity, byte)]++] = entity;
		std::swap(from, to);
	}
	if (from.data() != entities.data())
		std::ranges::copy(from, entities.begin());
	entities.resize(count);
}
} // namespace Jettison::Spatial::Detail
