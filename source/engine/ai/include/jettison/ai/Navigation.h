#pragma once

#include <glm/vec2.hpp>
#include <glm/vec3.hpp>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

#include <jettison/physics/Shape.h>
#include <jettison/sim/Snapshot.h>

namespace Jettison::Sim
{
class DefinitionRegistry;
}
namespace Jettison::Vfs
{
class FileSystem;
}

namespace Jettison::Ai
{
// Where a walker may go and the way there (docs/ai.md, "Navigation meshes"). The cook bakes a mesh from
// what is solid (source/tools/navigation), for one size of walker, and it is read here; it is content,
// so no save holds it. Everything is in the mesh's own axes, +Y up, in metres: the frame's for ground,
// a deck's for a deck.

// Who walks, a file each, defs/walkers/<name>.yaml.
struct WalkerDefinition
{
	float height{1.7f};
	float radius{0.2f};

	// The highest step it walks up or down, and the steepest slope, in degrees: no more than its
	// Physics::Character walks, or a way will lead it where it cannot go.
	float step{0.4f};
	float slope{50.0f};

	// What a metre of a surface costs it (Physics::SurfaceOf), against 1 for any not named. The mesh
	// keeps apart only what is named here, so a name added asks for a bake and a cost changed does not.
	std::map<std::string, float, std::less<>> costs;
};

inline constexpr std::string_view kWalkersDirectory = "defs/walkers";
inline constexpr std::uint32_t kWalkersVersion = 1;

// Something solid a mesh is baked of: a collision file, or a shape of the definition's own, either
// where the shape's offset and turn put it.
struct NavigationSolid
{
	std::string collision;
	Physics::ShapeDefinition shape;
};

// A way between two places that is no walk, a ladder's or a lift's: the walker goes to its near end,
// and the game takes it from there (WalkerAtLink).
struct NavigationLink
{
	glm::dvec3 from{0.0};
	glm::dvec3 to{0.0};

	// The game's own word.
	std::string kind;

	// In metres of walking.
	float cost{1.0f};
	bool both{true};
};

// A place to walk, a file each, defs/navigation/<name>.yaml: a terrain's ground, by its name, what else
// is solid, or both. It has a mesh a walker, named <name>/<walker>.
struct NavigationDefinition
{
	std::vector<std::string> walkers;
	std::string terrain;
	std::vector<NavigationSolid> solids;
	std::vector<NavigationLink> links;
};

inline constexpr std::string_view kNavigationDefinitions = "defs/navigation";
inline constexpr std::uint32_t kNavigationVersion = 1;

// A square of a mesh as its file has it, all in whole numbers: what is baked is read alike by every
// build. Its corner is at row and column times the piece's side.
struct NavigationTile
{
	std::int32_t row{0};
	std::int32_t column{0};

	// Its lowest, in the piece's heightCell.
	std::int32_t base{0};

	// Three each: X and Z in cells from its corner, Y in heightCells from its base.
	std::vector<std::uint16_t> vertices;

	// The polygons, convex: how many corners each has, its surface (0 for none named, else one past its
	// place in the piece's), and the vertices they are at, polygon after polygon.
	std::vector<std::uint8_t> sides;
	std::vector<std::uint8_t> surfaces;
	std::vector<std::uint16_t> corners;

	// The ground under them, finer: triangles a polygon, three points each, and the points, three
	// numbers each, in kGroundUnit from the tile's corner and base.
	std::vector<std::uint16_t> triangleCounts;
	std::vector<std::uint16_t> triangles;
	std::vector<std::uint16_t> points;
};

// A centimetre, so that a tile is at most 655 m a side and high.
inline constexpr double kGroundUnit = 0.01;

// A file of a mesh, navigation/<place>/<walker>/<piece>.navigation: a terrain's cluster, or the whole
// of a place without one. World content (Host::kWorldDirectories).
struct NavigationPiece
{
	double cell{0.1};
	double heightCell{0.1};
	std::uint16_t tileCells{0};
	std::vector<std::string> surfaces;
	std::vector<NavigationTile> tiles;
};

inline constexpr std::string_view kNavigationDirectory = "navigation";
inline constexpr std::string_view kNavigationExtension = ".navigation";
inline constexpr std::uint32_t kNavigationFileVersion = 1;

// Throw Serialise::FormatError, naming the path, for a piece that is not one: the reader holds every
// count and index in it to what it has.
std::vector<std::byte> WriteNavigationPiece(const NavigationPiece &piece, std::string_view path);
NavigationPiece ReadNavigationPiece(std::span<const std::byte> bytes, std::string_view path);

// Throw std::invalid_argument, naming the definition, for a size, a cost or a place that is not one.
void CheckWalker(std::string_view name, const WalkerDefinition &walker);
void CheckNavigation(std::string_view name, const NavigationDefinition &navigation);

// Something that shuts a part of a mesh for as long as it stands there: its outline from above, convex
// and counter-clockwise with X to the right and Z up the page, and its least and greatest height.
struct Blocker
{
	std::vector<glm::dvec2> outline;
	double low{0.0};
	double high{0.0};

	bool operator==(const Blocker &) const = default;
};

// A box's, by its least and greatest corner and where it is in the mesh's axes. None for one that is
// not finite.
std::optional<Blocker> BoxBlocker(
    const glm::vec3 &least, const glm::vec3 &greatest, const Sim::Transform &at);

using PolygonId = std::uint32_t;

// A place on a mesh.
struct NavigationPlace
{
	PolygonId polygon{0};
	glm::dvec3 point{0.0};
};

struct Way
{
	// From the first turn to the end, pulled tight: straight from each to the next, but over a link.
	std::vector<glm::dvec3> corners;

	// In metres of ground of no name.
	double cost{0.0};

	// Whether it ends where it was asked to. If not, it ends at the nearest place it found to that.
	bool whole{false};

	// The first link on it: its place in the definition, the corner that is its near end, and whether
	// it is taken from its to.
	struct Link
	{
		std::uint32_t link{0};
		std::size_t corner{0};
		bool back{false};
	};
	std::optional<Link> link;
};

class NavigationCuts;

// Never changes once made, so any number of threads may ask it.
class NavigationMesh
{
  public:
	// Throws std::invalid_argument, naming the mesh, for pieces that do not go together, a tile twice,
	// or a walker or a link that is none. A link with an end off the mesh is left out, and logged.
	NavigationMesh(
	    std::string_view name, const WalkerDefinition &walker, std::span<const NavigationPiece> pieces,
	    std::span<const NavigationLink> links = {});

	const WalkerDefinition &Walker() const
	{
		return m_walker;
	}

	std::size_t PolygonCount() const
	{
		return m_polygons.size();
	}

	// The definition's, by their places in it (Way::Link).
	const std::vector<NavigationLink> &Links() const
	{
		return m_defined;
	}

	// The nearest place a walker's middle may be to a point at its feet, within the reach: how far
	// across counts whole, and up or down only what is past a step. None for a point that is not
	// finite.
	std::optional<NavigationPlace> Nearest(
	    const glm::dvec3 &at, double reach, const NavigationCuts &cuts) const;
	std::optional<NavigationPlace> Nearest(const glm::dvec3 &at, double reach) const;

	// The way of least cost, as A* finds it over the edges between polygons, each crossed where the
	// straight line to the end is nearest: seldom the very shortest over open ground, and always the
	// same. It looks at kMostEdges edges at most. Both places are Nearest's, by the same cuts; throws
	// std::invalid_argument for others.
	Way FindWay(
	    const NavigationPlace &from, const NavigationPlace &to, const NavigationCuts &cuts) const;
	Way FindWay(const NavigationPlace &from, const NavigationPlace &to) const;

	static constexpr std::size_t kMostEdges = 4096;

	enum class Line : std::uint8_t
	{
		// Where the ground ends for a walker, or something shuts it.
		Edge,
		// Between two polygons.
		Join,
		Link
	};

	// Every edge once, on the ground, for whoever draws it.
	void Lines(
	    const NavigationCuts &cuts,
	    const std::function<void(const glm::dvec3 &, const glm::dvec3 &, Line)> &draw) const;

  private:
	friend class NavigationCuts;

	struct Polygon
	{
		std::uint32_t firstCorner{0};
		std::uint32_t firstTriangle{0};
		std::uint32_t triangleCount{0};
		std::uint8_t cornerCount{0};
		std::uint8_t surface{0};
		glm::dvec3 least{0.0};
		glm::dvec3 greatest{0.0};
	};

	// A way out of one polygon into another, along an edge they share: from its right end to its left
	// as one goes. A link's are its ends.
	struct Portal
	{
		PolygonId from{0};
		PolygonId to{0};
		glm::dvec3 right{0.0};
		glm::dvec3 left{0.0};
		std::uint32_t link{kNoLink};
	};
	static constexpr std::uint32_t kNoLink = ~0U;

	struct Tile
	{
		PolygonId first{0};
		std::uint32_t count{0};
	};

	// A link that is on the mesh, by its place among the definition's.
	struct Linked
	{
		std::uint32_t index{0};
		double cost{0.0};
		bool both{true};
	};

	void AddTile(std::string_view name, const NavigationPiece &piece, const NavigationTile &tile);
	void JoinTiles();
	void AddLinks(std::string_view name, std::span<const NavigationLink> links);
	void IndexPortals();

	std::span<const glm::dvec3> CornersOf(PolygonId polygon) const;
	std::span<const glm::dvec3> CornersOf(PolygonId polygon, const NavigationCuts &cuts) const;

	// The mesh's own polygon that one or a piece of one is.
	PolygonId Whole(PolygonId polygon, const NavigationCuts &cuts) const;

	// The polygons whose boxes meet this one, in order.
	void Within(
	    const glm::dvec3 &least, const glm::dvec3 &greatest, std::vector<PolygonId> &found) const;

	// The ground's height in a polygon, or at its nearest to there.
	double HeightAt(PolygonId polygon, double x, double z) const;

	WalkerDefinition m_walker;
	std::vector<std::string> m_surfaces;

	// By a polygon's surface, and the least of them.
	std::vector<double> m_costs;
	double m_leastCost{1.0};

	double m_cell{0.0};
	double m_heightCell{0.0};
	std::uint16_t m_tileCells{0};
	double m_side{0.0};

	std::vector<Polygon> m_polygons;
	std::vector<glm::dvec3> m_corners;
	std::vector<glm::dvec3> m_triangles;

	// By row and column, and the least and greatest of either.
	std::map<std::pair<std::int32_t, std::int32_t>, Tile> m_tiles;
	std::pair<std::int32_t, std::int32_t> m_rows{0, 0};
	std::pair<std::int32_t, std::int32_t> m_columns{0, 0};

	// Those of each polygon are m_portalsOf from its m_firstPortal to the next's.
	std::vector<Portal> m_portals;
	std::vector<Linked> m_links;
	std::vector<NavigationLink> m_defined;
	std::vector<std::uint32_t> m_firstPortal;
	std::vector<std::uint32_t> m_portalsOf;
};

// What is shut of a mesh now, by a door or a crate: each polygon something stands on, widened by the
// walker's radius, is cut into those left round it. It is made of the mesh and of what stands there
// alone, so it is no state, and is made afresh whenever that changes.
class NavigationCuts
{
  public:
	NavigationCuts() = default;

	NavigationCuts(const NavigationMesh &mesh, std::span<const Blocker> blockers);

	bool Empty() const
	{
		return m_pieces.empty();
	}

  private:
	friend class NavigationMesh;

	struct Piece
	{
		// The mesh's own polygon it is of.
		PolygonId of{0};
		std::vector<glm::dvec3> corners;
	};

	// A polygon of the mesh that is cut, by the pieces left of it, which may be none. A piece's own
	// identifier is its place in m_pieces past the mesh's count.
	std::map<PolygonId, std::vector<PolygonId>> m_cut;
	std::vector<Piece> m_pieces;
	std::vector<NavigationMesh::Portal> m_portals;
	std::unordered_map<PolygonId, std::vector<std::uint32_t>> m_portalsOf;
};

// The meshes there are, by <place>/<walker>.
using NavigationMeshes = std::map<std::string, std::shared_ptr<const NavigationMesh>, std::less<>>;

// Loads defs/walkers and defs/navigation, and the meshes baked of them. Throws std::runtime_error
// naming what is missing or refused.
NavigationMeshes LoadNavigation(const Vfs::FileSystem &files, Sim::DefinitionRegistry &definitions);
} // namespace Jettison::Ai
