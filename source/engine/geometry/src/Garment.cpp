#include <jettison/geometry/Garment.h>

#include <glm/glm.hpp>

#include <algorithm>
#include <cmath>
#include <format>
#include <limits>
#include <map>
#include <queue>
#include <ranges>
#include <span>
#include <stdexcept>
#include <tuple>
#include <utility>

namespace Jettison::Geometry
{
namespace
{
constexpr std::uint32_t kNone = std::numeric_limits<std::uint32_t>::max();

// How far a pattern's length may be from its edge's as drawn, either way: a gather's fullness, and well
// short of a pattern in centimetres.
constexpr float kMostFullness = 2.0f;

// How far from a right angle the corners opposite a square's diagonal may be, as a share of its length
// squared.
constexpr float kSquareness = 0.25f;

using Triangle = std::array<std::uint32_t, 3>;


[[noreturn]] void Refuse(std::string_view what)
{
	throw std::runtime_error(std::string{what});
}


// A place as Blender's 3D cursor gives it, its Z up.
std::string At(const glm::vec3 &position)
{
	return std::format(
	    "({:.3f}, {:.3f}, {:.3f}) in Blender", position.x, 0.0f - position.z, position.y);
}


bool Before(const glm::vec3 &left, const glm::vec3 &right)
{
	return std::tie(left.x, left.y, left.z) < std::tie(right.x, right.y, right.z);
}


// One vertex for all at a place, as an exporter splits them at a seam of the pattern or the texture,
// with each corner of a triangle its place on the pattern still.
struct Welded
{
	std::vector<GarmentVertex> vertices;
	std::vector<Triangle> triangles;
	std::vector<std::array<glm::vec2, 3>> pattern;
};


Welded Weld(GarmentSource source)
{
	const auto count = static_cast<std::uint32_t>(source.vertices.size());
	std::vector<std::uint32_t> order(count);
	for (std::uint32_t index = 0; index < count; ++index)
		order[index] = index;
	std::ranges::stable_sort(
	    order, [&](std::uint32_t left, std::uint32_t right)
	    { return Before(source.vertices[left].position, source.vertices[right].position); });
	Welded welded;
	std::vector<std::uint32_t> made(count);
	for (const std::uint32_t index : order)
	{
		GarmentVertex &vertex = source.vertices[index];
		if (welded.vertices.empty() || welded.vertices.back().position != vertex.position)
			welded.vertices.push_back(vertex);
		made[index] = static_cast<std::uint32_t>(welded.vertices.size() - 1);
	}
	for (const Triangle &triangle : source.triangles)
	{
		const Triangle corners{made[triangle[0]], made[triangle[1]], made[triangle[2]]};
		if (corners[0] == corners[1] || corners[1] == corners[2] || corners[2] == corners[0])
			continue;
		welded.triangles.push_back(corners);
		if (!source.pattern.empty())
			welded.pattern.push_back(
			    {source.pattern[triangle[0]], source.pattern[triangle[1]],
			     source.pattern[triangle[2]]});
	}
	return welded;
}


void CheckVertices(std::span<GarmentVertex> vertices)
{
	for (GarmentVertex &vertex : vertices)
	{
		if (!(vertex.free >= 0.0f && vertex.free <= 1.0f))
			Refuse(
			    std::format(
			        "its looseness is {} at {}, and goes from 0 to 1", vertex.free,
			        At(vertex.position)));
		float sum = 0.0f;
		for (const float weight : vertex.weights)
			sum += weight;
		if (!(sum > 0.0f))
			Refuse(std::format("its vertex at {} has no weights to a bone", At(vertex.position)));
		for (float &weight : vertex.weights)
			weight /= sum;
	}
}


// The cloth's triangles that have a free corner, and their vertices, the free ones first.
Welded Simulated(Welded whole, std::size_t &freeVertices)
{
	std::vector<std::uint8_t> used(whole.vertices.size(), 0);
	Welded kept;
	for (std::size_t index = 0; index < whole.triangles.size(); ++index)
	{
		const Triangle &triangle = whole.triangles[index];
		if (std::ranges::none_of(
		        triangle, [&](std::uint32_t corner) { return whole.vertices[corner].free > 0.0f; }))
			continue;
		for (const std::uint32_t corner : triangle)
			used[corner] = 1;
		kept.triangles.push_back(triangle);
		if (!whole.pattern.empty())
			kept.pattern.push_back(whole.pattern[index]);
	}
	std::vector<std::uint32_t> made(whole.vertices.size(), kNone);
	for (const bool free : {true, false})
	{
		for (std::size_t index = 0; index < whole.vertices.size(); ++index)
			if (used[index] != 0 && (whole.vertices[index].free > 0.0f) == free)
			{
				made[index] = static_cast<std::uint32_t>(kept.vertices.size());
				kept.vertices.push_back(whole.vertices[index]);
			}
		if (free)
			freeVertices = kept.vertices.size();
	}
	for (Triangle &triangle : kept.triangles)
		for (std::uint32_t &corner : triangle)
			corner = made[corner];
	return kept;
}


// An edge of the cloth: its length at rest, and what is across it, the third corner of each triangle it
// is of with how far that is from its two ends.
struct Edge
{
	struct Side
	{
		std::uint32_t corner{};
		float toA{};
		float toB{};
	};
	float length{};
	std::vector<Side> sides;
};

using Edges = std::map<std::pair<std::uint32_t, std::uint32_t>, Edge>;


Edges FindEdges(const Welded &cloth)
{
	Edges edges;
	const auto length = [&](std::size_t triangle, std::size_t from, std::size_t to)
	{
		const GarmentVertex &a = cloth.vertices[cloth.triangles[triangle][from]];
		const GarmentVertex &b = cloth.vertices[cloth.triangles[triangle][to]];
		const float drawn = glm::distance(a.position, b.position);
		if (cloth.pattern.empty())
			return drawn;
		const float cut = glm::distance(cloth.pattern[triangle][from], cloth.pattern[triangle][to]);
		if (!(cut <= drawn * kMostFullness && cut * kMostFullness >= drawn))
			Refuse(
			    std::format(
			        "its pattern has {:.4f} m where the mesh has {:.4f} m at {}: a pattern is in "
			        "metres, and "
			        "within a factor of {} of what is drawn",
			        cut, drawn, At(a.position), kMostFullness));
		return cut;
	};
	for (std::size_t triangle = 0; triangle < cloth.triangles.size(); ++triangle)
		for (std::size_t corner = 0; corner < 3; ++corner)
		{
			std::size_t from = corner;
			std::size_t to = (corner + 1) % 3;
			const std::size_t across = (corner + 2) % 3;
			const Triangle &corners = cloth.triangles[triangle];
			if (corners[from] > corners[to])
				std::swap(from, to);
			Edge &edge = edges[{corners[from], corners[to]}];
			edge.length += length(triangle, from, to);
			edge.sides.push_back(
			    {corners[across], length(triangle, from, across), length(triangle, to, across)});
		}

	// The two sides of a seam may be cut to different lengths, and are sewn to meet between them.
	for (Edge &edge : edges | std::views::values)
		edge.length /= static_cast<float>(edge.sides.size());
	return edges;
}


// How far apart the corners across an edge are with the cloth laid flat there.
float Unfolded(const Edge &edge)
{
	const auto place = [&](const Edge::Side &side)
	{
		const float along = (side.toA * side.toA - side.toB * side.toB + edge.length * edge.length) /
		                    (2.0f * edge.length);
		return glm::vec2{along, std::sqrt(std::max(side.toA * side.toA - along * along, 0.0f))};
	};
	const glm::vec2 one = place(edge.sides[0]);
	const glm::vec2 other = place(edge.sides[1]);
	return glm::distance(one, glm::vec2{other.x, -other.y});
}


// Whether the edge is the diagonal of a square its two triangles are, which gives as the square leans.
bool IsDiagonal(const Edge &edge)
{
	const float squared = edge.length * edge.length;
	return edge.sides.size() == 2 && std::ranges::all_of(
	                                     edge.sides,
	                                     [&](const Edge::Side &side)
	                                     {
		                                     const float legs =
		                                         side.toA * side.toA + side.toB * side.toB;
		                                     return std::abs(legs - squared) < kSquareness * squared;
	                                     });
}


// The way along the cloth from each vertex to the nearest held one, and that one.
struct Ways
{
	std::vector<float> length;
	std::vector<std::uint32_t> from;
};


Ways FindWays(const Welded &cloth, const Edges &edges)
{
	std::vector<std::vector<std::pair<std::uint32_t, float>>> about(cloth.vertices.size());
	for (const auto &[ends, edge] : edges)
	{
		about[ends.first].emplace_back(ends.second, edge.length);
		about[ends.second].emplace_back(ends.first, edge.length);
	}
	Ways ways;
	ways.length.assign(cloth.vertices.size(), std::numeric_limits<float>::infinity());
	ways.from.assign(cloth.vertices.size(), kNone);
	using Reached = std::pair<float, std::uint32_t>;
	std::priority_queue<Reached, std::vector<Reached>, std::greater<>> next;
	for (std::uint32_t vertex = 0; vertex < cloth.vertices.size(); ++vertex)
		if (!(cloth.vertices[vertex].free > 0.0f))
		{
			ways.length[vertex] = 0.0f;
			ways.from[vertex] = vertex;
			next.emplace(0.0f, vertex);
		}
	while (!next.empty())
	{
		const auto [way, vertex] = next.top();
		next.pop();
		if (way > ways.length[vertex])
			continue;
		for (const auto &[neighbour, length] : about[vertex])
			if (way + length < ways.length[neighbour])
			{
				ways.length[neighbour] = way + length;
				ways.from[neighbour] = ways.from[vertex];
				next.emplace(way + length, neighbour);
			}
	}
	return ways;
}


std::vector<GarmentLink> FindLinks(const Welded &cloth, const Edges &edges, const Ways &ways)
{
	std::vector<GarmentLink> links;
	const auto link = [&](std::uint32_t a, std::uint32_t b, float length, GarmentLinkKind kind)
	{
		if (a != b && (cloth.vertices[a].free > 0.0f || cloth.vertices[b].free > 0.0f))
			links.push_back({a, b, length, kind});
	};
	for (const auto &[ends, edge] : edges)
	{
		const bool diagonal = IsDiagonal(edge);
		link(
		    ends.first, ends.second, edge.length,
		    diagonal ? GarmentLinkKind::Shear : GarmentLinkKind::Edge);
		if (edge.sides.size() != 2)
			continue;
		const std::uint32_t one = edge.sides[0].corner;
		const std::uint32_t other = edge.sides[1].corner;

		// Without a pattern, a fold that is drawn is kept.
		const float across =
		    cloth.pattern.empty()
		        ? glm::distance(cloth.vertices[one].position, cloth.vertices[other].position)
		        : Unfolded(edge);
		link(one, other, across, diagonal ? GarmentLinkKind::Shear : GarmentLinkKind::Bend);
	}
	const auto way = [&](const GarmentLink &each)
	{ return std::min(ways.length[each.a], ways.length[each.b]); };
	std::ranges::stable_sort(links, {}, way);
	return links;
}


std::vector<GarmentPull> FindPulls(Welded &cloth, const Edges &edges, std::size_t freeVertices)
{
	std::vector<std::vector<std::uint32_t>> about(freeVertices);
	for (const auto &[a, b] : edges | std::views::keys)
	{
		if (a < freeVertices)
			about[a].push_back(b);
		if (b < freeVertices)
			about[b].push_back(a);
	}
	std::vector<GarmentPull> pulls;
	for (std::uint32_t vertex = 0; vertex < freeVertices; ++vertex)
	{
		GarmentVertex &at = cloth.vertices[vertex];

		// The normal is weighed as the ways are.
		glm::mat3 ways{0.0f};
		float size = 0.0f;
		for (const std::uint32_t neighbour : about[vertex])
		{
			const glm::vec3 way = cloth.vertices[neighbour].position - at.position;
			ways += glm::outerProduct(way, way);
			size += glm::dot(way, way);
		}
		ways += size * glm::outerProduct(at.normal, at.normal);
		const glm::mat3 inverse = glm::inverse(ways);
		at.normalPull = size * (inverse * at.normal);
		for (const std::uint32_t neighbour : about[vertex])
		{
			const glm::vec3 pull = inverse * (cloth.vertices[neighbour].position - at.position);
			if (!std::isfinite(pull.x + pull.y + pull.z))
				Refuse(std::format("its triangles at {} have no area", At(at.position)));
			pulls.push_back({vertex, neighbour, pull});
		}
	}
	return pulls;
}


// Each vertex's normal at rest, its triangles' by their areas, of the whole cloth, so that the held
// edge of what is simulated has what its other side gives it. Returns the area of those with a free
// corner.
float AddNormals(Welded &cloth)
{
	float area = 0.0f;
	for (GarmentVertex &vertex : cloth.vertices)
		vertex.normal = glm::vec3{0.0f};
	for (const auto &[a, b, c] : cloth.triangles)
	{
		const glm::vec3 &from = cloth.vertices[a].position;
		const glm::vec3 cross =
		    glm::cross(cloth.vertices[b].position - from, cloth.vertices[c].position - from);
		for (const std::uint32_t corner : {a, b, c})
			cloth.vertices[corner].normal += cross;
		if (cloth.vertices[a].free > 0.0f || cloth.vertices[b].free > 0.0f ||
		    cloth.vertices[c].free > 0.0f)
			area += 0.5f * glm::length(cross);
	}
	for (GarmentVertex &vertex : cloth.vertices)
		if (const float length = glm::length(vertex.normal); length > 0.0f)
			vertex.normal /= length;
	return area;
}
} // namespace


std::optional<std::uint32_t> Garment::JointAt(const glm::vec3 &position) const
{
	const std::span<const GarmentVertex> free{vertices.data(), freeVertices};
	const auto found = std::ranges::lower_bound(free, position, &Before, &GarmentVertex::position);
	if (found == free.end() || found->position != position)
		return std::nullopt;
	return static_cast<std::uint32_t>(skinJoints + static_cast<std::size_t>(found - free.begin()));
}


Garment MakeGarment(GarmentMark mark, GarmentSource source)
{
	Garment garment;
	garment.mark = std::move(mark);
	CheckVertices(source.vertices);
	Welded whole = Weld(std::move(source));
	garment.area = AddNormals(whole);
	Welded cloth = Simulated(std::move(whole), garment.freeVertices);
	if (garment.freeVertices == 0)
		Refuse("nothing of it is free, so there is nothing to simulate: paint its looseness above 0");
	if (garment.freeVertices > kMaxFreeVertices)
		Refuse(
		    std::format(
		        "{} of its vertices are free, and at most {} are simulated: use a coarser mesh",
		        garment.freeVertices, kMaxFreeVertices));
	const Edges edges = FindEdges(cloth);
	const Ways ways = FindWays(cloth, edges);
	for (std::uint32_t vertex = 0; vertex < garment.freeVertices; ++vertex)
	{
		if (ways.from[vertex] == kNone)
			Refuse(
			    std::format(
			        "its vertex at {} is free and nothing holds it: paint some of that piece's "
			        "looseness 0, or "
			        "close the seam it hangs by",
			        At(cloth.vertices[vertex].position)));
		garment.tethers.push_back({ways.from[vertex], vertex, ways.length[vertex]});
	}
	garment.links = FindLinks(cloth, edges, ways);
	garment.pulls = FindPulls(cloth, edges, garment.freeVertices);
	garment.vertices = std::move(cloth.vertices);
	garment.triangles = std::move(cloth.triangles);
	return garment;
}
} // namespace Jettison::Geometry
