#include "Roads.h"

#include <glm/geometric.hpp>
#include <glm/trigonometric.hpp>

#include <algorithm>
#include <cmath>
#include <format>
#include <numbers>
#include <stdexcept>

#include <jettison/reflect/Reflect.h>
#include <jettison/serialise/Archive.h>

namespace Jettison::Cook
{
namespace
{
constexpr Serialise::FormatVersion kRoadVersion{1};

// The pieces a way is cut into, in metres: a chord of a curve of 20 m is within 2 mm of it.
constexpr double kPiece = 0.5;

// How far past its edge the ground is still the road's, in squares: past a square's diagonal, so that
// every triangle that touches the road has its three corners on it.
constexpr double kVerge = 1.5;

// A square of the ground pieces are found by, in metres.
constexpr double kNear = 16.0;

// The longest way, in metres, which bounds what a file has the cook allocate; and the widest a road or
// a shoulder may be, and the steepest bank.
constexpr double kLongest = 100'000.0;
constexpr double kWidest = 100.0;
constexpr double kMostLean = 45.0;

// How far past its edge a strip's image is laid, in squares: past its texels' diagonal, so that no
// place on the road is between a texel that is and one that is not.
constexpr double kStripVerge = 0.75;

// The metres either side of a strip's end its image tells apart.
constexpr double kStripEnd = 1.0;

// The texels of a strip's image along a square.
constexpr std::uint32_t kStripTexels = 2;


void RegisterTypes()
{
	static const bool registered = []
	{
		using namespace Reflect;
		RegisterType<RoadNode>("Cook.RoadNode")
		    .Field<&RoadNode::place>("place", Attribute::Saved)
		    .Field<&RoadNode::in>("in", Attribute::Saved)
		    .Field<&RoadNode::out>("out", Attribute::Saved)
		    .Field<&RoadNode::width>("width", Attribute::Saved)
		    .Field<&RoadNode::bank>("bank", Attribute::Saved)
		    .Field<&RoadNode::shoulder>("shoulder", Attribute::Saved)
		    .Field<&RoadNode::bridge>("bridge", Attribute::Saved)
		    .Field<&RoadNode::tunnel>("tunnel", Attribute::Saved)
		    .Field<&RoadNode::left>("left", Attribute::Saved)
		    .Field<&RoadNode::right>("right", Attribute::Saved);
		RegisterType<RoadSource>("Cook.RoadSource")
		    .Field<&RoadSource::material>("material", Attribute::Saved)
		    .Field<&RoadSource::shoulder>("shoulder", Attribute::Saved)
		    .Field<&RoadSource::strip>("strip", Attribute::Saved)
		    .Field<&RoadSource::repeat>("repeat", Attribute::Saved)
		    .Field<&RoadSource::steepest>("steepest", Attribute::Saved)
		    .Field<&RoadSource::mostBank>("mostBank", Attribute::Saved)
		    .Field<&RoadSource::closed>("closed", Attribute::Saved)
		    .Field<&RoadSource::nodes>("nodes", Attribute::Saved);
		return true;
	}();
	(void)registered;
}


glm::dvec2 Plan(const glm::dvec3 &place)
{
	return {place.x, place.z};
}


std::string Named(const RoadSource &road, std::size_t node)
{
	const glm::dvec3 &place = road.nodes[node].place;
	return std::format("{}: node {}, at x {:.0f} and z {:.0f},", road.path, node + 1, place.x, place.z);
}


double Eased(double share)
{
	return share * share * (3.0 - (2.0 * share));
}
} // namespace


RoadSource ReadRoad(std::string_view text, const std::string &path)
{
	RegisterTypes();
	RoadSource road;
	try
	{
		road = Serialise::YamlArchive::Read<RoadSource>(text, kRoadVersion);
	}
	catch (const std::exception &error)
	{
		throw std::runtime_error(std::format("{}: it is not a road: {}", path, error.what()));
	}
	road.path = path;

	// Written so a NaN is out of range too.
	if (road.nodes.size() < 2 || road.material.empty() || !(road.repeat > 0.0) ||
	    !std::isfinite(road.repeat) || !(road.steepest >= 0.0) || !(road.mostBank >= 0.0))
		throw std::runtime_error(
		    std::format(
		        "{}: a road needs two nodes at least, a material, a repeat above 0 and a steepest and "
		        "a "
		        "mostBank of at least 0",
		        path));
	for (std::size_t index = 0; index < road.nodes.size(); ++index)
	{
		const RoadNode &node = road.nodes[index];
		const auto within = [](double value) { return std::abs(value) <= kLongest; };
		if (!within(node.place.x) || !within(node.place.y) || !within(node.place.z))
			throw std::runtime_error(std::format("{}: node {} is nowhere", path, index + 1));
		if (!within(node.in.x) || !within(node.in.y) || !within(node.out.x) || !within(node.out.y) ||
		    !(node.width > 0.0 && node.width <= kWidest) ||
		    !(node.shoulder >= 0.0 && node.shoulder <= kWidest) || !(std::abs(node.bank) <= kMostLean))
			throw std::runtime_error(
			    std::format(
			        "{} needs a width above 0 and a shoulder of at least 0, neither over {} m, and a "
			        "bank "
			        "of at most {} degrees",
			        Named(road, index), kWidest, kMostLean));
		if (!node.bridge.empty() && !node.tunnel.empty())
			throw std::runtime_error(
			    std::format("{} has a bridge and a tunnel, and may have one", Named(road, index)));
	}
	return road;
}


std::vector<RoadRun> RunsOf(const RoadSource &road, const std::function<bool(const RoadNode &)> &has)
{
	const std::size_t stretches = road.nodes.size() - (road.closed ? 0 : 1);

	// Round a ring from past a stretch that has not, so that no run is cut at its first node.
	std::size_t start = 0;
	while (road.closed && start < stretches && has(road.nodes[start]))
		++start;
	if (start == stretches)
		return {{0, stretches}};
	std::vector<RoadRun> runs;
	bool goesOn = false;
	for (std::size_t index = 0; index < stretches; ++index)
	{
		const std::size_t node = (start + index) % stretches;
		const bool here = has(road.nodes[node]);
		if (here && !goesOn)
			runs.push_back({node, 0});
		if (here)
			++runs.back().stretches;
		goesOn = here;
	}
	return runs;
}


Roads::Roads(std::vector<RoadSource> sources, double spacing)
    : m_sources{std::move(sources)}, m_spacing{spacing}
{
	for (std::size_t index = 0; index < m_sources.size(); ++index)
	{
		const RoadSource &road = m_sources[index];
		const std::vector<RoadNode> &nodes = road.nodes;
		std::vector<Stop> &stops = m_stops.emplace_back();
		for (const RoadNode &node : nodes)
			stops.push_back({{node.place.y, node.width, node.bank, node.shoulder}, 0.0, {}});
		if (road.closed)
			stops.push_back(stops.front());
		const std::size_t first = m_pieces.size();
		double along = 0.0;
		for (std::size_t node = 0; node + 1 < stops.size(); ++node)
		{
			const RoadNode &next = nodes[(node + 1) % nodes.size()];
			const glm::dvec2 a = Plan(nodes[node].place);
			const glm::dvec2 b = a + nodes[node].out;
			const glm::dvec2 d = Plan(next.place);
			const glm::dvec2 c = d + next.in;
			const double most = glm::distance(a, b) + glm::distance(b, c) + glm::distance(c, d);
			if (along + most > kLongest)
				throw std::runtime_error(
				    std::format(
				        "{} is past the {} m a road may be", Named(road, (node + 1) % nodes.size()),
				        kLongest));
			const double pieces = std::max(1.0, std::ceil(most / kPiece));
			glm::dvec2 from = a;
			for (double piece = 1.0; piece <= pieces; ++piece)
			{
				const double t = piece / pieces;
				const double u = 1.0 - t;
				const glm::dvec2 to = (a * (u * u * u)) + (b * (3.0 * u * u * t)) +
				                      (c * (3.0 * u * t * t)) + (d * (t * t * t));
				const double length = glm::distance(from, to);
				if (length == 0.0)
					continue;
				m_pieces.push_back({index, node, from, (to - from) / length, length, along});
				along += length;
				from = to;
			}
			if (along == stops[node].along)
				throw std::runtime_error(
				    std::format(
				        "{} is where the one before it is", Named(road, (node + 1) % nodes.size())));
			stops[node + 1].along = along;
		}
		SetRates(stops, road.closed);

		std::vector<Built> &built = m_built.emplace_back();
		for (const bool tunnel : {false, true})
			for (const RoadRun &run : RunsOf(
			         road, [&](const RoadNode &node)
			         { return !(tunnel ? node.tunnel : node.bridge).empty(); }))
			{
				if (road.closed && run.stretches == nodes.size())
					throw std::runtime_error(
					    std::format(
					        "{}: a ring cannot be a {} all the way round", road.path,
					        tunnel ? "tunnel" : "bridge"));
				const std::size_t end = run.node + run.stretches;
				built.push_back(
				    {stops[run.node].along,
				     end < stops.size() ? stops[end].along : along + stops[end - nodes.size()].along,
				     tunnel});
			}

		const double past =
		    (kVerge * m_spacing) + std::ranges::max(nodes, {}, &RoadNode::shoulder).shoulder;
		const double reach = (std::ranges::max(nodes, {}, &RoadNode::width).width / 2.0) + past;
		for (std::size_t piece = first; piece < m_pieces.size(); ++piece)
		{
			// Out on a bridge the ground is not the road's, and may be another's or its own further on.
			const auto [pFrom, fromEnd] = BuiltAt(index, m_pieces[piece].along);
			const auto [pTo, toEnd] =
			    BuiltAt(index, m_pieces[piece].along + m_pieces[piece].length);
			if (pFrom != nullptr && !pFrom->tunnel && pTo == pFrom && std::min(fromEnd, toEnd) >= past)
				continue;
			const glm::dvec2 from = m_pieces[piece].from;
			const glm::dvec2 to = from + (m_pieces[piece].heading * m_pieces[piece].length);
			const auto squareOf = [](double at)
			{ return static_cast<std::int64_t>(std::floor(at / kNear)); };
			for (std::int64_t row = squareOf(std::min(from.y, to.y) - reach);
			     row <= squareOf(std::max(from.y, to.y) + reach); ++row)
				for (std::int64_t column = squareOf(std::min(from.x, to.x) - reach);
				     column <= squareOf(std::max(from.x, to.x) + reach); ++column)
					m_near[{row, column}].push_back(piece);
		}
	}
}


// So that each value goes evenly from a node to the next, is eased where that rate changes, and never
// passes the nodes' own: a monotone cubic, its rate at a node the harmonic mean of those either side
// (Fritsch and Butland).
void Roads::SetRates(std::vector<Stop> &stops, bool closed)
{
	const auto after = [&](std::size_t node)
	{
		return (stops[node + 1].values - stops[node].values) /
		       (stops[node + 1].along - stops[node].along);
	};
	const auto between = [](const glm::dvec4 &before, const glm::dvec4 &next)
	{
		glm::dvec4 rates{0.0};
		for (int value = 0; value < glm::dvec4::length(); ++value)
			if (before[value] * next[value] > 0.0)
				rates[value] = 2.0 * before[value] * next[value] / (before[value] + next[value]);
		return rates;
	};
	const std::size_t last = stops.size() - 2;
	stops.front().rates = closed ? between(after(last), after(0)) : after(0);
	stops.back().rates = closed ? stops.front().rates : after(last);
	for (std::size_t node = 1; node <= last; ++node)
		stops[node].rates = between(after(node - 1), after(node));
}


glm::dvec4 Roads::Between(std::size_t road, std::size_t node, double along) const
{
	const Stop &from = m_stops[road][node];
	const Stop &to = m_stops[road][node + 1];
	const double length = to.along - from.along;
	const double share = (along - from.along) / length;
	const double left = share - 1.0;
	return from.values + ((to.values - from.values) * Eased(share)) +
	       (((from.rates * left) + (to.rates * share)) * (length * share * left));
}


std::pair<const Roads::Built *, double> Roads::BuiltAt(std::size_t road, double along) const
{
	// One over a ring's first node ends past the ring's length.
	for (const Built &built : m_built[road])
		for (const double at : {along, along + m_stops[road].back().along})
			if (at > built.from && at < built.to)
				return {&built, std::min(at - built.from, built.to - at)};
	return {nullptr, 0.0};
}


std::vector<RoadStation> Roads::Along(std::size_t road, const RoadRun &run) const
{
	std::vector<RoadStation> stations;
	const std::size_t nodes = m_sources[road].nodes.size();
	const auto first = std::ranges::find(m_pieces, road, &Piece::road);
	double along = m_stops[road][run.node].along;
	const auto add = [&](const Piece &piece, double ahead)
	{
		const glm::dvec4 values = Between(road, piece.node, piece.along + ahead);
		stations.push_back(
		    {piece.from + (piece.heading * ahead), piece.heading, along, values.x, values.y, values.z,
		     BuiltAt(road, piece.along + ahead).second});
	};
	const Piece *pLast = nullptr;
	for (std::size_t stretch = 0; stretch < run.stretches; ++stretch)
		for (auto piece = first; piece != m_pieces.end() && piece->road == road; ++piece)
			if (piece->node == (run.node + stretch) % nodes)
			{
				add(*piece, 0.0);

				// Between two pieces it looks half-way from one's heading to the other's.
				if (pLast != nullptr)
					stations.back().heading = glm::normalize(pLast->heading + piece->heading);
				pLast = &*piece;
				along += piece->length;
			}
	add(*pLast, pLast->length);
	if (run.stretches == nodes)
		stations.front().heading = stations.back().heading =
		    glm::normalize(stations.front().heading + stations.back().heading);
	return stations;
}


double Roads::RepeatOf(std::size_t road) const
{
	const RoadSource &source = m_sources[road];
	const double length = m_stops[road].back().along;
	return source.closed ? length / std::max(1.0, std::round(length / source.repeat)) : source.repeat;
}


std::vector<RoadPlace> Roads::At(const glm::dvec2 &place) const
{
	std::vector<RoadPlace> places;
	const auto near = m_near.find(
	    {static_cast<std::int64_t>(std::floor(place.y / kNear)),
	     static_cast<std::int64_t>(std::floor(place.x / kNear))});
	if (near == m_near.end())
		return places;

	// The nearest piece of each road, whose pieces follow each other.
	const std::vector<std::size_t> &pieces = near->second;
	for (std::size_t next = 0; next < pieces.size();)
	{
		const std::size_t road = m_pieces[pieces[next]].road;
		const Piece *pNearest = nullptr;
		double nearest = 0.0;
		for (; next < pieces.size() && m_pieces[pieces[next]].road == road; ++next)
		{
			const Piece &piece = m_pieces[pieces[next]];
			const glm::dvec2 offset = place - piece.from;
			const double along = std::clamp(glm::dot(offset, piece.heading), 0.0, piece.length);
			const double distance = glm::length(offset - (piece.heading * along));
			if (pNearest == nullptr || distance < nearest)
			{
				pNearest = &piece;
				nearest = distance;
			}
		}

		const Piece &piece = *pNearest;
		const double end = m_stops[road].back().along;
		const glm::dvec2 offset = place - piece.from;
		const double ahead = glm::dot(offset, piece.heading);
		const double along = piece.along + std::clamp(ahead, 0.0, piece.length);
		RoadPlace here;
		here.road = road;
		here.across = (offset.y * piece.heading.x) - (offset.x * piece.heading.y);
		here.along = along;
		if (!m_sources[road].closed &&
		    ((along == 0.0 && ahead < 0.0) || (along >= end && ahead > piece.length)))
			here.along = piece.along + ahead;
		const glm::dvec4 values = Between(road, piece.node, along);
		here.width = values.y;
		here.shoulder = values.w;
		const auto [pBuilt, fromEnd] = BuiltAt(road, along);
		const bool inTunnel = pBuilt != nullptr && pBuilt->tunnel;
		if (inTunnel &&
		    (fromEnd >= kMouthLevel * m_spacing ||
		     nearest > (here.width / 2.0) + kMostTunnelSide + (kMouthCut * m_spacing)))
			continue;
		here.cut = inTunnel && fromEnd >= (kMouthLevel - kMouthCut) * m_spacing;
		here.distance = pBuilt != nullptr && !inTunnel
		                    ? std::max(nearest, (here.width / 2.0) + fromEnd)
		                    : nearest;
		const double level = (here.width / 2.0) + (kVerge * m_spacing);
		here.share = here.distance <= level || inTunnel
		                 ? 1.0
		                 : 1.0 - Eased(std::min((here.distance - level) / here.shoulder, 1.0));
		if (here.share <= 0.0)
			continue;
		here.height =
		    values.x - (std::tan(glm::radians(values.z)) * std::clamp(here.across, -level, level));
		places.push_back(here);
	}
	return places;
}


std::optional<double> Roads::Height(const glm::dvec2 &place, double own) const
{
	const std::vector<RoadPlace> places = At(place);
	if (places.empty())
		return std::nullopt;

	// Where two overlap, each by how near its middle is.
	double heights = 0.0;
	double weights = 0.0;
	double share = 0.0;
	for (const RoadPlace &here : places)
	{
		const double weight = here.share / (1.0 + (here.distance * here.distance));
		heights += here.height * weight;
		weights += weight;
		share = std::max(share, here.share);
	}
	return own + (share * ((heights / weights) - own));
}


bool Roads::IsCut(const glm::dvec2 &place) const
{
	return std::ranges::any_of(At(place), &RoadPlace::cut);
}


std::optional<StripImage> Roads::Strip(const glm::dvec2 &corner, std::uint32_t squares) const
{
	StripImage image;
	image.side = (squares * kStripTexels) + 1;
	image.texels.assign(std::size_t{image.side} * image.side, {0.0f, 1.0f, 0.0f, -kStripEnd});
	const RoadSource *pRoad = nullptr;
	for (std::uint32_t row = 0; row < image.side; ++row)
		for (std::uint32_t column = 0; column < image.side; ++column)
		{
			const std::vector<RoadPlace> places =
			    At(corner + (glm::dvec2{column, row} * (m_spacing / kStripTexels)));
			const auto past = [](const RoadPlace &here) { return here.distance - (here.width / 2.0); };
			const auto nearest = std::ranges::min_element(places, {}, past);
			if (nearest == places.end() || m_sources[nearest->road].strip.empty())
				continue;
			const RoadSource &road = m_sources[nearest->road];
			double left = (kStripVerge * m_spacing) - past(*nearest);
			if (!road.closed)
				left = std::min(
				    {nearest->along, m_stops[nearest->road].back().along - nearest->along, left});
			for (auto other = places.begin(); other != places.end(); ++other)
				if (other != nearest)
					left = std::min(left, past(*other));
			if (left > 0.0)
			{
				if (pRoad != nullptr && (pRoad->strip != road.strip || pRoad->repeat != road.repeat))
					throw std::runtime_error(
					    std::format(
					        "{} and {} are both on a tile of the ground, which has room for one strip "
					        "and "
					        "one repeat of it",
					        pRoad->path, road.path));
				pRoad = &road;
			}
			const double turn = 2.0 * std::numbers::pi * nearest->along / RepeatOf(nearest->road);
			image.texels[(std::size_t{row} * image.side) + column] = {
			    static_cast<float>(nearest->across / nearest->width),
			    static_cast<float>(std::cos(turn)), static_cast<float>(std::sin(turn)),
			    static_cast<float>(std::clamp(left, -kStripEnd, kStripEnd))};
		}
	if (pRoad == nullptr)
		return std::nullopt;
	image.strip = pRoad->strip;
	image.repeat = pRoad->repeat;
	return image;
}


std::vector<std::string> Roads::Warnings() const
{
	std::vector<std::string> warnings;
	for (std::size_t index = 0; index < m_sources.size(); ++index)
	{
		const RoadSource &road = m_sources[index];
		std::vector<double> steepest(road.nodes.size(), 0.0);
		for (const Piece &piece : m_pieces)
			if (piece.road == index)
			{
				const double climbed = Between(index, piece.node, piece.along + piece.length).x -
				                       Between(index, piece.node, piece.along).x;
				steepest[piece.node] = std::max(
				    steepest[piece.node], glm::degrees(std::atan(std::abs(climbed) / piece.length)));
			}
		for (std::size_t node = 0; node < road.nodes.size(); ++node)
		{
			if (steepest[node] > road.steepest)
				warnings.push_back(
				    std::format(
				        "{} climbs or falls {:.1f} degrees on the way to the next, where the road's "
				        "steepest is {:g}",
				        Named(road, node), steepest[node], road.steepest));
			if (std::abs(road.nodes[node].bank) > road.mostBank)
				warnings.push_back(
				    std::format(
				        "{} is banked {:g} degrees, where the road's mostBank is {:g}",
				        Named(road, node), std::abs(road.nodes[node].bank), road.mostBank));
		}
	}
	return warnings;
}


double RoadLaid(const RoadPlace &place, double texel)
{
	return std::clamp(((place.width / 2.0) - place.distance) / texel, 0.0, 1.0);
}


double ShoulderLaid(const RoadPlace &place)
{
	const double past = place.distance - (place.width / 2.0);
	return past <= 0.0 ? 1.0 : std::max(1.0 - (past / place.shoulder), 0.0);
}
} // namespace Jettison::Cook
