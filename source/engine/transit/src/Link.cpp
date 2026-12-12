#include <jettison/transit/Link.h>

#include <cmath>
#include <format>
#include <map>
#include <stdexcept>
#include <utility>

#include <jettison/ai/Pathfinding.h>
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


std::optional<Route> FindRoute(
    const entt::registry &registry, const Place &from, const Place &to, const CrossingCost &crossing)
{
	for (const Place *end : {&from, &to})
		if (end->frame == Sim::kNoFrame)
			throw std::invalid_argument{
			    std::format("Transit: no route can start or end at {}, in no frame", Describe(*end))};

	// Nodes numbered as they are met, the route's ends and then each link's in entity order, since
	// the numbers break Ai::FindPath's ties.
	std::vector<Place> places;
	std::map<std::pair<std::uint64_t, std::string>, Ai::NodeId> nodes;
	const auto node = [&](const Place &place)
	{
		const auto [at, added] =
		    nodes.try_emplace({place.frame, place.name}, static_cast<Ai::NodeId>(places.size()));
		if (added)
			places.push_back(place);
		return at->second;
	};
	const Ai::NodeId start = node(from);
	const Ai::NodeId goal = node(to);
	const std::vector<entt::entity> links = Sim::InEntityOrder<Link>(registry);
	std::vector<std::pair<Ai::NodeId, Ai::NodeId>> ends;
	for (const entt::entity entity : links)
	{
		const Link &link = registry.get<const Link>(entity);
		ends.emplace_back(node(link.a), node(link.b));
	}

	const auto across = [&](Ai::NodeId first, Ai::NodeId second)
	{
		const Place &one = places[first];
		const Place &other = places[second];
		return crossing && !one.name.empty() && !other.name.empty()
		           ? crossing(one.frame, one.name, other.name)
		           : 0.0;
	};
	Ai::Graph graph;
	graph.adjacency.resize(places.size());
	for (std::size_t index = 0; index < links.size(); ++index)
		Ai::Join(
		    graph, ends[index].first, ends[index].second,
		    registry.get<const Link>(links[index]).seconds);
	for (Ai::NodeId first = 0; first < places.size(); ++first)
		for (Ai::NodeId second = 0; second < places.size(); ++second)
			if (first != second && places[first].frame == places[second].frame)
				graph.adjacency[first].push_back({second, across(first, second)});

	const std::optional<Ai::Path> path = Ai::FindPath(graph, start, goal);
	if (!path)
		return std::nullopt;
	Route route{{}, path->cost};
	for (std::size_t step = 1; step < path->nodes.size(); ++step)
	{
		const Ai::NodeId first = path->nodes[step - 1];
		const Ai::NodeId second = path->nodes[step];

		// The quickest link between the two, the first on a tie, as the search took it before the
		// crossing, which it would replace only by one strictly quicker.
		std::optional<std::size_t> taken;
		for (std::size_t index = 0; index < links.size(); ++index)
		{
			const bool joins =
			    ends[index] == std::pair{first, second} || ends[index] == std::pair{second, first};
			if (joins && (!taken || registry.get<const Link>(links[index]).seconds <
			                            registry.get<const Link>(links[*taken]).seconds))
				taken = index;
		}
		if (!taken)
			continue;
		const bool inFrame = places[first].frame == places[second].frame;
		if (inFrame && across(first, second) < registry.get<const Link>(links[*taken]).seconds)
			continue;
		route.hops.push_back({links[*taken], places[first], places[second]});
	}
	return route;
}
} // namespace Jettison::Transit
