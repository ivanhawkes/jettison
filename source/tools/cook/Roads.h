#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <glm/vec2.hpp>
#include <glm/vec3.hpp>
#include <glm/vec4.hpp>

namespace Jettison::Cook
{
// A terrain's roads are text, a file each in defs/roads/<terrain>/, which a server has too
// (docs/terrain.md, "Roads"). The ground is raised or cut to meet them, and painted, by what is here;
// source/tools/blender/addons/jettison_ground.py shows the same while a road is drawn, by the same
// formula, and tests/data/road holds the two alike.
inline constexpr std::string_view kRoadsDirectory = "defs/roads/";

// How the ground goes into a tunnel's mouth, in squares of it: so far in it is still the road's, level
// from side to side, and the last of that is cut away, since the next square is the hill's own. The
// wall over the mouth hides both (Roadside.h).
inline constexpr double kMouthLevel = 3.0;
inline constexpr double kMouthCut = 1.5;

// The furthest a tunnel is wider than its road on a side, in metres.
inline constexpr double kMostTunnelSide = 1.0;

// In metres and degrees, along the world's axes.
struct RoadNode
{
	glm::dvec3 place{0.0};

	// The handles of a Bezier curve, by x and z from the node: towards the node before it and the one
	// after. Of none the way is straight.
	glm::dvec2 in{0.0};
	glm::dvec2 out{0.0};

	double width{8.0};

	// Above nought down to the right, as the nodes go.
	double bank{0.0};

	// How far from its edge the ground is its own again.
	double shoulder{8.0};

	// What there is from it to the next node (Roadside.h), each by its file's name: the bridge the road
	// goes over or the tunnel it goes through, none when empty, and what stands in a row beside it.
	std::string bridge;
	std::string tunnel;
	std::vector<std::string> left;
	std::vector<std::string> right;
};

struct RoadSource
{
	// Its file, for what is said of it.
	std::string path;

	// Of the terrain's materials: what lies across its width, and over its shoulder, none when empty.
	std::string material;
	std::string shoulder;

	// The library material whose textures run along it, across its width and a repeat every so many
	// metres, with its lines and ruts: none when empty.
	std::string strip;
	double repeat{16.0};

	// What it may climb and be banked, past which the cook warns.
	double steepest{8.0};
	double mostBank{8.0};

	// A ring: from its last node it goes on to its first.
	bool closed{false};

	// Two at least.
	std::vector<RoadNode> nodes;
};

// Throws std::runtime_error naming the path, and the node, for text that is not one or a value out of
// range.
RoadSource ReadRoad(std::string_view text, const std::string &path);

// Stretches of a road, each from a node to the next, that follow on: from which node, and how many.
struct RoadRun
{
	std::size_t node{0};
	std::size_t stretches{0};
};

// The longest runs of a road's stretches whose first nodes all have what is asked. One over a ring's
// first node is whole, and one all round it starts there.
std::vector<RoadRun> RunsOf(const RoadSource &road, const std::function<bool(const RoadNode &)> &has);

// A place on a road's middle line, by x and z.
struct RoadStation
{
	glm::dvec2 place{0.0};
	glm::dvec2 heading{0.0};

	// From the road's first node, on past its length where a run goes over a ring's first.
	double along{0.0};
	double height{0.0};
	double width{0.0};
	double bank{0.0};

	// To the nearer end of the bridge or the tunnel it is on, nought off one.
	double onBridge{0.0};
};

// What a road is at a place near it.
struct RoadPlace
{
	std::size_t road{0};

	// From its middle line, and how much of that is to its right. For the ground a road ends where a
	// bridge begins, so on one a place is as far past its edge as it is from the bridge's nearer end,
	// where that is more. In a tunnel past its mouth it is no road's.
	double distance{0.0};
	double across{0.0};

	// From its first node, below nought before it and more than its length past its last.
	double along{0.0};

	double width{0.0};
	double shoulder{0.0};

	// Its surface's, past its edge as at its edge.
	double height{0.0};

	// How far the ground is the road's: one on it, and none where its shoulder ends.
	double share{0.0};

	// In a tunnel's mouth, where the ground is cut away.
	bool cut{false};
};

// Where a tile's strip is laid: a texel every half a square and at the squares' own corners, so that a
// tile's edge has the same as its neighbour's and a place between two is of both. Each is how far
// across the road it is, in widths from its middle to the right; the cosine and the sine of its turn
// along the strip's repeat; and the metres to where the strip ends, at the road's end or where it meets
// another road, at most one, and below nought where there is none.
struct StripImage
{
	std::string strip;
	double repeat{0.0};
	std::uint32_t side{0};
	std::vector<glm::vec4> texels;
};

// A terrain's roads together.
class Roads
{
  public:
	// Over ground of a sample so many metres apart. Throws std::runtime_error naming the road and the
	// node for two nodes at one place, or a way longer than a road may be, and naming the road for a
	// ring that is a bridge or a tunnel all round.
	Roads(std::vector<RoadSource> sources, double spacing);

	const std::vector<RoadSource> &Sources() const
	{
		return m_sources;
	}

	// The roads a place, by x and z, is on or on the shoulder of, in their own order.
	std::vector<RoadPlace> At(const glm::dvec2 &place) const;

	// The height they give a place whose own is that, or none where they leave it.
	std::optional<double> Height(const glm::dvec2 &place, double own) const;

	// Whether a tunnel's mouth has the ground cut away there.
	bool IsCut(const glm::dvec2 &place) const;

	// The strip's over a square of the ground from its corner, none where no road there has any. Throws
	// std::runtime_error naming both roads where two of theirs differ.
	std::optional<StripImage> Strip(const glm::dvec2 &corner, std::uint32_t squares) const;

	// Where they climb or lean more than they may, naming the road and the node.
	std::vector<std::string> Warnings() const;

	// The places along a run of a road, some half a metre apart, its two ends among them.
	std::vector<RoadStation> Along(std::size_t road, const RoadRun &run) const;

	// The metres a repeat of a road's strip covers: its own, or a ring's fitted to whole ones round it.
	double RepeatOf(std::size_t road) const;

  private:
	// A straight piece of a road's way, some half a metre.
	struct Piece
	{
		std::size_t road{0};

		// The node it is after.
		std::size_t node{0};
		glm::dvec2 from{0.0};
		glm::dvec2 heading{0.0};
		double length{0.0};

		// From the first node.
		double along{0.0};
	};

	// A node's height, width, bank and shoulder, how far along the way it is, and how fast each of the
	// four changes there.
	struct Stop
	{
		glm::dvec4 values{0.0};
		double along{0.0};
		glm::dvec4 rates{0.0};
	};

	static void SetRates(std::vector<Stop> &stops, bool closed);

	// The four at a place along the way from a node to the next.
	glm::dvec4 Between(std::size_t road, std::size_t node, double along) const;

	// A stretch the ground is left alone in, a bridge or a tunnel, from where to where along its road.
	struct Built
	{
		double from{0.0};
		double to{0.0};
		bool tunnel{false};
	};

	// The one a place along a road is on, none off one, and how far it is from its nearer end.
	std::pair<const Built *, double> BuiltAt(std::size_t road, double along) const;

	std::vector<RoadSource> m_sources;
	double m_spacing;

	// By road and node, and a ring's first again as its last.
	std::vector<std::vector<Stop>> m_stops;

	// By road.
	std::vector<std::vector<Built>> m_built;
	std::vector<Piece> m_pieces;

	// The pieces that reach into each square of the ground, by its row and column.
	std::map<std::pair<std::int64_t, std::int64_t>, std::vector<std::size_t>> m_near;
};

// How much of the road's own material lies at a place, and of its shoulder's, from nought to one, where
// a texel of paint is so many metres.
double RoadLaid(const RoadPlace &place, double texel);
double ShoulderLaid(const RoadPlace &place);
} // namespace Jettison::Cook
