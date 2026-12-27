#include "Roadside.h"

#include <glm/geometric.hpp>
#include <glm/trigonometric.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <format>
#include <numeric>
#include <stdexcept>

#include <jettison/reflect/Reflect.h>
#include <jettison/serialise/Archive.h>

namespace Jettison::Cook
{
namespace
{
constexpr Serialise::FormatVersion kRoadsideVersion{1};

// How far over the ground a bridge's road is, in metres, more than the ground drawn may be from its
// heights, and within how far of the bridge's end it rises to that: a slope of two degrees that no
// wheel feels.
constexpr double kDeckLift = 0.03;
constexpr double kDeckRise = 1.0;

// The furthest a corner of a cross-section or a row may be from the road's edge, in metres, and the
// nearest one of a row to the next, which bounds what a file has the cook make.
constexpr double kFurthest = 100.0;
constexpr double kNearest = 0.25;

// How far under its road a tunnel's walls at its mouths go, in metres, for the ground beside it to meet
// them.
constexpr double kMouthFoot = 1.0;

// How far round a tunnel's lining the wall at its mouth stays clear of it at the back, in the ground,
// in metres.
constexpr double kMouthGap = 0.1;

// Between two sides of a lining that turn by more than this many degrees there is an edge to see.
constexpr float kSharpTurn = 30.0f;

constexpr glm::dvec3 kUp{0.0, 1.0, 0.0};


void RegisterTypes()
{
	static const bool registered = []
	{
		using namespace Reflect;
		RegisterType<BridgeCorner>("Cook.BridgeCorner")
		    .Field<&BridgeCorner::out>("out", Attribute::Saved)
		    .Field<&BridgeCorner::up>("up", Attribute::Saved);
		RegisterType<BridgeSource>("Cook.BridgeSource")
		    .Field<&BridgeSource::material>("material", Attribute::Saved)
		    .Field<&BridgeSource::outline>("outline", Attribute::Saved)
		    .Field<&BridgeSource::model>("model", Attribute::Saved);
		RegisterType<TunnelSource>("Cook.TunnelSource")
		    .Field<&TunnelSource::material>("material", Attribute::Saved)
		    .Field<&TunnelSource::outline>("outline", Attribute::Saved)
		    .Field<&TunnelSource::parapet>("parapet", Attribute::Saved);
		RegisterType<RowSource>("Cook.RowSource")
		    .Field<&RowSource::model>("model", Attribute::Saved)
		    .Field<&RowSource::out>("out", Attribute::Saved)
		    .Field<&RowSource::every>("every", Attribute::Saved)
		    .Field<&RowSource::joined>("joined", Attribute::Saved)
		    .Field<&RowSource::solid>("solid", Attribute::Saved);
		return true;
	}();
	(void)registered;
}


template <typename Source>
Source Read(std::string_view text, const std::string &path, std::string_view kind)
{
	RegisterTypes();
	try
	{
		auto source = Serialise::YamlArchive::Read<Source>(text, kRoadsideVersion);
		source.path = path;
		return source;
	}
	catch (const std::exception &error)
	{
		throw std::runtime_error(std::format("{}: it is not {}: {}", path, kind, error.what()));
	}
}


// Written so a NaN is out of range too.
bool Within(double value)
{
	return std::abs(value) <= kFurthest;
}


// To the right of a heading, both by x and z.
glm::dvec2 RightOf(const glm::dvec2 &heading)
{
	return {-heading.y, heading.x};
}


// Above nought where the way from a to b to c turns to the left, x to the right and y up.
double Turning(const glm::dvec2 &a, const glm::dvec2 &b, const glm::dvec2 &c)
{
	return ((b.x - a.x) * (c.y - b.y)) - ((b.y - a.y) * (c.x - b.x));
}


// The triangles of a polygon whose corners go clockwise, by those corners: one that has no other corner
// in it is cut off at a time. None for a polygon that crosses itself.
std::vector<std::uint32_t> Triangles(std::span<const glm::dvec2> polygon)
{
	std::vector<std::uint32_t> left(polygon.size());
	std::iota(left.begin(), left.end(), 0u);
	std::vector<std::uint32_t> triangles;
	while (left.size() > 2)
	{
		std::size_t cut = left.size();
		for (std::size_t index = 0; index < left.size() && cut == left.size(); ++index)
		{
			const glm::dvec2 a = polygon[left[(index + left.size() - 1) % left.size()]];
			const glm::dvec2 b = polygon[left[index]];
			const glm::dvec2 c = polygon[left[(index + 1) % left.size()]];
			const auto isIn = [&](std::uint32_t corner)
			{
				const glm::dvec2 at = polygon[corner];
				return at != a && at != b && at != c && Turning(a, b, at) <= 0.0 &&
				       Turning(b, c, at) <= 0.0 && Turning(c, a, at) <= 0.0;
			};
			if (Turning(a, b, c) < 0.0 && std::ranges::none_of(left, isIn))
				cut = index;
		}
		if (cut == left.size())
			return {};
		for (const std::size_t corner : {cut + left.size() - 1, cut, cut + 1})
			triangles.push_back(left[corner % left.size()]);
		left.erase(left.begin() + static_cast<std::ptrdiff_t>(cut));
	}
	return triangles;
}


// A row's way: the road's, moved to one side.
class SideWay
{
  public:
	SideWay(std::span<const RoadStation> way, double out, bool right)
	{
		for (const RoadStation &station : way)
		{
			const double aside = ((station.width / 2.0) + out) * (right ? 1.0 : -1.0);
			const glm::dvec2 place = station.place + (RightOf(station.heading) * aside);
			m_along.push_back(
			    m_places.empty() ? 0.0 : m_along.back() + glm::distance(m_places.back(), place));
			m_places.push_back(place);
		}
	}


	double Length() const
	{
		return m_along.back();
	}


	glm::dvec2 At(double along) const
	{
		const std::size_t piece = PieceAt(along);
		const double length = m_along[piece + 1] - m_along[piece];
		return glm::mix(m_places[piece], m_places[piece + 1], (along - m_along[piece]) / length);
	}


	glm::dvec2 HeadingAt(double along) const
	{
		const std::size_t piece = PieceAt(along);
		return glm::normalize(m_places[piece + 1] - m_places[piece]);
	}

  private:
	// One with a length, which the side of a sharp bend may leave another without.
	std::size_t PieceAt(double along) const
	{
		const auto after = std::ranges::upper_bound(m_along, std::min(along, Length()));
		const auto end = after == m_along.end() ? std::ranges::lower_bound(m_along, Length()) : after;
		return static_cast<std::size_t>(end - m_along.begin()) - 1;
	}

	std::vector<glm::dvec2> m_places;
	std::vector<double> m_along;
};


// Axes with -Z along a way, for what stands on its right, and turned about for what stands on its left,
// so that +X is away from the road on both.
glm::dmat3 Facing(const glm::dvec3 &along, bool right)
{
	const glm::dvec3 ahead = right ? along : -along;
	const glm::dvec3 across = glm::normalize(glm::cross(ahead, kUp));
	return {across, glm::cross(across, ahead), -ahead};
}


// The wall round a tunnel's mouth, across the road and up from its surface: the line of its top, from
// the left, at its face and at its back, and how far down it goes.
struct Mouth
{
	std::vector<glm::dvec2> front;
	std::vector<glm::dvec2> back;
	double foot{0.0};
};

// Those at a tunnel's two ends, and how far they go into it.
struct Mouths
{
	double depth{0.0};
	std::array<Mouth, 2> ends;
};


// The line that is over all the points given and has no hollow in it, from the left.
std::vector<glm::dvec2> LineOver(std::vector<glm::dvec2> points)
{
	std::ranges::sort(points, {}, [](const glm::dvec2 &point) { return std::pair{point.x, point.y}; });
	std::vector<glm::dvec2> line;
	for (const glm::dvec2 &point : points)
	{
		// A bump of a few centimetres is straight on.
		constexpr double kStraight = 0.05;
		while (!line.empty() &&
		       (line.back().x == point.x ||
		        (line.size() > 1 && Turning(line[line.size() - 2], line.back(), point) > -kStraight)))
			line.pop_back();
		line.push_back(point);
	}
	return line;
}


// How high a line from the left is at a place between its ends.
double HeightOf(std::span<const glm::dvec2> line, double across)
{
	std::size_t next = 1;
	while (next + 1 < line.size() && line[next].x < across)
		++next;
	const glm::dvec2 from = line[next - 1];
	const glm::dvec2 to = line[next];
	return from.y + ((to.y - from.y) * (across - from.x) / (to.x - from.x));
}


// The outline and its mirror drawn along the way, with the road between them, and closed at its two
// ends: a bridge's by its cross-section, a tunnel's by the walls round its mouths.
Deck Swept(
    std::span<const RoadStation> way, const std::string &path, std::span<const BridgeCorner> corners,
    const DeckMaterials &materials, const std::optional<Mouths> &mouths)
{
	const RoadStation &first = way.front();
	Deck deck{
	    {first.place.x, first.height, first.place.y}, std::vector<Geometry::ModelPart>(mouths ? 3 : 2)};
	deck.parts[0].material = materials.road;
	deck.parts[1].material = materials.rest;
	deck.parts.back().material = materials.rest;

	// The cross-section at a place, clockwise as the road goes: across it, and up from its surface.
	const auto outlineAt = [&](const RoadStation &station)
	{
		const double half = station.width / 2.0;
		std::vector<glm::dvec2> outline{{half, 0.0}};
		outline.reserve(2 * (corners.size() + 1));
		for (const BridgeCorner &corner : corners)
			outline.emplace_back(half + corner.out, corner.up);
		for (std::size_t corner = outline.size(); corner > 0; --corner)
			outline.emplace_back(-outline[corner - 1].x, outline[corner - 1].y);
		return outline;
	};
	const auto placeOf = [&](const RoadStation &station, const glm::dvec2 &corner)
	{
		const glm::dvec2 place = station.place + (RightOf(station.heading) * corner.x);
		const double surface = station.height - (std::tan(glm::radians(station.bank)) * corner.x) +
		                       (kDeckLift * std::min(station.onBridge / kDeckRise, 1.0));
		return glm::dvec3{place.x, surface + corner.y, place.y} - deck.origin;
	};
	const auto add = [](Geometry::ModelPart &part, const glm::dvec3 &place, const glm::dvec3 &normal,
	                    const glm::dvec2 &uv)
	{
		part.positions.emplace_back(place);
		part.normals.emplace_back(normal);
		part.uvs.emplace_back(uv);
	};

	// A side of the cross-section drawn along the whole way, u along it from the one given to the
	// other.
	const auto sweep = [&](Geometry::ModelPart &part, const auto &sideAt, const auto &uvAt)
	{
		const auto base = static_cast<std::uint32_t>(part.positions.size());
		for (std::size_t index = 0; index < way.size(); ++index)
		{
			const auto [from, to] = sideAt(way[index]);
			const glm::dvec3 here = placeOf(way[index], from);
			const glm::dvec3 there = placeOf(way[index], to);
			const RoadStation &before = way[index == 0 ? 0 : index - 1];
			const RoadStation &after = way[std::min(index + 1, way.size() - 1)];
			const glm::dvec3 ahead =
			    placeOf(after, sideAt(after).first) - placeOf(before, sideAt(before).first);
			const glm::dvec3 normal = glm::normalize(glm::cross(there - here, ahead));
			add(part, here, normal, uvAt(way[index], from, false));
			add(part, there, normal, uvAt(way[index], to, true));
			if (index == 0)
				continue;
			const std::uint32_t corner = base + (static_cast<std::uint32_t>(index) * 2);
			part.triangles.insert(
			    part.triangles.end(), {corner - 2, corner - 1, corner, corner - 1, corner + 1, corner});
		}
	};

	// From whole repeats, so that a long road's coordinates are no coarser than a short one's.
	const double skipped = std::floor(first.along / materials.roadRepeat);
	sweep(
	    deck.parts[0],
	    [](const RoadStation &station)
	    {
		    const double half = station.width / 2.0;
		    return std::pair{glm::dvec2{-half, 0.0}, glm::dvec2{half, 0.0}};
	    },
	    [&](const RoadStation &station, const glm::dvec2 &corner, bool right)
	    {
		    return glm::dvec2{
		        materials.strip ? (right ? 1.0 : 0.0) : corner.x / materials.roadRepeat,
		        skipped - (station.along / materials.roadRepeat)};
	    });
	Geometry::ModelPart &rest = deck.parts[1];
	const std::vector<glm::dvec2> outline = outlineAt(first);
	double round = 0.0;
	for (std::size_t side = 0; side + 1 < outline.size(); ++side)
	{
		const double length = glm::distance(outline[side], outline[side + 1]);
		if (length == 0.0)
			continue;
		sweep(
		    rest,
		    [&](const RoadStation &station)
		    {
			    const std::vector<glm::dvec2> here = outlineAt(station);
			    return std::pair{here[side], here[side + 1]};
		    },
		    [&](const RoadStation &station, const glm::dvec2 & /*corner*/, bool to)
		    {
			    return glm::dvec2{station.along - first.along, round + (to ? length : 0.0)} /
			           materials.restRepeat;
		    });
		round += length;
	}
	// Round a lining's arch one side's light goes over into the next's, and not where a wall meets a
	// walk.
	const std::size_t swept = 2 * way.size();
	for (std::size_t corner = 1; mouths && corner + swept <= rest.normals.size(); corner += 2)
	{
		glm::vec3 &here = rest.normals[corner];
		glm::vec3 &next = rest.normals[corner + swept - 1];
		if (glm::dot(here, next) > std::cos(glm::radians(kSharpTurn)))
			here = next = glm::normalize(here + next);
	}

	// Its two ends, the first seen from behind.
	Geometry::ModelPart &end = deck.parts.back();
	for (const bool last : {false, true})
	{
		const RoadStation &station = last ? way.back() : first;
		std::vector<glm::dvec2> face = outlineAt(station);
		const double half = station.width / 2.0;
		const Mouth *pMouth = mouths ? &mouths->ends[last ? 1 : 0] : nullptr;
		std::vector<glm::dvec2> behind;
		if (pMouth != nullptr)
		{
			// The room goes through the wall's back where the lining has got to by there, round a bend
			// too.
			std::size_t next = 1;
			const auto stationAt = [&](std::size_t in) -> const RoadStation &
			{ return way[last ? way.size() - 1 - in : in]; };
			const auto goneAt = [&](std::size_t in)
			{ return std::abs(stationAt(in).along - station.along); };
			while (next + 1 < way.size() && goneAt(next) < mouths->depth)
				++next;
			const double share = (mouths->depth - goneAt(next - 1)) / (goneAt(next) - goneAt(next - 1));
			const std::vector<glm::dvec2> from = outlineAt(stationAt(next - 1));
			const std::vector<glm::dvec2> to = outlineAt(stationAt(next));
			const glm::dvec2 right = RightOf(station.heading);
			const double crown = std::ranges::max(corners, {}, &BridgeCorner::up).up;
			for (std::size_t corner = 0; corner < from.size(); ++corner)
			{
				const glm::dvec3 place = glm::mix(
				                             placeOf(stationAt(next - 1), from[corner]),
				                             placeOf(stationAt(next), to[corner]), share) -
				                         placeOf(station, {0.0, 0.0});
				const double across = glm::dot(glm::dvec2{place.x, place.z}, right);
				const double up = place.y + (std::tan(glm::radians(station.bank)) * across);
				behind.emplace_back(
				    across + std::copysign(kMouthGap, from[corner].x),
				    up + std::copysign(kMouthGap, from[corner].y - (crown / 2.0)));
			}
			for (const auto &[pFace, pTop] :
			     {std::pair{&face, &pMouth->front}, std::pair{&behind, &pMouth->back}})
			{
				pFace->emplace_back(-half, pMouth->foot);
				pFace->emplace_back(pTop->front().x, pMouth->foot);
				pFace->insert(pFace->end(), pTop->begin(), pTop->end());
				pFace->emplace_back(pTop->back().x, pMouth->foot);
				pFace->emplace_back(half, pMouth->foot);
			}
		}
		std::vector<std::uint32_t> triangles = Triangles(face);
		std::vector<std::uint32_t> back = Triangles(behind);
		if (triangles.empty() || (pMouth != nullptr && back.empty()) ||
		    std::ranges::any_of(
		        corners, [&](const BridgeCorner &corner) { return corner.out <= -half; }))
			throw std::runtime_error(
			    std::format(
			        "{}: its outline crosses itself, or goes past the middle of a road {:g} m wide",
			        path, station.width));
		if (!last)
			std::ranges::reverse(triangles);
		const auto base = static_cast<std::uint32_t>(end.positions.size());
		const glm::dvec3 ahead{station.heading.x, 0.0, station.heading.y};
		const glm::dvec3 out = last ? ahead : -ahead;
		for (const glm::dvec2 &corner : face)
			add(end, placeOf(station, corner), out, corner / materials.restRepeat);
		for (const std::uint32_t corner : triangles)
			end.triangles.push_back(base + corner);
		if (pMouth == nullptr)
			continue;

		// The wall's back, and its top and its two sides, which go from the face to that: each way
		// round as seen from outside at the tunnel's last mouth.
		if (last)
			std::ranges::reverse(back);
		const auto backBase = static_cast<std::uint32_t>(end.positions.size());
		const auto placeAt = [&](const glm::dvec2 &corner, double in)
		{ return placeOf(station, corner) - (out * in); };
		for (const glm::dvec2 &corner : behind)
			add(end, placeAt(corner, mouths->depth), -out, corner / materials.restRepeat);
		for (const std::uint32_t corner : back)
			end.triangles.push_back(backBase + corner);

		// Three corners, each across, up and in, and what its image goes along across.
		const auto fill = [&](std::array<glm::dvec3, 3> corners, bool isTop)
		{
			if (!last)
				std::swap(corners[1], corners[2]);
			std::array<glm::dvec3, 3> places;
			std::ranges::transform(
			    corners, places.begin(),
			    [&](const glm::dvec3 &at) { return placeAt({at.x, at.y}, at.z); });
			const glm::dvec3 normal =
			    glm::normalize(glm::cross(places[1] - places[0], places[2] - places[0]));
			for (std::size_t corner = 0; corner < 3; ++corner)
			{
				end.triangles.push_back(static_cast<std::uint32_t>(end.positions.size()));
				const glm::dvec3 &at = corners[corner];
				add(end, places[corner], normal,
				    glm::dvec2{isTop ? at.x : at.y, at.z} / materials.restRepeat);
			}
		};
		const double depth = mouths->depth;
		const auto side = [&](const glm::dvec2 &front, const glm::dvec2 &rear, bool right)
		{
			const glm::dvec3 foot{front.x, pMouth->foot, 0.0};
			std::array<glm::dvec3, 3> lower{foot, {front.x, pMouth->foot, depth}, {rear, depth}};
			std::array<glm::dvec3, 3> upper{foot, {rear, depth}, {front, 0.0}};
			if (right)
				for (std::array<glm::dvec3, 3> *pHalf : {&lower, &upper})
					std::swap((*pHalf)[1], (*pHalf)[2]);
			fill(lower, false);
			fill(upper, false);
		};
		side(pMouth->front.front(), pMouth->back.front(), false);
		side(pMouth->front.back(), pMouth->back.back(), true);

		// Along the two lines of its top at once, whichever's next corner is the nearer.
		for (std::size_t at = 0, over = 0;
		     at + 1 < pMouth->front.size() || over + 1 < pMouth->back.size();)
		{
			const glm::dvec3 here{pMouth->front[at], 0.0};
			const glm::dvec3 there{pMouth->back[over], depth};
			const bool isFront =
			    over + 1 == pMouth->back.size() ||
			    (at + 1 < pMouth->front.size() && pMouth->front[at + 1].x <= pMouth->back[over + 1].x);
			fill(
			    {here, there,
			     isFront ? glm::dvec3{pMouth->front[++at], 0.0}
			             : glm::dvec3{pMouth->back[++over], depth}},
			    true);
		}
	}
	return deck;
}
} // namespace


BridgeSource ReadBridge(std::string_view text, const std::string &path)
{
	BridgeSource bridge = Read<BridgeSource>(text, path, "a bridge");
	const bool built = !bridge.material.empty() && bridge.outline.size() >= 2;
	const bool modelled = bridge.material.empty() && bridge.outline.empty();
	if (bridge.model.empty() ? !built : !modelled)
		throw std::runtime_error(
		    std::format(
		        "{}: a bridge needs a material and an outline of two corners at least, or a model "
		        "alone",
		        path));
	for (const BridgeCorner &corner : bridge.outline)
		if (!Within(corner.out) || !Within(corner.up))
			throw std::runtime_error(
			    std::format("{}: a corner is over {} m from the road's edge", path, kFurthest));
	return bridge;
}


TunnelSource ReadTunnel(std::string_view text, const std::string &path)
{
	TunnelSource tunnel = Read<TunnelSource>(text, path, "a tunnel");
	if (tunnel.material.empty() || tunnel.outline.size() < 2 || !(tunnel.parapet >= 0.0) ||
	    !Within(tunnel.parapet))
		throw std::runtime_error(
		    std::format(
		        "{}: a tunnel needs a material, an outline of two corners at least and a parapet of 0 "
		        "to {}",
		        path, kFurthest));
	for (const BridgeCorner &corner : tunnel.outline)
		if (!Within(corner.out) || corner.out > kMostTunnelSide || !(corner.up >= 0.0) ||
		    !Within(corner.up))
			throw std::runtime_error(
			    std::format(
			        "{}: a corner is under the road, over {} m up or over {:g} m past the road's edge",
			        path, kFurthest, kMostTunnelSide));
	return tunnel;
}


RowSource ReadRow(std::string_view text, const std::string &path)
{
	RowSource row = Read<RowSource>(text, path, "what stands beside a road");
	if (row.model.empty() || !Within(row.out) || !(row.every >= kNearest) || !std::isfinite(row.every))
		throw std::runtime_error(
		    std::format(
		        "{}: what stands beside a road needs a model, an out of at most {} and an every of {} "
		        "at least",
		        path, kFurthest, kNearest));
	return row;
}


Deck DeckOf(
    std::span<const RoadStation> way, const BridgeSource &bridge, const DeckMaterials &materials)
{
	return Swept(way, bridge.path, bridge.outline, materials, std::nullopt);
}


double MouthDepth(double spacing)
{
	return (kMouthLevel + kMouthCut) * spacing;
}


Deck LiningOf(
    std::span<const RoadStation> way, const TunnelSource &tunnel, const DeckMaterials &materials,
    double spacing, const GroundHeight &ground)
{
	Mouths mouths{MouthDepth(spacing), {}};
	if (way.back().along - way.front().along <= 2.0 * mouths.depth)
		throw std::runtime_error(
		    std::format(
		        "{}: a tunnel is longer than its two mouths, {:g} m", tunnel.path, 2.0 * mouths.depth));
	for (const bool last : {false, true})
	{
		const RoadStation &station = last ? way.back() : way.front();
		const glm::dvec2 in = station.heading * (last ? -1.0 : 1.0);
		const double half = station.width / 2.0;

		// As far out as a triangle of the ground with a corner that is cut can go, and no further.
		const double cut = half + kMostTunnelSide + (kMouthCut * spacing);
		const double aside = cut + (kMouthCut * spacing);
		Mouth &mouth = mouths.ends[last ? 1 : 0];
		mouth.front = {{-aside, 0.0}, {aside, 0.0}};
		for (const BridgeCorner &corner : tunnel.outline)
			for (const double across : {-half - corner.out, half + corner.out})
				mouth.front.emplace_back(across, corner.up);
		mouth.back = mouth.front;

		// The ground beside it and over it, the road's own in the mouth left out: that of the first
		// third for its face, and of the rest for its back.
		constexpr double kLooks = 16.0;
		std::vector<glm::dvec3> looks;
		for (double ahead = 0.0; ahead <= kLooks; ++ahead)
			for (double look = -kLooks; look <= kLooks; ++look)
			{
				const double far = ahead / kLooks * mouths.depth;
				const double across = look / kLooks * aside;
				const std::optional<double> height =
				    ground(station.place + (in * far) + (RightOf(station.heading) * across));
				if (!height || (far < kMouthLevel * spacing && std::abs(across) < cut))
					continue;
				const double up =
				    *height - station.height + (std::tan(glm::radians(station.bank)) * across);
				looks.emplace_back(across, up, far / mouths.depth);
				(far * 3.0 <= mouths.depth ? mouth.front : mouth.back).emplace_back(across, up);
				mouth.foot = std::min(mouth.foot, up);
			}
		mouth.foot -= kMouthFoot;
		mouth.front = LineOver(std::move(mouth.front));
		mouth.back = LineOver(std::move(mouth.back));

		// Between the two it is straight, and goes over a hump there too.
		double lift = 0.0;
		for (const glm::dvec3 &look : looks)
			lift = std::max(
			    lift,
			    look.y - glm::mix(HeightOf(mouth.front, look.x), HeightOf(mouth.back, look.x), look.z));
		for (std::vector<glm::dvec2> *pLine : {&mouth.front, &mouth.back})
			for (glm::dvec2 &corner : *pLine)
				corner.y += lift + tunnel.parapet;
	}
	return Swept(way, tunnel.path, tunnel.outline, materials, mouths);
}


std::vector<Standing> RowOf(
    std::span<const RoadStation> way, const RowSource &row, bool right, const GroundHeight &ground)
{
	std::vector<Standing> standings;
	const SideWay side{way, row.out, right};
	if (!(side.Length() > 0.0))
		return standings;
	const double count = std::max(1.0, std::round(side.Length() / row.every));
	const double step = side.Length() / count;
	const auto on = [&](double along) -> std::optional<glm::dvec3>
	{
		const glm::dvec2 place = side.At(along);
		const std::optional<double> height = ground(place);
		return height ? std::optional{glm::dvec3{place.x, *height, place.y}} : std::nullopt;
	};
	for (double index = 0.0; index < count; ++index)
	{
		const double middle = (index + 0.5) * step;
		if (row.joined)
		{
			const std::optional<glm::dvec3> from = on(index * step);
			const std::optional<glm::dvec3> to = on((index + 1.0) * step);
			if (from && to)
				standings.push_back({(*from + *to) / 2.0, Facing(glm::normalize(*to - *from), right)});
		}
		else if (const std::optional<glm::dvec3> place = on(middle))
		{
			const glm::dvec2 heading = side.HeadingAt(middle);
			standings.push_back({*place, Facing({heading.x, 0.0, heading.y}, right)});
		}
	}
	return standings;
}


Standing Across(std::span<const RoadStation> way)
{
	const RoadStation &first = way.front();
	const glm::dvec2 over = way.back().place - first.place;
	const glm::dvec2 heading = over == glm::dvec2{0.0} ? first.heading : glm::normalize(over);
	return {{first.place.x, first.height, first.place.y}, Facing({heading.x, 0.0, heading.y}, true)};
}


glm::dvec3 AnglesOf(const glm::dmat3 &turn)
{
	// About X, then the new Y, then the new Z, and right for a turn straight about Y too, where the
	// first and the last are about one line.
	const double x = std::atan2(-turn[2][1], turn[2][2]);
	const double cosine = std::cos(x);
	const double sine = std::sin(x);
	return {
	    x, std::atan2(turn[2][0], std::hypot(turn[0][0], turn[1][0])),
	    std::atan2(
	        (cosine * turn[0][1]) + (sine * turn[0][2]), (cosine * turn[1][1]) + (sine * turn[1][2]))};
}
} // namespace Jettison::Cook
