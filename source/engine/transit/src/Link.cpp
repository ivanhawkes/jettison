#include <jettison/transit/Link.h>

#include <cmath>
#include <format>
#include <stdexcept>
#include <utility>

#include <jettison/sim/Order.h>
#include <jettison/sim/Snapshot.h>

namespace Jettison::Transit
{
namespace
{
std::string Describe(const Place &place)
{
	return std::format("'{}' in frame {}", place.name, place.frame);
}


void CheckEnd(const Place &end)
{
	if (end.frame == Sim::kNoFrame || end.name.empty())
		throw std::invalid_argument{std::format(
		    "Transit: a link cannot end at {}: an end is a named place in a frame", Describe(end))};
}
} // namespace


entt::entity Join(entt::registry &registry, Link link)
{
	CheckEnd(link.a);
	CheckEnd(link.b);
	if (link.a == link.b)
		throw std::invalid_argument{
		    std::format("Transit: a link cannot join {} to itself", Describe(link.a))};
	if (!std::isfinite(link.seconds) || link.seconds < 0.0)
		throw std::invalid_argument{
		    std::format("Transit: a link from {} cannot take {} s", Describe(link.a), link.seconds)};
	for (const Place *end : {&link.a, &link.b})
		if (const std::optional<Hop> taken = Through(registry, *end))
			throw std::invalid_argument{std::format(
			    "Transit: {} already ends a link, to {}", Describe(*end), Describe(taken->to))};
	const entt::entity entity = registry.create();
	registry.emplace<Link>(entity, std::move(link));
	return entity;
}


std::optional<Hop> Through(const entt::registry &registry, const Place &place)
{
	for (const entt::entity entity : Sim::InEntityOrder<Link>(registry))
	{
		const Link &link = registry.get<const Link>(entity);
		if (link.a == place)
			return Hop{entity, link.a, link.b};
		if (link.b == place)
			return Hop{entity, link.b, link.a};
	}
	return std::nullopt;
}
} // namespace Jettison::Transit
