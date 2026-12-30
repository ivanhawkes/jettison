#include "NavigationBake.h"

#include <Recast.h>
#include <RecastAlloc.h>

#include <glm/common.hpp>
#include <glm/geometric.hpp>
#include <glm/trigonometric.hpp>

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdlib>
#include <format>
#include <limits>
#include <map>
#include <memory>
#include <optional>
#include <stdexcept>
#include <utility>

#include <jettison/ai/Types.h>
#include <jettison/core/Bytes.h>
#include <jettison/core/Hash.h>
#include <jettison/geometry/Terrain.h>
#include <jettison/physics/CollisionFile.h>
#include <jettison/serialise/Archive.h>
#include <jettison/sim/DefinitionRegistry.h>
#include <jettison/vfs/FileSystem.h>

namespace Jettison::Bake
{
namespace
{
// A walker's radius takes this many cells, as Recast's author advises for rooms: fewer lose a doorway,
// and more cost the square of them.
constexpr double kCellsInRadius = 2.0;

// How many of the cells its heights are in a step takes, and the least and the most of one, in metres.
constexpr double kCellsInStep = 4.0;
constexpr double kLeastHeightCell = 0.02;
constexpr double kMostHeightCell = 0.1;

// Ground cut off from the rest and no larger than this is left out, in square metres: a table's top.
// Regions up to the second are joined to their neighbours.
constexpr double kLeastIsland = 1.0;
constexpr double kMergedRegion = 4.0;

// How far an edge may be from the cells' own, in cells: Recast's own default, over which a wall set
// askew comes straight.
constexpr float kEdgeError = 1.3f;

// Every how many metres the ground's height is looked at, and how far it may be from the triangles
// kept.
constexpr float kHeightSample = 2.0f;
constexpr float kHeightError = 0.25f;

// The cells past a tile's edge that are looked at beyond the walker's radius: Recast's own advice.
constexpr int kBorderCells = 3;

constexpr int kMostSides = 6;

// What Recast has for ground that is walked on, of no surface named: the surfaces come after.
constexpr unsigned char kGround = 1;
constexpr std::size_t kMostSurfaces = 62;


struct Freer
{
	void operator()(rcHeightfield *pField) const
	{
		rcFreeHeightField(pField);
	}
	void operator()(rcCompactHeightfield *pField) const
	{
		rcFreeCompactHeightfield(pField);
	}
	void operator()(rcContourSet *pContours) const
	{
		rcFreeContourSet(pContours);
	}
	void operator()(rcPolyMesh *pMesh) const
	{
		rcFreePolyMesh(pMesh);
	}
	void operator()(rcPolyMeshDetail *pMesh) const
	{
		rcFreePolyMeshDetail(pMesh);
	}
};

template <typename T> using Owned = std::unique_ptr<T, Freer>;


// Cleared, since Recast reads some it has not written (source/external/CMakeLists.txt).
void ClearWhatRecastTakes()
{
	static const bool set = []
	{
		rcAllocSetCustom(
		    [](std::size_t size, rcAllocHint /*hint*/) { return std::calloc(1, size); }, std::free);
		return true;
	}();
	(void)set;
}


// Recast's errors, the last of which is thrown by the tile's name. What it warns of, a triangle it left
// out here and there, is for its makers.
class Context final : public rcContext
{
  public:
	explicit Context(std::string name) : m_name{std::move(name)}
	{
	}

	void Require(bool done) const
	{
		if (!done)
			throw std::runtime_error{std::format("{}: Recast failed: {}", m_name, m_error)};
	}

  private:
	void doLog(const rcLogCategory category, const char *pMessage, const int length) override
	{
		if (category == RC_LOG_ERROR)
			m_error.assign(pMessage, static_cast<std::size_t>(length));
	}

	std::string m_name;
	std::string m_error{"it is out of memory"};
};


// What a bake is made by, in Recast's cells.
struct Measures
{
	double cell{0.0};
	double heightCell{0.0};
	int cells{0};
	int height{0};
	int climb{0};
	int radius{0};
	int border{0};
	double steepest{0.0};
};


// What a whole number of cells is at least, a hair under one being it.
int CellsOver(double size, double cell)
{
	constexpr double kHair = 1.0e-6;
	return static_cast<int>(std::ceil((size / cell) - kHair));
}


Measures MeasuresOf(const Ai::WalkerDefinition &walker, double side)
{
	Measures measures;
	measures.cells = std::max(1, CellsOver(side, double{walker.radius} / kCellsInRadius));
	measures.cell = side / measures.cells;
	measures.heightCell =
	    std::clamp(double{walker.step} / kCellsInStep, kLeastHeightCell, kMostHeightCell);
	measures.height = CellsOver(walker.height, measures.heightCell);
	const double slope = glm::radians(double{walker.slope});

	// As high as its step, and no less than a slope it walks up rises from one cell to the next.
	measures.climb = std::max(
	    CellsOver(double{walker.step} - (measures.heightCell / 2.0), measures.heightCell),
	    CellsOver(measures.cell * std::tan(slope), measures.heightCell));
	measures.radius = CellsOver(walker.radius, measures.cell);
	measures.border = measures.radius + kBorderCells;
	measures.steepest = std::cos(slope);
	return measures;
}


// The part of a polygon a tile's file has: its corners, and the ground under it.
void AddPolygon(
    const rcPolyMesh &mesh, const rcPolyMeshDetail &detail, int index, const Measures &measures,
    std::map<std::array<std::uint16_t, 3>, std::uint16_t> &points, Ai::NavigationTile &tile)
{
	const unsigned short *pPolygon = mesh.polys + (static_cast<std::ptrdiff_t>(index) * 2 * mesh.nvp);
	std::vector<std::uint16_t> corners;
	for (int side = 0; side < mesh.nvp && pPolygon[side] != RC_MESH_NULL_IDX; ++side)
		corners.push_back(pPolygon[side]);
	std::int64_t area = 0;
	for (std::size_t corner = 1; corner + 1 < corners.size(); ++corner)
	{
		const auto from = [&](std::size_t to, std::size_t axis)
		{
			return std::int64_t{mesh.verts[(std::size_t{corners[to]} * 3) + axis]} -
			       std::int64_t{mesh.verts[(std::size_t{corners[0]} * 3) + axis]};
		};
		area += (from(corner, 0) * from(corner + 1, 2)) - (from(corner, 2) * from(corner + 1, 0));
	}
	if (area == 0)
		return;
	tile.sides.push_back(static_cast<std::uint8_t>(corners.size()));
	tile.surfaces.push_back(static_cast<std::uint8_t>(mesh.areas[index] - kGround));
	tile.corners.insert(tile.corners.end(), corners.begin(), corners.end());

	const auto add = [&](double x, double y, double z)
	{
		std::array<std::uint16_t, 3> point{};
		std::size_t axis = 0;
		for (const double number : {x, y, z})
			point[axis++] = static_cast<std::uint16_t>(std::clamp(
			    std::round(number / Ai::kGroundUnit), 0.0,
			    double{std::numeric_limits<std::uint16_t>::max()}));
		const auto [found, fresh] =
		    points.emplace(point, static_cast<std::uint16_t>(tile.points.size() / 3));
		if (fresh)
			tile.points.insert(tile.points.end(), point.begin(), point.end());
		tile.triangles.push_back(found->second);
	};
	const unsigned int *pPart = detail.meshes + (static_cast<std::ptrdiff_t>(index) * 4);
	const unsigned int triangles = pPart[3];
	for (unsigned int triangle = 0; triangle < triangles; ++triangle)
		for (std::size_t corner = 0; corner < 3; ++corner)
		{
			const std::size_t vertex =
			    std::size_t{pPart[0]} + detail.tris[((std::size_t{pPart[2]} + triangle) * 4) + corner];

			// Recast puts these a cell over the ground.
			add(double{detail.verts[vertex * 3]},
			    double{detail.verts[(vertex * 3) + 1]} - measures.heightCell,
			    double{detail.verts[(vertex * 3) + 2]});
		}

	// One Recast made no triangles for is its own corners'.
	if (triangles == 0)
		for (std::size_t corner = 1; corner + 1 < corners.size(); ++corner)
			for (const std::size_t at : {std::size_t{0}, corner, corner + 1})
			{
				const std::size_t vertex = std::size_t{corners[at]} * 3;
				add(mesh.verts[vertex] * measures.cell, mesh.verts[vertex + 1] * measures.heightCell,
				    mesh.verts[vertex + 2] * measures.cell);
			}
	tile.triangleCounts.push_back(
	    static_cast<std::uint16_t>(triangles == 0 ? corners.size() - 2 : triangles));
}


// Has the triangle's height, in cells, at the middle of each column of cells it is over: of a triangle
// from its tile's corner and base.
template <typename Visit>
void OverCells(
    const GroundTriangle &triangle, const Measures &measures, const rcCompactHeightfield &open,
    const Visit &visit)
{
	const auto &[a, b, c] = triangle.corners;
	const double whole = ((b.x - a.x) * (c.z - a.z)) - ((b.z - a.z) * (c.x - a.x));
	if (whole == 0.0)
		return;
	const auto cellAt = [&](double at)
	{
		return static_cast<int>(std::clamp(
		    std::floor(at / measures.cell) + measures.border, 0.0,
		    static_cast<double>(open.width - 1)));
	};
	const int lastRow = cellAt(std::max({a.z, b.z, c.z}));
	const int lastColumn = cellAt(std::max({a.x, b.x, c.x}));
	for (int row = cellAt(std::min({a.z, b.z, c.z})); row <= lastRow; ++row)
		for (int column = cellAt(std::min({a.x, b.x, c.x})); column <= lastColumn; ++column)
		{
			const double x = (column - measures.border + 0.5) * measures.cell;
			const double z = (row - measures.border + 0.5) * measures.cell;
			const double toC = (((b.x - a.x) * (z - a.z)) - ((b.z - a.z) * (x - a.x))) / whole;
			const double toB = (((x - a.x) * (c.z - a.z)) - ((z - a.z) * (c.x - a.x))) / whole;
			if (toB < 0.0 || toC < 0.0 || toB + toC > 1.0)
				continue;
			visit(
			    static_cast<std::size_t>(column + (row * open.width)),
			    (a.y + (toB * (b.y - a.y)) + (toC * (c.y - a.y))) / measures.heightCell);
		}
}


// Leaves nowhere to walk inside a solid, which Recast sees as hollow: each is convex, so what is in it
// is between the lowest and the highest of it.
void ShutSolids(
    std::span<const GroundTriangle> ground, const Measures &measures, rcCompactHeightfield &open)
{
	std::map<std::pair<std::uint32_t, std::size_t>, std::pair<double, double>> insides;
	for (const GroundTriangle &triangle : ground)
		if (triangle.solid != 0)
			OverCells(
			    triangle, measures, open,
			    [&](std::size_t column, double height)
			    {
				    const auto [found, fresh] =
				        insides.try_emplace({triangle.solid, column}, height, height);
				    found->second.first = std::min(found->second.first, height);
				    found->second.second = std::max(found->second.second, height);
			    });
	for (const auto &[at, inside] : insides)
	{
		const rcCompactCell &cell = open.cells[at.second];
		for (unsigned int span = cell.index; span < cell.index + cell.count; ++span)
			if (open.spans[span].y + 1 >= inside.first && open.spans[span].y + 1 <= inside.second)
				open.areas[span] = RC_NULL_AREA;
	}
}


// Gives each open cell the surface of the highest triangle it is on. Recast's own way, a surface a
// triangle as it is drawn into the cells, gives one within a step of another the greater of the two,
// whichever is on top.
void MarkSurfaces(
    std::span<const GroundTriangle> ground, const Measures &measures, rcCompactHeightfield &open)
{
	if (std::ranges::none_of(
	        ground, [](const GroundTriangle &triangle) { return triangle.surface != 0; }))
		return;
	std::vector<double> highest(
	    static_cast<std::size_t>(open.spanCount), -std::numeric_limits<double>::infinity());
	for (const GroundTriangle &triangle : ground)
		OverCells(
		    triangle, measures, open,
		    [&](std::size_t column, double height)
		    {
			    const rcCompactCell &cell = open.cells[column];
			    for (unsigned int span = cell.index; span < cell.index + cell.count; ++span)
				    if (open.areas[span] != RC_NULL_AREA && height > highest[span] &&
				        std::abs(height - open.spans[span].y) <= measures.climb)
				    {
					    highest[span] = height;
					    open.areas[span] = static_cast<unsigned char>(kGround + triangle.surface);
				    }
		    });
}


// The tile, its corner there, of those triangles; one of no polygons where there is nowhere to walk.
Ai::NavigationTile BakeTile(
    std::string_view name, const Measures &measures, std::span<const GroundTriangle> ground,
    std::span<const std::uint32_t> near, std::int32_t row, std::int32_t column)
{
	Ai::NavigationTile tile;
	tile.row = row;
	tile.column = column;
	if (near.empty())
		return tile;
	Context context{std::format("{}, tile r{}-c{}", name, row, column)};
	const glm::dvec3 corner{
	    static_cast<double>(std::int64_t{column} * measures.cells) * measures.cell, 0.0,
	    static_cast<double>(std::int64_t{row} * measures.cells) * measures.cell};

	double lowest = std::numeric_limits<double>::infinity();
	double highest = -lowest;
	for (const std::uint32_t index : near)
		for (const glm::dvec3 &point : ground[index].corners)
		{
			lowest = std::min(lowest, point.y);
			highest = std::max(highest, point.y);
		}
	tile.base = static_cast<std::int32_t>(std::floor(lowest / measures.heightCell));
	const double base = tile.base * measures.heightCell;
	const double tall = highest - base + measures.heightCell;
	const double most = std::min(
	    double{std::numeric_limits<std::uint16_t>::max()} * Ai::kGroundUnit,
	    double{RC_SPAN_MAX_HEIGHT} * measures.heightCell);
	if (tall > most)
		throw std::runtime_error{std::format(
		    "{}, tile r{}-c{}: it is {:.0f} m from its lowest to its highest, and may be {:.0f}", name,
		    row, column, tall, most)};

	const auto cell = static_cast<float>(measures.cell);
	const auto heightCell = static_cast<float>(measures.heightCell);
	const auto edge = static_cast<float>(-measures.border * measures.cell);
	const int across = measures.cells + (2 * measures.border);
	const auto past = static_cast<float>((measures.cells + measures.border) * measures.cell);
	const std::array<float, 3> least{edge, 0.0f, edge};
	const std::array<float, 3> greatest{past, static_cast<float>(tall), past};

	Owned<rcHeightfield> pField{rcAllocHeightfield()};
	context.Require(
	    pField &&
	    rcCreateHeightfield(
	        &context, *pField, across, across, least.data(), greatest.data(), cell, heightCell));
	std::vector<GroundTriangle> locals;
	for (const std::uint32_t index : near)
	{
		const GroundTriangle &triangle = ground[index];
		const glm::dvec3 normal = glm::cross(
		    triangle.corners[1] - triangle.corners[0], triangle.corners[2] - triangle.corners[0]);
		const bool walkable = normal.y > measures.steepest * glm::length(normal);
		GroundTriangle &here = locals.emplace_back(triangle);
		std::array<std::array<float, 3>, 3> corners{};
		for (std::size_t at = 0; at < 3; ++at)
		{
			const glm::dvec3 local = triangle.corners[at] - corner - glm::dvec3{0.0, base, 0.0};
			here.corners[at] = local;
			corners[at] = {
			    static_cast<float>(local.x), static_cast<float>(local.y), static_cast<float>(local.z)};
		}
		context.Require(rcRasterizeTriangle(
		    &context, corners[0].data(), corners[1].data(), corners[2].data(),
		    walkable ? kGround : RC_NULL_AREA, *pField, measures.climb));
	}
	rcFilterLowHangingWalkableObstacles(&context, measures.climb, *pField);
	rcFilterLedgeSpans(&context, measures.height, measures.climb, *pField);
	rcFilterWalkableLowHeightSpans(&context, measures.height, *pField);

	Owned<rcCompactHeightfield> pOpen{rcAllocCompactHeightfield()};
	context.Require(
	    pOpen && rcBuildCompactHeightfield(&context, measures.height, measures.climb, *pField, *pOpen));
	pField.reset();
	ShutSolids(locals, measures, *pOpen);
	MarkSurfaces(locals, measures, *pOpen);
	const auto cellsOf = [&](double area)
	{ return static_cast<int>(area / (measures.cell * measures.cell)); };
	context.Require(rcErodeWalkableArea(&context, measures.radius, *pOpen));
	context.Require(rcBuildDistanceField(&context, *pOpen));
	context.Require(rcBuildRegions(
	    &context, *pOpen, measures.border, cellsOf(kLeastIsland), cellsOf(kMergedRegion)));
	const Owned<rcContourSet> pContours{rcAllocContourSet()};
	context.Require(pContours && rcBuildContours(&context, *pOpen, kEdgeError, 0, *pContours));
	const Owned<rcPolyMesh> pMesh{rcAllocPolyMesh()};
	context.Require(pMesh && rcBuildPolyMesh(&context, *pContours, kMostSides, *pMesh));
	if (pMesh->npolys == 0)
		return tile;
	const Owned<rcPolyMeshDetail> pDetail{rcAllocPolyMeshDetail()};
	context.Require(
	    pDetail &&
	    rcBuildPolyMeshDetail(&context, *pMesh, *pOpen, kHeightSample, kHeightError, *pDetail));
	tile.vertices.assign(pMesh->verts, pMesh->verts + (static_cast<std::ptrdiff_t>(pMesh->nverts) * 3));
	std::map<std::array<std::uint16_t, 3>, std::uint16_t> points;
	for (int polygon = 0; polygon < pMesh->npolys; ++polygon)
		AddPolygon(*pMesh, *pDetail, polygon, measures, points, tile);
	return tile;
}


// What a terrain's cluster is baked with, read as its file is: all of it at once would be gigabytes.
struct Cluster
{
	std::string collision;
	glm::dvec3 place{0.0};
	std::uint64_t hash{0};
};


std::uint64_t HashOf(std::uint64_t hash, std::string_view text)
{
	return Core::HashCombine(hash, Core::Fnv1a64(text));
}
} // namespace


std::vector<std::string> SurfacesOf(const Ai::WalkerDefinition &walker)
{
	std::vector<std::string> surfaces;
	surfaces.reserve(walker.costs.size());
	for (const auto &[surface, cost] : walker.costs)
		surfaces.push_back(surface);
	return surfaces;
}


void AddSolid(
    std::string_view name, const Physics::ShapeDefinition &shape, const glm::dvec3 &place,
    std::span<const std::string> surfaces, std::vector<GroundTriangle> &ground)
{
	const auto last = std::find_if(
	    ground.rbegin(), ground.rend(),
	    [](const GroundTriangle &triangle) { return triangle.solid != 0; });
	const std::uint32_t solids = last == ground.rend() ? 0 : last->solid;
	for (const Physics::SurfaceTriangle &triangle : Physics::SurfaceTriangles(name, shape))
	{
		GroundTriangle &added = ground.emplace_back();
		for (std::size_t corner = 0; corner < triangle.corners.size(); ++corner)
			added.corners[corner] = place + glm::dvec3{triangle.corners[corner]};
		const auto found = std::ranges::find(surfaces, triangle.surface);
		if (found != surfaces.end())
			added.surface = static_cast<std::uint8_t>(found - surfaces.begin() + 1);
		if (triangle.solid != 0)
			added.solid = solids + triangle.solid;
	}
}


TileRange TilesOver(std::span<const GroundTriangle> ground)
{
	TileRange tiles{0, 0, 0, 0, kTileSide};
	if (ground.empty())
		return tiles;
	glm::dvec3 least = ground.front().corners.front();
	glm::dvec3 greatest = least;
	for (const GroundTriangle &triangle : ground)
		for (const glm::dvec3 &corner : triangle.corners)
		{
			least = glm::min(least, corner);
			greatest = glm::max(greatest, corner);
		}
	const auto tileAt = [](double at) { return static_cast<std::int32_t>(std::floor(at / kTileSide)); };
	tiles.row = tileAt(least.z);
	tiles.column = tileAt(least.x);
	tiles.rows = tileAt(greatest.z) - tiles.row + 1;
	tiles.columns = tileAt(greatest.x) - tiles.column + 1;
	return tiles;
}


Ai::NavigationPiece BakePiece(
    std::string_view name, const Ai::WalkerDefinition &walker, std::span<const GroundTriangle> ground,
    const TileRange &tiles, const Loop &loop)
{
	ClearWhatRecastTakes();
	Ai::CheckWalker(name, walker);
	const Measures measures = MeasuresOf(walker, tiles.side);
	Ai::NavigationPiece piece;
	piece.cell = measures.cell;
	piece.heightCell = measures.heightCell;
	piece.tileCells = static_cast<std::uint16_t>(measures.cells);
	piece.surfaces = SurfacesOf(walker);
	if (measures.cells > std::numeric_limits<std::uint16_t>::max() ||
	    piece.surfaces.size() > kMostSurfaces)
		throw std::runtime_error{std::format(
		    "{}: a walker so small, or with more than {} surfaces, has no mesh", name, kMostSurfaces)};

	// Which triangles are near each tile, in their own order.
	const auto count = static_cast<std::size_t>(tiles.rows) * static_cast<std::size_t>(tiles.columns);
	std::vector<std::vector<std::uint32_t>> near(count);
	const double reach = measures.border * measures.cell;
	for (std::size_t index = 0; index < ground.size(); ++index)
	{
		const auto &corners = ground[index].corners;
		const glm::dvec3 least = glm::min(corners[0], glm::min(corners[1], corners[2])) - reach;
		const glm::dvec3 greatest = glm::max(corners[0], glm::max(corners[1], corners[2])) + reach;
		const auto place = [&](double at, std::int32_t first, std::int32_t past)
		{
			return static_cast<std::int32_t>(
			    std::clamp(std::floor(at / tiles.side) - first, -1.0, double(past)));
		};
		const std::int32_t firstRow = std::max(0, place(least.z, tiles.row, tiles.rows));
		const std::int32_t lastRow = std::min(tiles.rows - 1, place(greatest.z, tiles.row, tiles.rows));
		const std::int32_t firstColumn = std::max(0, place(least.x, tiles.column, tiles.columns));
		const std::int32_t lastColumn =
		    std::min(tiles.columns - 1, place(greatest.x, tiles.column, tiles.columns));
		for (std::int32_t row = firstRow; row <= lastRow; ++row)
			for (std::int32_t column = firstColumn; column <= lastColumn; ++column)
				near
				    [(static_cast<std::size_t>(row) * static_cast<std::size_t>(tiles.columns)) +
				     static_cast<std::size_t>(column)]
				        .push_back(static_cast<std::uint32_t>(index));
	}
	std::vector<Ai::NavigationTile> baked(count);
	loop(
	    count,
	    [&](std::size_t index)
	    {
		    const auto at = static_cast<std::int32_t>(index);
		    baked[index] = BakeTile(
		        name, measures, ground, near[index], tiles.row + (at / tiles.columns),
		        tiles.column + (at % tiles.columns));
	    });
	for (Ai::NavigationTile &tile : baked)
		if (!tile.sides.empty())
			piece.tiles.push_back(std::move(tile));
	return piece;
}


std::vector<NavigationFile> NavigationFiles(const std::filesystem::path &cooked)
{
	Ai::RegisterTypes();
	Geometry::RegisterTerrainTypes();
	const auto pFiles = std::make_shared<Vfs::FileSystem>();
	pFiles->AddMount({"cooked", cooked, false});
	Sim::DefinitionRegistry definitions{*pFiles};
	definitions.Load<Ai::WalkerDefinition>(
	    Ai::kWalkersDirectory, Serialise::FormatVersion{Ai::kWalkersVersion});
	definitions.Load<Ai::NavigationDefinition>(
	    Ai::kNavigationDefinitions, Serialise::FormatVersion{Ai::kNavigationVersion});
	const std::vector<std::string> places = definitions.Names<Ai::NavigationDefinition>();
	if (places.empty())
		return {};
	definitions.Load<Geometry::TerrainIndex>(
	    Geometry::kTerrainDirectory, Serialise::FormatVersion{Geometry::kTerrainIndexVersion});

	std::map<std::string, std::uint64_t> hashes;
	const auto hashOf = [&](const std::string &place, const std::string &path)
	{
		const auto [found, fresh] = hashes.emplace(path, 0);
		if (fresh)
		{
			const std::optional<std::vector<std::byte>> bytes = pFiles->Read(path);
			if (!bytes)
				throw std::runtime_error{
				    std::format("{}/{}.yaml: there is no {}", Ai::kNavigationDefinitions, place, path)};
			found->second = Core::Fnv1a64(*bytes);
		}
		return found->second;
	};

	std::vector<NavigationFile> files;
	for (const std::string &place : places)
	{
		const auto &navigation = *definitions.Find<Ai::NavigationDefinition>(place);
		Ai::CheckNavigation(place, navigation);
		std::uint64_t solid = Core::Fnv1a64("navigation");
		for (const Ai::NavigationSolid &one : navigation.solids)
		{
			solid = Core::HashCombine(
			    solid,
			    Core::Fnv1a64(Serialise::BinaryArchive::Write(one, Serialise::FormatVersion{1})));
			if (!one.collision.empty())
				solid = Core::HashCombine(solid, hashOf(place, one.collision));
		}
		const auto pSolids =
		    std::make_shared<const std::vector<Ai::NavigationSolid>>(navigation.solids);

		// Its clusters by row and column, and how many tiles of what side each has along one.
		auto pClusters = std::make_shared<std::map<std::pair<std::int32_t, std::int32_t>, Cluster>>();
		std::int32_t across = 0;
		double side = 0.0;
		if (!navigation.terrain.empty())
		{
			const auto *pIndex = definitions.Find<Geometry::TerrainIndex>(navigation.terrain);
			if (pIndex == nullptr)
				throw std::runtime_error{std::format(
				    "{}/{}.yaml: there is no terrain '{}'", Ai::kNavigationDefinitions, place,
				    navigation.terrain)};
			const double cluster = double{pIndex->spacing} * pIndex->squares * pIndex->tiles;
			across = std::max(1, static_cast<std::int32_t>(std::lround(cluster / kTileSide)));
			side = cluster / across;
			for (const Geometry::TerrainCluster &one : pIndex->clusters)
				pClusters->emplace(
				    std::pair{one.row, one.column},
				    Cluster{
				        one.collision, Geometry::PlaceOf(*pIndex, one), hashOf(place, one.collision)});
		}
		for (const std::string &walkerName : navigation.walkers)
		{
			const auto *pWalker = definitions.Find<Ai::WalkerDefinition>(walkerName);
			if (pWalker == nullptr)
				throw std::runtime_error{std::format(
				    "{}/{}.yaml: there is no walker '{}'", Ai::kNavigationDefinitions, place,
				    walkerName)};
			const Ai::WalkerDefinition walker = *pWalker;
			Ai::CheckWalker(walkerName, walker);
			std::uint64_t key = solid;
			for (const float size : {walker.height, walker.radius, walker.step, walker.slope})
				key = Core::HashCombine(key, std::bit_cast<std::uint32_t>(size));
			const std::vector<std::string> surfaces = SurfacesOf(walker);
			for (const std::string &surface : surfaces)
				key = HashOf(key, surface);
			const auto addSolids = [pFiles, pSolids, surfaces](std::vector<GroundTriangle> &ground)
			{
				for (const Ai::NavigationSolid &one : *pSolids)
				{
					if (one.collision.empty())
					{
						AddSolid("a navigation's solid", one.shape, {}, surfaces, ground);
						continue;
					}
					Physics::ShapeDefinition shape = Physics::ReadCollisionFile(*pFiles, one.collision);
					shape.offset = one.shape.offset;
					shape.turn = one.shape.turn;
					AddSolid(one.collision, shape, {}, surfaces, ground);
				}
			};
			const auto pathOf = [&](std::string_view piece)
			{
				return std::format(
				    "{}/{}/{}/{}{}", Ai::kNavigationDirectory, place, walkerName, piece,
				    Ai::kNavigationExtension);
			};
			if (pClusters->empty())
			{
				const std::string output = pathOf("all");
				files.push_back(
				    {output, key, [output, walker, addSolids](const Loop &loop)
				     {
					     std::vector<GroundTriangle> ground;
					     addSolids(ground);
					     return Ai::WriteNavigationPiece(
					         BakePiece(output, walker, ground, TilesOver(ground), loop), output);
				     }});
				continue;
			}
			for (const auto &[at, cluster] : *pClusters)
			{
				const auto [row, column] = at;

				// Its own, and what of its neighbours' is by its edges.
				std::uint64_t whole = Core::HashCombine(key, std::bit_cast<std::uint64_t>(side));
				for (std::int32_t beside = -1; beside <= 1; ++beside)
					for (std::int32_t along = -1; along <= 1; ++along)
					{
						const auto found = pClusters->find({row + beside, column + along});
						whole = Core::HashCombine(
						    whole, found == pClusters->end() ? 0 : found->second.hash);
					}
				const std::string output = pathOf(std::format("r{}-c{}", row, column));
				files.push_back(
				    {output, whole, [=](const Loop &loop)
				     {
					     const TileRange tiles{row * across, column * across, across, across, side};
					     const Measures measures = MeasuresOf(walker, side);
					     const double reach = measures.border * measures.cell;
					     const glm::dvec3 least =
					         glm::dvec3{tiles.column, 0.0, tiles.row} * side - reach;
					     const glm::dvec3 greatest =
					         glm::dvec3{tiles.column + across, 0.0, tiles.row + across} * side + reach;
					     std::vector<GroundTriangle> ground;
					     addSolids(ground);
					     for (std::int32_t beside = -1; beside <= 1; ++beside)
						     for (std::int32_t along = -1; along <= 1; ++along)
						     {
							     const auto found = pClusters->find({row + beside, column + along});
							     if (found == pClusters->end())
								     continue;
							     const auto before = static_cast<std::ptrdiff_t>(ground.size());
							     AddSolid(
							         found->second.collision,
							         Physics::ReadCollisionFile(*pFiles, found->second.collision),
							         found->second.place, surfaces, ground);
							     const auto far = std::remove_if(
							         ground.begin() + before, ground.end(),
							         [&](const GroundTriangle &triangle)
							         {
								         const auto &[a, b, c] = triangle.corners;
								         const glm::dvec3 low = glm::min(a, glm::min(b, c));
								         const glm::dvec3 high = glm::max(a, glm::max(b, c));
								         return low.x > greatest.x || high.x < least.x ||
								                low.z > greatest.z || high.z < least.z;
							         });
							     ground.erase(far, ground.end());
						     }
					     return Ai::WriteNavigationPiece(
					         BakePiece(output, walker, ground, tiles, loop), output);
				     }});
			}
		}
	}
	return files;
}
} // namespace Jettison::Bake
