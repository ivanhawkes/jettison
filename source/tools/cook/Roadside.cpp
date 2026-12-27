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

// How far under its road a tunnel's walls at its mouths go, in metres, for the ground beside it to meet them.
constexpr double kMouthFoot = 1.0;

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


// The walls at a tunnel's mouths: how far they go into it, how far out from the road's edge, and how high
// each is over the road.
struct Mouths
{
	double depth{0.0};
	double aside{0.0};
	std::array<double, 2> tops{};
};


// The outline and its mirror drawn along the way, with the road between them, and closed at its two ends:
// a bridge's by its cross-section, a tunnel's by the walls round its mouths.
Deck Swept(
    std::span<const RoadStation> way, const std::string &path, std::span<const BridgeCorner> corners,
    const DeckMaterials &materials, const std::optional<Mouths> &mouths)
{
	const RoadStation &first = way.front();
	Deck deck{{first.place.x, first.height, first.place.y}, std::vector<Geometry::ModelPart>(mouths ? 3 : 2)};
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
	// Round a lining's arch one side's light goes over into the next's, and not where a wall meets a walk.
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
		const double aside = mouths ? half + mouths->aside : 0.0;
		const double top = mouths ? mouths->tops[last ? 1 : 0] : 0.0;
		if (mouths)
			for (const glm::dvec2 &corner :
			     {glm::dvec2{-half, -kMouthFoot}, glm::dvec2{-aside, -kMouthFoot}, glm::dvec2{-aside, top},
			      glm::dvec2{aside, top}, glm::dvec2{aside, -kMouthFoot}, glm::dvec2{half, -kMouthFoot}})
				face.push_back(corner);
		std::vector<std::uint32_t> triangles = Triangles(face);
		if (triangles.empty() ||
		    std::ranges::any_of(
		        corners, [&](const BridgeCorner &corner) { return corner.out <= -half; }))
			throw std::runtime_error(
			    std::format(
			        "{}: its outline crosses itself, or goes past the middle of a road {:g} m wide", path,
			        station.width));
		if (!last)
			std::ranges::reverse(triangles);
		const auto base = static_cast<std::uint32_t>(end.positions.size());
		const glm::dvec3 ahead{station.heading.x, 0.0, station.heading.y};
		const glm::dvec3 out = last ? ahead : -ahead;
		for (const glm::dvec2 &corner : face)
			add(end, placeOf(station, corner), out, corner / materials.restRepeat);
		for (const std::uint32_t corner : triangles)
			end.triangles.push_back(base + corner);
		if (!mouths)
			continue;

		// The wall's top, its two sides and its back, each from two of its corners.
		const auto side = [&](const glm::dvec2 &from, const glm::dvec2 &to, const glm::dvec3 &normal)
		{
			const auto corner = static_cast<std::uint32_t>(end.positions.size());
			const double length = glm::distance(from, to);
			for (const double in : {0.0, mouths->depth})
			{
				add(end, placeOf(station, from) - (out * in), normal,
				    glm::dvec2{0.0, in} / materials.restRepeat);
				add(end, placeOf(station, to) - (out * in), normal,
				    glm::dvec2{length, in} / materials.restRepeat);
			}
			if (last)
				end.triangles.insert(
				    end.triangles.end(),
				    {corner, corner + 2, corner + 1, corner + 1, corner + 2, corner + 3});
			else
				end.triangles.insert(
				    end.triangles.end(),
				    {corner, corner + 1, corner + 2, corner + 1, corner + 3, corner + 2});
		};
		const glm::dvec2 right = RightOf(station.heading);
		const glm::dvec3 across{right.x, 0.0, right.y};
		side({-aside, -kMouthFoot}, {-aside, top}, -across);
		side({-aside, top}, {aside, top}, kUp);
		side({aside, top}, {aside, -kMouthFoot}, across);
		const auto back = static_cast<std::uint32_t>(end.positions.size());
		for (const glm::dvec2 &corner : face)
			add(end, placeOf(station, corner) - (out * mouths->depth), -out,
			    corner / materials.restRepeat);
		for (std::size_t corner = 0; corner < triangles.size(); corner += 3)
			end.triangles.insert(
			    end.triangles.end(),
			    {back + triangles[corner], back + triangles[corner + 2], back + triangles[corner + 1]});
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
			        "{}: a corner is under the road, over {} m up or over {:g} m past the road's edge", path,
			        kFurthest, kMostTunnelSide));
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
	Mouths mouths{MouthDepth(spacing), kMostTunnelSide + (2.0 * kMouthCut * spacing), {}};
	if (way.back().along - way.front().along <= 2.0 * mouths.depth)
		throw std::runtime_error(
		    std::format(
		        "{}: a tunnel is longer than its two mouths, {:g} m", tunnel.path, 2.0 * mouths.depth));
	const double crown = std::ranges::max(tunnel.outline, {}, &BridgeCorner::up).up;
	for (const bool last : {false, true})
	{
		const RoadStation &station = last ? way.back() : way.front();
		const glm::dvec2 in = station.heading * (last ? -1.0 : 1.0);
		const double half = (station.width / 2.0) + mouths.aside;
		double top = crown;
		constexpr double kLooks = 16.0;
		for (double ahead = 0.0; ahead <= kLooks; ++ahead)
			for (double across = -kLooks; across <= kLooks; ++across)
				if (const std::optional<double> height = ground(
				        station.place + (in * (ahead / kLooks * mouths.depth)) +
				        (RightOf(station.heading) * (across / kLooks * half))))
					top = std::max(top, *height - station.height);
		mouths.tops[last ? 1 : 0] = top + tunnel.parapet;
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
