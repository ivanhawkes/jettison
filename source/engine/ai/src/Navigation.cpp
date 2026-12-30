#include <jettison/ai/Navigation.h>

#include <jettison/ai/Types.h>
#include <jettison/core/Log.h>
#include <jettison/math/Vector.h>
#include <jettison/serialise/Archive.h>
#include <jettison/sim/DefinitionRegistry.h>
#include <jettison/vfs/FileSystem.h>

#include <glm/common.hpp>
#include <glm/geometric.hpp>
#include <glm/gtc/quaternion.hpp>
#include <glm/vec2.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <filesystem>
#include <format>
#include <limits>
#include <queue>
#include <set>
#include <stdexcept>
#include <tuple>

namespace Jettison::Ai
{
namespace
{
constexpr Core::Category kNavigation{"navigation"};

// Where a terrain's clusters have their collision files, by its name, and so what their pieces are
// called.
constexpr std::string_view kTerrainCollision = "collision/terrain";

// The numbers a point takes, and the points a triangle does.
constexpr std::size_t kNumbers = 3;
constexpr std::size_t kPoints = 3;

constexpr std::size_t kFewestSides = 3;

// The farthest row or column of a tile, so that a place on one is well inside a double's whole numbers.
constexpr std::int32_t kFarthestTile = 1'000'000;

// The largest a walker, and the most a surface or a link costs: past any a game has, and far inside
// what the sums on a way can hold.
constexpr float kLargestWalker = 100.0f;
constexpr float kSteepestSlope = 89.0f;
constexpr float kLeastCost = 0.01f;
constexpr float kMostCost = 1.0e6f;

// Two edges lie on one line within this, in metres: what a cut's corners are off by is a double's
// rounding, far less.
constexpr double kOnLine = 1.0e-3;

// The narrowest opening between two polygons, in metres, and the least piece a cut leaves, in square
// metres. A mesh is where a walker's middle may be, so any opening is wide enough; these leave out what
// rounding makes.
constexpr double kLeastOpening = 0.01;
constexpr double kLeastPiece = 1.0e-4;

// A blocker whose top is no more than this over the ground, in metres, is under foot.
constexpr double kUnderFoot = 0.05;

// How far off the mesh a link's ends may be, in metres.
constexpr double kLinkReach = 1.0;

// How far apart the points of a line drawn on the ground are, in metres.
constexpr double kLineStep = 1.0;


// The most two polygons either side of a tile's edge may differ in height by.
double StepOver(const WalkerDefinition &walker, double heightCell)
{
	return double{walker.step} + (2.0 * heightCell);
}


// Above nought where v is to the left of u, X being to the right and Z up the page.
double Cross(const glm::dvec3 &u, const glm::dvec3 &v)
{
	return (u.x * v.z) - (u.z * v.x);
}


double DotAcross(const glm::dvec3 &u, const glm::dvec3 &v)
{
	return (u.x * v.x) + (u.z * v.z);
}


// Twice the polygon's area from above, above nought for corners counter-clockwise.
double TwiceArea(std::span<const glm::dvec3> corners)
{
	double area = 0.0;
	for (std::size_t corner = 1; corner + 1 < corners.size(); ++corner)
		area += Cross(corners[corner] - corners[0], corners[corner + 1] - corners[0]);
	return area;
}


glm::dvec3 ClosestOn(const glm::dvec3 &from, const glm::dvec3 &to, const glm::dvec3 &point)
{
	const glm::dvec3 along = to - from;
	const double length = DotAcross(along, along);
	const double share =
	    length > 0.0 ? std::clamp(DotAcross(point - from, along) / length, 0.0, 1.0) : 0.0;
	return from + (along * share);
}


// The point itself where it is over the convex polygon, or the nearest of its edges to it, from above.
glm::dvec3 ClosestIn(std::span<const glm::dvec3> corners, const glm::dvec3 &point)
{
	bool inside = true;
	double least = std::numeric_limits<double>::infinity();
	glm::dvec3 closest = point;
	for (std::size_t corner = 0; corner < corners.size(); ++corner)
	{
		const glm::dvec3 &from = corners[corner];
		const glm::dvec3 &to = corners[(corner + 1) % corners.size()];
		if (Cross(to - from, point - from) >= 0.0)
			continue;
		inside = false;
		const glm::dvec3 on = ClosestOn(from, to, point);
		const double distance = DotAcross(on - point, on - point);
		if (distance < least)
		{
			least = distance;
			closest = on;
		}
	}
	return inside ? point : closest;
}


// Where the straight way from here to the goal crosses the edge, or the edge's nearest to that.
glm::dvec3 Crossing(
    const glm::dvec3 &at, const glm::dvec3 &goal, const glm::dvec3 &right, const glm::dvec3 &left)
{
	const glm::dvec3 way = goal - at;
	const glm::dvec3 edge = left - right;
	const double across = Cross(way, edge);
	if (across == 0.0)
		return ClosestOn(right, left, at);
	const double travelled = Cross(right - at, edge) / across;
	if (travelled <= 0.0)
		return ClosestOn(right, left, at);
	if (travelled >= 1.0)
		return ClosestOn(right, left, goal);
	return right + (edge * std::clamp(Cross(way, at - right) / across, 0.0, 1.0));
}


// The stretch of the first edge that the second lies along, from the first's start, or none.
std::optional<std::pair<glm::dvec3, glm::dvec3>> Shared(
    const glm::dvec3 &from, const glm::dvec3 &to, const glm::dvec3 &otherFrom,
    const glm::dvec3 &otherTo)
{
	const glm::dvec3 along = to - from;
	const double length = std::sqrt(DotAcross(along, along));
	if (length < kLeastOpening || std::abs(Cross(along, otherFrom - from)) > kOnLine * length ||
	    std::abs(Cross(along, otherTo - from)) > kOnLine * length)
		return std::nullopt;
	const double first = DotAcross(otherFrom - from, along) / (length * length);
	const double second = DotAcross(otherTo - from, along) / (length * length);
	const double start = std::clamp(std::min(first, second), 0.0, 1.0);
	const double end = std::clamp(std::max(first, second), 0.0, 1.0);
	if ((end - start) * length < kLeastOpening)
		return std::nullopt;
	return std::pair{from + (along * start), from + (along * end)};
}


// A line from above, and which side of it is out: past `offset` along `out`.
struct Side
{
	glm::dvec3 out{0.0};
	double offset{0.0};
};


// The part of a convex polygon on one side of the line, which may be none of it.
std::vector<glm::dvec3> Clip(std::span<const glm::dvec3> corners, const Side &side, bool outside)
{
	std::vector<glm::dvec3> kept;
	const auto past = [&](const glm::dvec3 &point)
	{ return (DotAcross(point, side.out) - side.offset) * (outside ? 1.0 : -1.0); };
	for (std::size_t corner = 0; corner < corners.size(); ++corner)
	{
		const glm::dvec3 &from = corners[corner];
		const glm::dvec3 &to = corners[(corner + 1) % corners.size()];
		const double start = past(from);
		const double end = past(to);
		if (start >= 0.0)
			kept.push_back(from);
		if ((start > 0.0 && end < 0.0) || (start < 0.0 && end > 0.0))
			kept.push_back(from + ((to - from) * (start / (start - end))));
	}
	return kept;
}


// The corners from above, none twice, counter-clockwise: Andrew's monotone chain.
std::vector<glm::dvec2> Outline(std::vector<glm::dvec2> points)
{
	std::ranges::sort(
	    points, [](const glm::dvec2 &left, const glm::dvec2 &right)
	    { return std::pair{left.x, left.y} < std::pair{right.x, right.y}; });
	std::vector<glm::dvec2> outline;
	const auto wrap = [&outline](auto first, auto last)
	{
		const std::size_t start = outline.size();
		for (; first != last; ++first)
		{
			while (outline.size() >= start + 2)
			{
				const glm::dvec2 in = outline.back() - outline[outline.size() - 2];
				const glm::dvec2 on = *first - outline.back();
				if ((in.x * on.y) - (in.y * on.x) > 0.0)
					break;
				outline.pop_back();
			}
			outline.push_back(*first);
		}
		outline.pop_back();
	};
	wrap(points.begin(), points.end());
	wrap(points.rbegin(), points.rend());
	return outline;
}


// The way pulled tight through the edges, each its right end and its left: Mononen's funnel, which
// narrows from its last turn until an edge is wholly to one side of it, and turns at that side.
void PullTight(
    const glm::dvec3 &start, const glm::dvec3 &end,
    std::vector<std::pair<glm::dvec3, glm::dvec3>> &edges, std::vector<glm::dvec3> &corners)
{
	edges.emplace_back(end, end);
	glm::dvec3 apex = start;
	glm::dvec3 right = start;
	glm::dvec3 left = start;
	std::size_t rightAt = 0;
	std::size_t leftAt = 0;
	const auto turnAt = [&](const glm::dvec3 &corner)
	{
		if (corners.empty() || corners.back() != corner)
			corners.push_back(corner);
		apex = right = left = corner;
	};
	for (std::size_t edge = 0; edge < edges.size(); ++edge)
	{
		const auto &[nextRight, nextLeft] = edges[edge];
		if (Cross(right - apex, nextRight - apex) >= 0.0)
		{
			if (apex == right || Cross(left - apex, nextRight - apex) < 0.0)
			{
				right = nextRight;
				rightAt = edge;
			}
			else
			{
				edge = rightAt = leftAt;
				turnAt(left);
				continue;
			}
		}
		if (Cross(left - apex, nextLeft - apex) <= 0.0)
		{
			if (apex == left || Cross(right - apex, nextLeft - apex) > 0.0)
			{
				left = nextLeft;
				leftAt = edge;
			}
			else
			{
				edge = leftAt = rightAt;
				turnAt(right);
			}
		}
	}
	turnAt(end);
}


[[noreturn]] void Refuse(std::string_view path, std::string_view problem)
{
	throw Serialise::FormatError{std::format("Navigation: '{}' {}", path, problem)};
}


void CheckTile(std::string_view path, const NavigationPiece &piece, const NavigationTile &tile)
{
	if (std::max(std::abs(std::int64_t{tile.row}), std::abs(std::int64_t{tile.column})) > kFarthestTile)
		Refuse(path, std::format("has a tile at row {}, column {}", tile.row, tile.column));
	const std::size_t vertices = tile.vertices.size() / kNumbers;
	const std::size_t points = tile.points.size() / kNumbers;
	if (tile.vertices.size() % kNumbers != 0 || tile.points.size() % kNumbers != 0 ||
	    tile.triangles.size() % kPoints != 0)
		Refuse(path, "has a tile with part of a point or of a triangle");
	if (tile.surfaces.size() != tile.sides.size() || tile.triangleCounts.size() != tile.sides.size())
		Refuse(path, "has a tile whose lists are not a polygon's each");
	std::size_t corners = 0;
	std::size_t triangles = 0;
	for (std::size_t polygon = 0; polygon < tile.sides.size(); ++polygon)
	{
		if (tile.sides[polygon] < kFewestSides)
			Refuse(path, std::format("has a polygon of {} sides", tile.sides[polygon]));
		if (tile.surfaces[polygon] > piece.surfaces.size())
			Refuse(path, "has a polygon of a surface it does not name");
		if (tile.triangleCounts[polygon] == 0)
			Refuse(path, "has a polygon with no ground under it");
		corners += tile.sides[polygon];
		triangles += tile.triangleCounts[polygon];
	}
	if (corners != tile.corners.size() || triangles * kPoints != tile.triangles.size())
		Refuse(path, "has a tile whose polygons are not as many as their corners or triangles");
	if (std::ranges::any_of(tile.corners, [&](std::uint16_t corner) { return corner >= vertices; }) ||
	    std::ranges::any_of(tile.triangles, [&](std::uint16_t point) { return point >= points; }))
		Refuse(path, "has a corner past its points");
	for (std::size_t number = 0; number < tile.vertices.size(); ++number)
		if (number % kNumbers != 1 && tile.vertices[number] > piece.tileCells)
			Refuse(path, "has a corner outside its tile");
}


void CheckPiece(std::string_view path, const NavigationPiece &piece)
{
	for (const double size : {piece.cell, piece.heightCell})
		if (!(size >= kGroundUnit && size <= double{kLargestWalker}))
			Refuse(path, std::format("has cells of {} m", size));
	if (piece.tileCells == 0)
		Refuse(path, "has tiles of no cells");
	for (const NavigationTile &tile : piece.tiles)
		CheckTile(path, piece, tile);
}
} // namespace


std::vector<std::byte> WriteNavigationPiece(const NavigationPiece &piece, std::string_view path)
{
	RegisterTypes();
	CheckPiece(path, piece);
	return Serialise::BinaryArchive::Write(piece, {kNavigationFileVersion});
}


NavigationPiece ReadNavigationPiece(std::span<const std::byte> bytes, std::string_view path)
{
	RegisterTypes();
	NavigationPiece piece;
	try
	{
		piece = Serialise::BinaryArchive::Read<NavigationPiece>(bytes, {kNavigationFileVersion});
	}
	catch (const std::runtime_error &error)
	{
		Refuse(path, std::format("does not read: {}", error.what()));
	}
	CheckPiece(path, piece);
	return piece;
}


void CheckWalker(std::string_view name, const WalkerDefinition &walker)
{
	const auto refuse = [&](std::string_view what, float value)
	{
		throw std::invalid_argument{
		    std::format("Navigation: walker '{}' has a {} of {}", name, what, value)};
	};
	if (!(walker.height > 0.0f && walker.height <= kLargestWalker))
		refuse("height", walker.height);
	if (!(walker.radius >= 2.0f * static_cast<float>(kGroundUnit) && walker.radius <= kLargestWalker))
		refuse("radius", walker.radius);
	if (!(walker.step >= 0.0f && walker.step <= walker.height))
		refuse("step", walker.step);
	if (!(walker.slope >= 0.0f && walker.slope <= kSteepestSlope))
		refuse("slope", walker.slope);
	for (const auto &[surface, cost] : walker.costs)
		if (!(cost >= kLeastCost && cost <= kMostCost))
			refuse(std::format("cost for {}", surface), cost);
}


void CheckNavigation(std::string_view name, const NavigationDefinition &navigation)
{
	const auto refuse = [&](std::string_view problem)
	{ throw std::invalid_argument{std::format("Navigation: '{}' {}", name, problem)}; };
	if (navigation.walkers.empty())
		refuse("names no walker");
	if (navigation.terrain.empty() && navigation.solids.empty())
		refuse("has nothing to walk on");
	for (const NavigationLink &link : navigation.links)
		if (!Math::IsFinite(link.from) || !Math::IsFinite(link.to) ||
		    !(link.cost >= 0.0f && link.cost <= kMostCost))
			refuse(std::format("has a link '{}' of no place or cost", link.kind));
}


std::optional<Blocker> BoxBlocker(
    const glm::vec3 &least, const glm::vec3 &greatest, const Sim::Transform &at)
{
	Blocker blocker{
	    {}, std::numeric_limits<double>::infinity(), -std::numeric_limits<double>::infinity()};
	std::vector<glm::dvec2> corners;
	for (const float x : {least.x, greatest.x})
		for (const float y : {least.y, greatest.y})
			for (const float z : {least.z, greatest.z})
			{
				const glm::dvec3 corner = at.position + (at.orientation * glm::dvec3{x, y, z});
				if (!Math::IsFinite(corner))
					return std::nullopt;
				corners.emplace_back(corner.x, corner.z);
				blocker.low = std::min(blocker.low, corner.y);
				blocker.high = std::max(blocker.high, corner.y);
			}
	blocker.outline = Outline(std::move(corners));
	if (blocker.outline.size() < kFewestSides)
		return std::nullopt;
	return blocker;
}


NavigationPart::NavigationPart(
    std::string_view name, const WalkerDefinition &walker, const NavigationPiece &piece)
    : m_cell{piece.cell}, m_heightCell{piece.heightCell}, m_tileCells{piece.tileCells}
{
	CheckWalker(name, walker);
	CheckPiece(name, piece);
	m_costs.push_back(1.0);
	for (const std::string &surface : piece.surfaces)
	{
		const auto cost = walker.costs.find(surface);
		m_costs.push_back(cost == walker.costs.end() ? 1.0 : double{cost->second});
	}
	for (const NavigationTile &tile : piece.tiles)
		AddTile(tile, name);

	for (const auto &[place, tile] : m_tiles)
	{
		const auto [row, column] = place;
		const auto at = [&](std::int32_t index)
		{ return static_cast<double>(std::int64_t{index} * m_tileCells) * m_cell; };
		for (PolygonId polygon = tile.first; polygon < tile.first + tile.count; ++polygon)
		{
			const std::span<const glm::dvec3> corners = CornersOf(polygon);
			for (std::size_t side = 0; side < corners.size(); ++side)
			{
				const Border border{polygon, corners[side], corners[(side + 1) % corners.size()]};
				for (const std::int32_t past : {0, 1})
				{
					const auto near = static_cast<std::size_t>(1 - past);
					if (border.from.x == at(column + past) && border.to.x == border.from.x)
						m_borders[{true, column + past, row}][near].push_back(border);
					if (border.from.z == at(row + past) && border.to.z == border.from.z)
						m_borders[{false, row + past, column}][near].push_back(border);
				}
			}
		}
	}

	// The lines with tiles of this part on both sides are joined here, and the rest as parts meet.
	Borders inner;
	for (auto line = m_borders.begin(); line != m_borders.end();)
	{
		const auto &[along, past, across] = line->first;
		const auto here = [&](std::int32_t at)
		{ return m_tiles.contains(along ? TilePlace{across, at} : TilePlace{at, across}); };
		if (here(past - 1) && here(past))
			inner.insert(m_borders.extract(line++));
		else
			++line;
	}
	Join(
	    inner, StepOver(walker, m_heightCell),
	    [this](PolygonId polygon, double x, double z) { return HeightAt(polygon, x, z); }, m_portals);

	const auto each = [this](const auto &use)
	{
		for (std::uint32_t index = 0; index < m_portals.size(); ++index)
		{
			use(m_portals[index].from, index);
			use(m_portals[index].to, index);
		}
	};
	m_firstPortal.assign(m_polygons.size() + 1, 0);
	each([this](PolygonId polygon, std::uint32_t /*index*/) { ++m_firstPortal[polygon + 1]; });
	for (std::size_t polygon = 0; polygon < m_polygons.size(); ++polygon)
		m_firstPortal[polygon + 1] += m_firstPortal[polygon];
	std::vector<std::uint32_t> next = m_firstPortal;
	m_portalsOf.resize(m_firstPortal.back());
	each([&](PolygonId polygon, std::uint32_t index) { m_portalsOf[next[polygon]++] = index; });
}


void NavigationPart::AddTile(const NavigationTile &tile, std::string_view name)
{
	const auto first = static_cast<PolygonId>(m_polygons.size());
	const double base = tile.base * m_heightCell;

	// By whole numbers over the whole mesh, so that two tiles have their shared edge at the same place
	// to the bit.
	const std::int64_t cornerX = std::int64_t{tile.column} * m_tileCells;
	const std::int64_t cornerZ = std::int64_t{tile.row} * m_tileCells;
	const auto vertex = [&](std::uint16_t index)
	{
		const std::size_t at = std::size_t{index} * kNumbers;
		return glm::dvec3{
		    static_cast<double>(cornerX + tile.vertices[at]) * m_cell,
		    base + (tile.vertices[at + 1] * m_heightCell),
		    static_cast<double>(cornerZ + tile.vertices[at + 2]) * m_cell};
	};
	const glm::dvec3 corner{
	    static_cast<double>(cornerX) * m_cell, base, static_cast<double>(cornerZ) * m_cell};

	// Each edge by its two vertices, and the polygon that had it first.
	std::map<std::pair<std::uint16_t, std::uint16_t>, PolygonId> edges;
	std::size_t firstCorner = 0;
	std::size_t firstTriangle = 0;
	for (std::size_t index = 0; index < tile.sides.size(); ++index)
	{
		const std::size_t sides = tile.sides[index];
		std::vector<std::uint16_t> around{
		    tile.corners.begin() + static_cast<std::ptrdiff_t>(firstCorner),
		    tile.corners.begin() + static_cast<std::ptrdiff_t>(firstCorner + sides)};
		std::vector<glm::dvec3> corners;
		corners.reserve(around.size());
		for (const std::uint16_t at : around)
			corners.push_back(vertex(at));
		if (TwiceArea(corners) < 0.0)
		{
			std::ranges::reverse(corners);
			std::ranges::reverse(around);
		}
		firstCorner += sides;
		const std::size_t triangles = tile.triangleCounts[index];
		const auto id = static_cast<PolygonId>(m_polygons.size());
		Polygon polygon;
		polygon.firstCorner = static_cast<std::uint32_t>(m_corners.size());
		polygon.cornerCount = static_cast<std::uint8_t>(sides);
		polygon.surface = tile.surfaces[index];
		polygon.firstTriangle = static_cast<std::uint32_t>(m_triangles.size());
		polygon.triangleCount = static_cast<std::uint32_t>(triangles);
		for (std::size_t point = 0; point < triangles * kPoints; ++point)
		{
			const std::size_t at = tile.triangles[(firstTriangle * kPoints) + point] * kNumbers;
			m_triangles.push_back(
			    corner +
			    (glm::dvec3{tile.points[at], tile.points[at + 1], tile.points[at + 2]} * kGroundUnit));
		}
		firstTriangle += triangles;
		polygon.least = polygon.greatest = corners.front();
		for (const glm::dvec3 &point : corners)
		{
			polygon.least = glm::min(polygon.least, point);
			polygon.greatest = glm::max(polygon.greatest, point);
		}
		for (std::size_t point = polygon.firstTriangle; point < m_triangles.size(); ++point)
		{
			polygon.least.y = std::min(polygon.least.y, m_triangles[point].y);
			polygon.greatest.y = std::max(polygon.greatest.y, m_triangles[point].y);
		}
		m_corners.insert(m_corners.end(), corners.begin(), corners.end());
		m_polygons.push_back(polygon);

		for (std::size_t side = 0; side < sides; ++side)
		{
			const std::uint16_t from = around[side];
			const std::uint16_t to = around[(side + 1) % sides];
			const auto [other, alone] = edges.emplace(std::minmax(from, to), id);
			if (!alone && other->second != id)
				m_portals.push_back({id, other->second, corners[side], corners[(side + 1) % sides]});
		}
	}
	const Tile added{first, static_cast<std::uint32_t>(m_polygons.size()) - first};
	if (!m_tiles.emplace(std::pair{tile.row, tile.column}, added).second)
		throw std::invalid_argument{std::format(
		    "Navigation: '{}' has the tile at row {}, column {} twice", name, tile.row, tile.column)};
}


template <typename Height>
void NavigationPart::Join(
    const Borders &borders, double step, const Height &heightAt, std::vector<Portal> &portals)
{
	for (const auto &[line, sides] : borders)
		for (const Border &border : sides[0])
			for (const Border &other : sides[1])
				if (const auto shared = Shared(border.from, border.to, other.from, other.to))
				{
					const glm::dvec3 middle = (shared->first + shared->second) * 0.5;
					const double rise = heightAt(border.polygon, middle.x, middle.z) -
					                    heightAt(other.polygon, middle.x, middle.z);
					if (std::abs(rise) <= step)
						portals.push_back(
						    {border.polygon, other.polygon, shared->first, shared->second});
				}
}


std::span<const glm::dvec3> NavigationPart::CornersOf(PolygonId polygon) const
{
	const Polygon &found = m_polygons[polygon];
	return std::span{m_corners}.subspan(found.firstCorner, found.cornerCount);
}


double NavigationPart::HeightAt(PolygonId polygon, double x, double z) const
{
	const Polygon &found = m_polygons[polygon];
	const glm::dvec3 point{x, 0.0, z};
	double nearest = std::numeric_limits<double>::infinity();
	double height = found.least.y;
	for (std::size_t index = 0; index < found.triangleCount; ++index)
	{
		const std::size_t first = found.firstTriangle + (index * kPoints);
		std::array<glm::dvec3, kPoints> triangle{
		    m_triangles[first], m_triangles[first + 1], m_triangles[first + 2]};
		double area = TwiceArea(triangle);
		if (area < 0.0)
		{
			std::swap(triangle[1], triangle[2]);
			area = -area;
		}
		if (area <= kLeastPiece)
			continue;
		const glm::dvec3 on = ClosestIn(triangle, point);
		const double off = DotAcross(on - point, on - point);
		if (off >= nearest)
			continue;
		nearest = off;
		const double second = Cross(triangle[2] - on, triangle[0] - on) / area;
		const double third = Cross(triangle[0] - on, triangle[1] - on) / area;
		height = (triangle[0].y * (1.0 - second - third)) + (triangle[1].y * second) +
		         (triangle[2].y * third);
		if (off == 0.0)
			break;
	}
	return height;
}


namespace
{
NavigationParts PartsOf(
    std::string_view name, const WalkerDefinition &walker, std::span<const NavigationPiece> pieces)
{
	NavigationParts parts;
	for (const NavigationPiece &piece : pieces)
		parts.push_back(std::make_shared<const NavigationPart>(name, walker, piece));
	return parts;
}
} // namespace


NavigationMesh::NavigationMesh(
    std::string_view name, const WalkerDefinition &walker, std::span<const NavigationPiece> pieces,
    std::span<const NavigationLink> links)
    : NavigationMesh{name, walker, PartsOf(name, walker, pieces), {}}
{
	m_defined.assign(links.begin(), links.end());
	AddLinks(name, true);
}


NavigationMesh::NavigationMesh(
    std::string_view name, const WalkerDefinition &walker, NavigationParts parts,
    std::span<const NavigationLink> links, std::span<const Beyond> beyond)
    : m_walker{walker}, m_defined{links.begin(), links.end()}
{
	CheckWalker(name, walker);
	NavigationPart::Borders borders;
	for (std::shared_ptr<const NavigationPart> &pPart : parts)
	{
		const NavigationPart &part = *pPart;
		const NavigationPart &first = m_parts.empty() ? part : *m_parts.front().pPart;
		if (part.m_cell != first.m_cell || part.m_heightCell != first.m_heightCell ||
		    part.m_tileCells != first.m_tileCells)
			throw std::invalid_argument{
			    std::format("Navigation: '{}' is of pieces with cells of two sizes", name)};
		const auto from = static_cast<PolygonId>(m_polygons);
		for (const auto &[place, tile] : part.m_tiles)
			if (!m_tiles.emplace(place, NavigationPart::Tile{from + tile.first, tile.count}).second)
				throw std::invalid_argument{std::format(
				    "Navigation: '{}' has the tile at row {}, column {} twice", name, place.first,
				    place.second)};
		for (const auto &[line, sides] : part.m_borders)
			for (std::size_t side = 0; side < sides.size(); ++side)
				for (NavigationPart::Border border : sides[side])
				{
					border.polygon += from;
					borders[line][side].push_back(border);
				}
		m_leastCost = std::min(m_leastCost, std::ranges::min(part.m_costs));
		m_side = part.m_tileCells * part.m_cell;
		m_polygons += part.m_polygons.size();
		const auto portals = static_cast<std::uint32_t>(part.m_portals.size());
		m_parts.push_back({std::move(pPart), from, m_partPortals});
		m_partPortals += portals;
	}
	if (m_parts.empty())
		return;
	if (!m_tiles.empty())
	{
		m_rows = {m_tiles.begin()->first.first, m_tiles.rbegin()->first.first};
		m_columns = {m_tiles.begin()->first.second, m_tiles.begin()->first.second};
		for (const auto &[place, tile] : m_tiles)
			m_columns = {
			    std::min(m_columns.first, place.second), std::max(m_columns.second, place.second)};
	}
	NavigationPart::Join(
	    borders, StepOver(walker, m_parts.front().pPart->m_heightCell),
	    [this](PolygonId polygon, double x, double z) { return HeightAt(polygon, x, z); }, m_joins);
	for (const auto &[line, sides] : borders)
	{
		// The tile on the other side from what there is of the line.
		const auto &[along, past, across] = line;
		const std::int32_t other = past - (sides[0].empty() ? 1 : 0);
		const auto [row, column] = along ? std::pair{across, other} : std::pair{other, across};
		const glm::dvec2 middle{(column + 0.5) * m_side, (row + 0.5) * m_side};
		if (m_tiles.contains({row, column}) ||
		    std::ranges::none_of(
		        beyond,
		        [&](const Beyond &one) { return glm::clamp(middle, one.first, one.second) == middle; }))
			continue;
		for (const NavigationPart::Border &border : sides[sides[0].empty() ? 1 : 0])
			m_beyond[border.polygon].emplace_back(border.from, border.to);
	}
	for (std::uint32_t join = 0; join < m_joins.size(); ++join)
	{
		m_joinsOf[m_joins[join].from].push_back(join);
		m_joinsOf[m_joins[join].to].push_back(join);
	}
	AddLinks(name, false);
}


void NavigationMesh::AddLinks(std::string_view name, bool whole)
{
	for (std::size_t index = 0; index < m_defined.size(); ++index)
	{
		const NavigationLink &link = m_defined[index];
		if (!(link.cost >= 0.0f && link.cost <= kMostCost))
			throw std::invalid_argument{
			    std::format("Navigation: '{}' has a link that costs {}", name, link.cost)};
		const std::optional<NavigationPlace> from = Nearest(link.from, kLinkReach);
		const std::optional<NavigationPlace> to = Nearest(link.to, kLinkReach);
		if (!from || !to)
		{
			if (whole)
				Core::Log(
				    Core::Severity::Warning, kNavigation,
				    "'{}' has a {} whose {} end is off the ground", name, link.kind,
				    from ? "to" : "from");
			continue;
		}
		const auto join = static_cast<std::uint32_t>(m_joins.size());
		m_joins.push_back(
		    {from->polygon, to->polygon, from->point, to->point,
		     static_cast<std::uint32_t>(m_links.size())});
		m_links.push_back({static_cast<std::uint32_t>(index), double{link.cost}, link.both});
		m_joinsOf[from->polygon].push_back(join);
		if (link.both)
			m_joinsOf[to->polygon].push_back(join);
	}
}


const NavigationMesh::Held &NavigationMesh::PartOf(PolygonId polygon) const
{
	return *std::prev(std::ranges::upper_bound(m_parts, polygon, {}, &Held::first));
}


std::span<const glm::dvec3> NavigationMesh::CornersOf(PolygonId polygon) const
{
	const Held &held = PartOf(polygon);
	return held.pPart->CornersOf(polygon - held.first);
}


std::span<const glm::dvec3> NavigationMesh::CornersOf(
    PolygonId polygon, const NavigationCuts &cuts) const
{
	return polygon < m_polygons
	           ? CornersOf(polygon)
	           : std::span<const glm::dvec3>{cuts.m_pieces[polygon - m_polygons].corners};
}


double NavigationMesh::CostOf(PolygonId polygon) const
{
	const Held &held = PartOf(polygon);
	return held.pPart->m_costs[held.pPart->m_polygons[polygon - held.first].surface];
}


NavigationMesh::Portal NavigationMesh::PortalAt(std::uint32_t portal) const
{
	if (portal >= m_partPortals)
		return m_joins[portal - m_partPortals];
	const Held &held = *std::prev(std::ranges::upper_bound(m_parts, portal, {}, &Held::firstPortal));
	Portal found = held.pPart->m_portals[portal - held.firstPortal];
	found.from += held.first;
	found.to += held.first;
	return found;
}


template <typename Use> void NavigationMesh::EachPortal(PolygonId polygon, const Use &use) const
{
	const Held &held = PartOf(polygon);
	const NavigationPart &part = *held.pPart;
	const PolygonId own = polygon - held.first;
	for (std::uint32_t at = part.m_firstPortal[own]; at < part.m_firstPortal[own + 1]; ++at)
		use(held.firstPortal + part.m_portalsOf[at]);
	if (const auto joins = m_joinsOf.find(polygon); joins != m_joinsOf.end())
		for (const std::uint32_t join : joins->second)
			use(m_partPortals + join);
}


PolygonId NavigationMesh::Whole(PolygonId polygon, const NavigationCuts &cuts) const
{
	return polygon < m_polygons ? polygon : cuts.m_pieces[polygon - m_polygons].of;
}


void NavigationMesh::Within(
    const glm::dvec3 &least, const glm::dvec3 &greatest, std::vector<PolygonId> &found) const
{
	found.clear();
	if (m_tiles.empty())
		return;

	// Held to the tiles there are before it is a whole number, since a place may be as far off as a
	// double goes.
	const auto tileAt = [this](double at, const std::pair<std::int32_t, std::int32_t> &range)
	{
		return static_cast<std::int32_t>(
		    std::clamp(std::floor(at / m_side), double(range.first) - 1.0, double(range.second) + 1.0));
	};
	for (std::int32_t row = tileAt(least.z, m_rows); row <= tileAt(greatest.z, m_rows); ++row)
		for (std::int32_t column = tileAt(least.x, m_columns); column <= tileAt(greatest.x, m_columns);
		     ++column)
		{
			const auto tile = m_tiles.find({row, column});
			if (tile == m_tiles.end())
				continue;
			if (tile->second.count == 0)
				continue;
			const Held &held = PartOf(tile->second.first);
			for (PolygonId id = tile->second.first; id < tile->second.first + tile->second.count; ++id)
			{
				const NavigationPart::Polygon &polygon = held.pPart->m_polygons[id - held.first];
				if (polygon.least.x <= greatest.x && polygon.greatest.x >= least.x &&
				    polygon.least.y <= greatest.y && polygon.greatest.y >= least.y &&
				    polygon.least.z <= greatest.z && polygon.greatest.z >= least.z)
					found.push_back(id);
			}
		}
}


double NavigationMesh::HeightAt(PolygonId polygon, double x, double z) const
{
	const Held &held = PartOf(polygon);
	return held.pPart->HeightAt(polygon - held.first, x, z);
}


std::optional<NavigationPlace> NavigationMesh::Nearest(
    const glm::dvec3 &at, double reach, const NavigationCuts &cuts) const
{
	if (!Math::IsFinite(at) || !(reach >= 0.0) || !std::isfinite(reach))
		return std::nullopt;
	const double step = m_walker.step;
	std::vector<PolygonId> near;
	Within(
	    at - glm::dvec3{reach, reach + step, reach}, at + glm::dvec3{reach, reach + step, reach}, near);

	// The nearest, then the one least above or below, then the first.
	std::tuple<double, double> least{reach * reach, std::numeric_limits<double>::infinity()};
	std::optional<NavigationPlace> found;
	const auto consider = [&](PolygonId id, PolygonId whole)
	{
		glm::dvec3 point = ClosestIn(CornersOf(id, cuts), at);
		point.y = HeightAt(whole, point.x, point.z);
		const double rise = std::abs(point.y - at.y);
		const double climb = std::max(0.0, rise - step);
		const std::tuple<double, double> off{DotAcross(point - at, point - at) + (climb * climb), rise};
		if (off < least)
		{
			least = off;
			found = NavigationPlace{id, point};
		}
	};
	for (const PolygonId polygon : near)
		if (const auto cut = cuts.m_cut.find(polygon); cut != cuts.m_cut.end())
			for (const PolygonId piece : cut->second)
				consider(piece, polygon);
		else
			consider(polygon, polygon);
	return found;
}


std::optional<NavigationPlace> NavigationMesh::Nearest(const glm::dvec3 &at, double reach) const
{
	return Nearest(at, reach, NavigationCuts{});
}


Way NavigationMesh::FindWay(const NavigationPlace &from, const NavigationPlace &to) const
{
	return FindWay(from, to, NavigationCuts{});
}


Way NavigationMesh::FindWay(
    const NavigationPlace &from, const NavigationPlace &to, const NavigationCuts &cuts) const
{
	const std::size_t polygons = m_polygons + cuts.m_pieces.size();
	for (const NavigationPlace *pPlace : {&from, &to})
		if (const NavigationPlace &place = *pPlace;
		    (place.polygon >= polygons && (pPlace == &from || place.polygon != kNoPolygon)) ||
		    !Math::IsFinite(place.point) || cuts.m_cut.contains(place.polygon))
			throw std::invalid_argument{std::format(
			    "Navigation: a way by polygon {}, which is not one of {}", place.polygon, polygons)};

	// What is known of an edge: the least cost to it, where it is crossed, and the edge before it.
	struct Known
	{
		double cost{0.0};
		glm::dvec3 at{0.0};
		PolygonId into{0};
		std::uint32_t before{0};
		std::uint32_t search{0};
		bool closed{false};
	};
	constexpr std::uint32_t kStart = ~0U;

	// Kept by each thread from one search to the next, as clearing it would cost more than most
	// searches do: what an earlier search left is told by its number, so no answer hangs on it.
	thread_local std::vector<Known> known;
	thread_local std::uint32_t search = 0;
	const std::uint32_t own = PortalCount();
	const std::size_t portals = own + cuts.m_portals.size();
	if (known.size() < portals)
		known.resize(portals);
	if (++search == 0)
	{
		std::ranges::fill(known, Known{});
		search = 1;
	}

	const auto portalAt = [&](std::uint32_t index)
	{ return index < own ? PortalAt(index) : cuts.m_portals[index - own]; };
	const glm::dvec3 goal = to.point;
	using Open = std::pair<double, std::uint32_t>;
	std::priority_queue<Open, std::vector<Open>, std::greater<>> open;

	double least = std::numeric_limits<double>::infinity();
	std::uint32_t last = kStart;
	glm::dvec3 end = goal;

	// The nearest place to the goal of all that was reached, for a goal that is not.
	double nearest = std::numeric_limits<double>::infinity();
	std::uint32_t nearestBy = kStart;
	glm::dvec3 nearestAt = from.point;

	const auto visit = [&](PolygonId polygon, const glm::dvec3 &at, double cost, std::uint32_t before)
	{
		const PolygonId whole = Whole(polygon, cuts);
		const double metre = CostOf(whole);
		if (polygon == to.polygon)
		{
			const double all = cost + (glm::distance(at, goal) * metre);
			if (all < least)
			{
				least = all;
				last = before;
			}
		}

		// What is not here is taken to be open ground, gone straight over from the edge.
		if (const auto edges = m_beyond.find(polygon);
		    to.polygon == kNoPolygon && edges != m_beyond.end())
			for (const auto &[one, other] : edges->second)
			{
				const glm::dvec3 leaves = Crossing(at, goal, one, other);
				const double all = cost + (glm::distance(at, leaves) * metre) +
				                   (glm::distance(leaves, goal) * m_leastCost);
				if (all < least)
				{
					least = all;
					last = before;
					end = leaves;
				}
			}
		glm::dvec3 closest = ClosestIn(CornersOf(polygon, cuts), goal);
		closest.y = at.y;
		const double off = glm::distance(closest, goal);
		if (off < nearest)
		{
			nearest = off;
			nearestBy = before;
			nearestAt = closest;
		}
		const auto leave = [&](std::uint32_t index)
		{
			const Portal portal = portalAt(index);
			const bool forward = portal.from == polygon;
			const PolygonId into = forward ? portal.to : portal.from;
			Known &edge = known[index];
			const bool fresh = edge.search != search;
			if (!fresh && edge.closed)
				return;
			glm::dvec3 crossed{0.0};
			double through = cost;
			if (portal.link != kNoLink)
			{
				crossed = forward ? portal.left : portal.right;
				through += (glm::distance(at, forward ? portal.right : portal.left) * metre) +
				           m_links[portal.link].cost;
			}
			else
			{
				crossed = Crossing(at, goal, portal.right, portal.left);
				through += glm::distance(at, crossed) * metre;
			}
			if (!fresh && through >= edge.cost)
				return;
			edge = {through, crossed, into, before, search, false};
			open.emplace(through + (glm::distance(crossed, goal) * m_leastCost), index);
		};
		if (polygon < m_polygons)
			EachPortal(
			    polygon,
			    [&](std::uint32_t index)
			    {
				    if (!cuts.Empty())
					    if (const Portal portal = PortalAt(index);
					        cuts.m_cut.contains(portal.from == polygon ? portal.to : portal.from))
						    return;
				    leave(index);
			    });
		if (const auto added = cuts.m_portalsOf.find(polygon); added != cuts.m_portalsOf.end())
			for (const std::uint32_t index : added->second)
				leave(own + index);
	};

	visit(from.polygon, from.point, 0.0, kStart);
	for (std::size_t edges = 0; !open.empty() && edges < kMostEdges;)
	{
		const auto [estimate, index] = open.top();
		if (estimate >= least)
			break;
		open.pop();

		// An edge is opened again each time a cheaper way to it is found; what that left is stale.
		if (known[index].closed)
			continue;
		known[index].closed = true;
		++edges;
		const Known edge = known[index];
		visit(edge.into, edge.at, edge.cost, index);
	}

	Way way;
	const bool found = std::isfinite(least);
	way.whole = found && to.polygon != kNoPolygon;
	if (!found)
		end = nearestAt;
	std::vector<std::uint32_t> crossed;
	for (std::uint32_t at = found ? last : nearestBy; at != kStart; at = known[at].before)
		crossed.push_back(at);
	way.cost = way.whole ? least
	           : crossed.empty()
	               ? glm::distance(from.point, end)
	               : known[crossed.front()].cost + glm::distance(known[crossed.front()].at, end);
	std::ranges::reverse(crossed);

	glm::dvec3 start = from.point;
	std::vector<std::pair<glm::dvec3, glm::dvec3>> edges;
	for (const std::uint32_t index : crossed)
	{
		const Portal portal = portalAt(index);
		const bool forward = known[index].into == portal.to;
		const glm::dvec3 &right = forward ? portal.right : portal.left;
		const glm::dvec3 &left = forward ? portal.left : portal.right;
		if (portal.link == kNoLink)
		{
			edges.emplace_back(right, left);
			continue;
		}
		PullTight(start, right, edges, way.corners);
		if (!way.link)
			way.link = Way::Link{m_links[portal.link].index, way.corners.size() - 1, !forward};
		way.corners.push_back(left);
		start = left;
		edges.clear();
	}
	PullTight(start, end, edges, way.corners);
	return way;
}


void NavigationMesh::Lines(
    const NavigationCuts &cuts,
    const std::function<void(const glm::dvec3 &, const glm::dvec3 &, Line)> &draw) const
{
	const auto onGround =
	    [&](PolygonId polygon, const glm::dvec3 &from, const glm::dvec3 &to, Line line)
	{
		const PolygonId whole = Whole(polygon, cuts);
		const double steps =
		    std::max(1.0, std::ceil(std::sqrt(DotAcross(to - from, to - from)) / kLineStep));
		const auto at = [&](double step)
		{
			glm::dvec3 point = from + ((to - from) * (step / steps));
			point.y = HeightAt(whole, point.x, point.z);
			return point;
		};
		for (double step = 0.0; step < steps; ++step)
			draw(at(step), at(step + 1.0), line);
	};
	const auto drawn = [&](PolygonId polygon, std::span<const Portal> around)
	{
		const std::span<const glm::dvec3> corners = CornersOf(polygon, cuts);
		for (std::size_t side = 0; side < corners.size(); ++side)
		{
			const glm::dvec3 &from = corners[side];
			const glm::dvec3 along = corners[(side + 1) % corners.size()] - from;
			const double length = DotAcross(along, along);

			// The stretches of it that lead on, and so what is left of it, an edge of the ground.
			std::vector<std::pair<double, double>> open;
			for (const Portal &portal : around)
				if (const auto shared = portal.link == kNoLink
				                            ? Shared(from, from + along, portal.right, portal.left)
				                            : std::nullopt)
					open.emplace_back(
					    DotAcross(shared->first - from, along) / length,
					    DotAcross(shared->second - from, along) / length);
			std::ranges::sort(open);
			open.emplace_back(1.0, 1.0);
			double reached = 0.0;
			for (const auto &[start, end] : open)
			{
				if ((start - reached) * std::sqrt(length) > kLeastOpening)
					onGround(polygon, from + (along * reached), from + (along * start), Line::Edge);
				reached = std::max(reached, end);
			}
		}
		for (const Portal &portal : around)
			if (portal.from == polygon)
			{
				if (portal.link == kNoLink)
					onGround(polygon, portal.right, portal.left, Line::Join);
				else
					draw(portal.right, portal.left, Line::Link);
			}
	};
	std::vector<Portal> around;
	for (std::size_t index = 0; index < m_polygons + cuts.m_pieces.size(); ++index)
	{
		const auto polygon = static_cast<PolygonId>(index);
		if (cuts.m_cut.contains(polygon))
			continue;
		around.clear();
		if (polygon < m_polygons)
			EachPortal(
			    polygon,
			    [&](std::uint32_t at)
			    {
				    const Portal portal = PortalAt(at);
				    if (!cuts.m_cut.contains(portal.from == polygon ? portal.to : portal.from))
					    around.push_back(portal);
			    });
		if (const auto added = cuts.m_portalsOf.find(polygon); added != cuts.m_portalsOf.end())
			for (const std::uint32_t portal : added->second)
				around.push_back(cuts.m_portals[portal]);
		drawn(polygon, around);
	}
}


NavigationCuts::NavigationCuts(const NavigationMesh &mesh, std::span<const Blocker> blockers)
{
	const double radius = mesh.m_walker.radius;

	// Each blocker by its sides, moved out by the walker's radius, and the polygons it stands on.
	std::vector<std::vector<Side>> outlines;
	std::map<PolygonId, std::vector<std::size_t>> stoodOn;
	std::vector<PolygonId> near;
	for (const Blocker &blocker : blockers)
	{
		std::vector<Side> &sides = outlines.emplace_back();
		const std::size_t count = blocker.outline.size();
		const bool finite = std::isfinite(blocker.low) && std::isfinite(blocker.high) &&
		                    std::ranges::all_of(
		                        blocker.outline, [](const glm::dvec2 &at)
		                        { return std::isfinite(at.x) && std::isfinite(at.y); });
		if (count < kFewestSides || !finite)
			continue;
		glm::dvec3 least{std::numeric_limits<double>::infinity()};
		glm::dvec3 greatest = -least;
		glm::dvec3 middle{0.0};
		for (std::size_t corner = 0; corner < count; ++corner)
		{
			const glm::dvec3 from{blocker.outline[corner].x, 0.0, blocker.outline[corner].y};
			const glm::dvec2 &next = blocker.outline[(corner + 1) % count];
			const glm::dvec3 along = glm::dvec3{next.x, 0.0, next.y} - from;
			least = glm::min(least, from);
			greatest = glm::max(greatest, from);
			middle += from / static_cast<double>(count);
			const double length = std::sqrt(DotAcross(along, along));
			if (length <= 0.0)
				continue;
			const glm::dvec3 out{along.z / length, 0.0, -along.x / length};
			sides.push_back({out, DotAcross(out, from) + radius});
		}
		least.y = blocker.low - double{mesh.m_walker.height};
		greatest.y = blocker.high;
		mesh.Within(
		    least - glm::dvec3{radius, 0.0, radius}, greatest + glm::dvec3{radius, 0.0, radius}, near);
		for (const PolygonId polygon : near)
		{
			// By the ground where it stands, since a polygon on a hill is at many heights.
			const glm::dvec3 at = ClosestIn(mesh.CornersOf(polygon), middle);
			const double ground = mesh.HeightAt(polygon, at.x, at.z);
			if (blocker.high > ground + kUnderFoot &&
			    blocker.low < ground + double{mesh.m_walker.height})
				stoodOn[polygon].push_back(outlines.size() - 1);
		}
	}

	for (const auto &[polygon, over] : stoodOn)
	{
		const std::span<const glm::dvec3> corners = mesh.CornersOf(polygon);
		std::vector<std::vector<glm::dvec3>> left{{corners.begin(), corners.end()}};
		bool cut = false;
		for (const std::size_t blocker : over)
		{
			std::vector<std::vector<glm::dvec3>> next;
			for (std::vector<glm::dvec3> &piece : left)
			{
				std::vector<std::vector<glm::dvec3>> round;
				std::vector<glm::dvec3> rest = piece;
				for (const Side &side : outlines[blocker])
				{
					std::vector<glm::dvec3> outside = Clip(rest, side, true);
					if (TwiceArea(outside) > 2.0 * kLeastPiece)
						round.push_back(std::move(outside));
					rest = Clip(rest, side, false);
				}
				if (TwiceArea(rest) <= 2.0 * kLeastPiece)
				{
					next.push_back(std::move(piece));
					continue;
				}
				cut = true;
				std::ranges::move(round, std::back_inserter(next));
			}
			left = std::move(next);
		}
		if (!cut)
			continue;
		std::vector<PolygonId> &pieces = m_cut[polygon];
		for (std::vector<glm::dvec3> &piece : left)
		{
			pieces.push_back(static_cast<PolygonId>(mesh.m_polygons + m_pieces.size()));
			m_pieces.push_back({polygon, std::move(piece)});
		}
	}

	const auto join = [&](const NavigationPart::Portal &portal, bool both)
	{
		const auto index = static_cast<std::uint32_t>(m_portals.size());
		m_portals.push_back(portal);
		m_portalsOf[portal.from].push_back(index);
		if (both)
			m_portalsOf[portal.to].push_back(index);
	};

	// Each edge of a polygon or a piece that lies along the stretch.
	const auto along = [&](PolygonId id, const glm::dvec3 &from, const glm::dvec3 &to, const auto &use)
	{
		const std::span<const glm::dvec3> corners = mesh.CornersOf(id, *this);
		for (std::size_t side = 0; side < corners.size(); ++side)
			if (const auto shared =
			        Shared(from, to, corners[side], corners[(side + 1) % corners.size()]))
				use(*shared);
	};

	std::set<std::uint32_t> portals;
	for (const auto &[polygon, pieces] : m_cut)
	{
		for (std::size_t one = 0; one < pieces.size(); ++one)
			for (std::size_t other = one + 1; other < pieces.size(); ++other)
			{
				const std::span<const glm::dvec3> corners = mesh.CornersOf(pieces[one], *this);
				for (std::size_t side = 0; side < corners.size(); ++side)
					along(
					    pieces[other], corners[side], corners[(side + 1) % corners.size()],
					    [&](const std::pair<glm::dvec3, glm::dvec3> &shared)
					    { join({pieces[one], pieces[other], shared.first, shared.second}, true); });
			}
		mesh.EachPortal(polygon, [&](std::uint32_t portal) { portals.insert(portal); });
	}

	// A one-way link is in its first polygon's list alone, so one that ends on a cut is found among the
	// links, which are the mesh's last.
	for (auto index = mesh.PortalCount() - static_cast<std::uint32_t>(mesh.m_links.size());
	     index < mesh.PortalCount(); ++index)
		if (m_cut.contains(mesh.PortalAt(index).to))
			portals.insert(index);

	const auto partsOf = [&](PolygonId polygon)
	{
		const auto cut = m_cut.find(polygon);
		return cut == m_cut.end() ? std::vector{polygon} : cut->second;
	};
	for (const std::uint32_t index : portals)
	{
		const NavigationPart::Portal portal = mesh.PortalAt(index);
		if (portal.link != NavigationPart::kNoLink)
		{
			// Its ends are places, each on a piece or shut.
			const auto holding = [&](PolygonId polygon,
			                         const glm::dvec3 &end) -> std::optional<PolygonId>
			{
				for (const PolygonId part : partsOf(polygon))
				{
					const glm::dvec3 off = ClosestIn(mesh.CornersOf(part, *this), end) - end;
					if (DotAcross(off, off) <= kOnLine * kOnLine)
						return part;
				}
				return std::nullopt;
			};
			const std::optional<PolygonId> from = holding(portal.from, portal.right);
			const std::optional<PolygonId> to = holding(portal.to, portal.left);
			if (from && to)
				join(
				    {*from, *to, portal.right, portal.left, portal.link},
				    mesh.m_links[portal.link].both);
			continue;
		}
		for (const PolygonId from : partsOf(portal.from))
			along(
			    from, portal.right, portal.left,
			    [&](const std::pair<glm::dvec3, glm::dvec3> &stretch)
			    {
				    for (const PolygonId to : partsOf(portal.to))
					    along(
					        to, stretch.first, stretch.second,
					        [&](const std::pair<glm::dvec3, glm::dvec3> &shared)
					        { join({from, to, shared.first, shared.second}, true); });
			    });
	}
}


NavigationMeshes LoadNavigation(
    const Vfs::FileSystem &files, Sim::DefinitionRegistry &definitions, PiecedMeshes *pPieced)
{
	RegisterTypes();
	definitions.Load<WalkerDefinition>(kWalkersDirectory, Serialise::FormatVersion{kWalkersVersion});
	definitions.Load<NavigationDefinition>(
	    kNavigationDefinitions, Serialise::FormatVersion{kNavigationVersion});
	NavigationMeshes meshes;
	for (const std::string &place : definitions.Names<NavigationDefinition>())
	{
		const NavigationDefinition &navigation = *definitions.Find<NavigationDefinition>(place);
		CheckNavigation(place, navigation);
		for (const std::string &walker : navigation.walkers)
		{
			const auto *pWalker = definitions.Find<WalkerDefinition>(walker);
			if (pWalker == nullptr)
				throw std::runtime_error{std::format(
				    "Navigation: '{}' is for walker '{}', which no {}/{}.yaml defines", place, walker,
				    kWalkersDirectory, walker)};
			const std::string name = std::format("{}/{}", place, walker);
			const std::string directory = std::format("{}/{}", kNavigationDirectory, name);
			if (pPieced != nullptr && !navigation.terrain.empty())
			{
				const auto file = [directory, clusters = std::format(
				                                  "{}/{}/", kTerrainCollision, navigation.terrain)](
				                      const std::string &piece)
				{
					if (!piece.starts_with(clusters))
						return std::string{};
					const std::filesystem::path cluster{piece.substr(clusters.size())};
					return std::format(
					    "{}/{}{}", directory, cluster.stem().string(), kNavigationExtension);
				};
				const auto read = [&files, name, file, walker = *pWalker](
				                      const std::string &piece) -> std::shared_ptr<const NavigationPart>
				{
					const std::string path = file(piece);
					if (path.empty())
						return nullptr;
					const std::optional<std::vector<std::byte>> bytes = files.Read(path);
					if (!bytes)
						throw std::runtime_error{
						    std::format("Navigation: no {}: content not baked", path)};
					return std::make_shared<const NavigationPart>(
					    name, walker, ReadNavigationPiece(*bytes, path));
				};
				if (files.Enumerate(directory).empty())
					throw std::runtime_error{
					    std::format("Navigation: nothing under {}: content not baked", directory)};
				pPieced->emplace(name, PiecedMesh{*pWalker, navigation.links, file, read});
				continue;
			}
			std::vector<NavigationPiece> pieces;
			for (const std::string &path : files.Enumerate(directory))
				if (path.ends_with(kNavigationExtension))
				{
					const std::optional<std::vector<std::byte>> bytes = files.Read(path);
					if (!bytes)
						throw std::runtime_error{
						    std::format("Navigation: '{}' went as it was read", path)};
					pieces.push_back(ReadNavigationPiece(*bytes, path));
				}
			if (pieces.empty())
				throw std::runtime_error{
				    std::format("Navigation: nothing under {}: content not baked", directory)};
			meshes.emplace(
			    name, std::make_shared<const NavigationMesh>(name, *pWalker, pieces, navigation.links));
		}
	}
	return meshes;
}
} // namespace Jettison::Ai
