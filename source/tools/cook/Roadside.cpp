#include "Roadside.h"

#include <glm/geometric.hpp>
#include <glm/trigonometric.hpp>

#include <algorithm>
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
	const RoadStation &first = way.front();
	Deck deck{{first.place.x, first.height, first.place.y}, std::vector<Geometry::ModelPart>(2)};
	deck.parts[0].material = materials.road;
	deck.parts[1].material = materials.rest;

	// The cross-section at a place, clockwise as the road goes: across it, and up from its surface.
	const auto outlineAt = [&](const RoadStation &station)
	{
		const double half = station.width / 2.0;
		std::vector<glm::dvec2> outline{{half, 0.0}};
		outline.reserve(2 * (bridge.outline.size() + 1));
		for (const BridgeCorner &corner : bridge.outline)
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

	// Its two ends, the first seen from behind.
	for (const bool last : {false, true})
	{
		const RoadStation &station = last ? way.back() : first;
		const std::vector<glm::dvec2> corners = outlineAt(station);
		std::vector<std::uint32_t> triangles = Triangles(corners);
		if (triangles.empty() || std::ranges::any_of(
		                             bridge.outline, [&](const BridgeCorner &corner)
		                             { return corner.out <= -station.width / 2.0; }))
			throw std::runtime_error(
			    std::format(
			        "{}: its outline crosses itself, or goes past the middle of a road {:g} m wide",
			        bridge.path, station.width));
		if (!last)
			std::ranges::reverse(triangles);
		const auto base = static_cast<std::uint32_t>(rest.positions.size());
		const glm::dvec3 ahead{station.heading.x, 0.0, station.heading.y};
		for (const glm::dvec2 &corner : corners)
			add(rest, placeOf(station, corner), last ? ahead : -ahead, corner / materials.restRepeat);
		for (const std::uint32_t corner : triangles)
			rest.triangles.push_back(base + corner);
	}
	return deck;
}


std::vector<Standing> RowOf(
    std::span<const RoadStation> way, const RowSource &row, bool right,
    const std::function<std::optional<double>(const glm::dvec2 &)> &ground)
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
