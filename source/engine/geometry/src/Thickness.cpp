#include <jettison/geometry/Thickness.h>

#include <glm/geometric.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <numeric>

namespace Jettison::Geometry
{
namespace
{
// Rays a point: enough that the harmonic mean settles to a few percent on a face's curves.
constexpr std::uint32_t kThicknessRays = 32;

// The cosine of the half-angle of the cone the rays fill, 45 degrees: a slab reads within a sixth of
// its depth, and a ray along a crease's wall does not count.
constexpr float kConeCosine = 0.70710678f;

// A hit nearer than this is the point's own surface, where every ray starts: a micrometre, far
// under any flesh.
constexpr float kMinHitDistance = 1.0e-6f;

// The golden angle, in radians: each ray turned this far round the cone from the one before, so
// none line up.
constexpr float kGoldenAngle = 2.39996323f;

// Triangles a leaf of the hierarchy holds, past which it is split.
constexpr std::uint32_t kLeafTriangles = 4;

// A ray's walk down the hierarchy holds at most this many nodes to visit: twice its depth, which a
// median split keeps to the logarithm of the triangles.
constexpr std::size_t kMaxStack = 128;

constexpr float kHuge = std::numeric_limits<float>::max();

struct Box
{
	glm::vec3 low{kHuge};
	glm::vec3 high{-kHuge};

	void Add(const glm::vec3 &point)
	{
		low = glm::min(low, point);
		high = glm::max(high, point);
	}
};

// A node of the hierarchy: a leaf's triangles are count of the order from first; an inner node has
// count 0 and its two children at first and first + 1.
struct Node
{
	Box bounds;
	std::uint32_t first{};
	std::uint32_t count{};
};

// A bounding volume hierarchy over the triangles, split at the median along the longest axis of
// their centres, for the nearest hit along a ray.
class Hierarchy
{
  public:
	explicit Hierarchy(std::span<const glm::vec3> triangles)
	    : m_triangles{triangles}, m_order(triangles.size() / 3)
	{
		std::iota(m_order.begin(), m_order.end(), 0u);
		m_centres.reserve(m_order.size());
		for (std::size_t triangle = 0; triangle < m_order.size(); ++triangle)
			m_centres.push_back(
			    (triangles[triangle * 3] + triangles[triangle * 3 + 1] + triangles[triangle * 3 + 2]) /
			    3.0f);
		m_nodes.emplace_back();
		Build(0, 0, static_cast<std::uint32_t>(m_order.size()));
	}

	// The distance to the nearest triangle along the ray, either face, past kMinHitDistance and
	// within limit; limit where none is.
	float Nearest(const glm::vec3 &origin, const glm::vec3 &direction, float limit) const
	{
		const glm::vec3 inverse = 1.0f / direction;
		std::array<std::uint32_t, kMaxStack> stack{};
		std::size_t size = 0;
		stack[size++] = 0;
		float nearest = limit;
		while (size > 0)
		{
			const Node &node = m_nodes[stack[--size]];
			if (!Crosses(node.bounds, origin, inverse, nearest))
				continue;
			if (node.count == 0)
			{
				if (size + 2 > kMaxStack)
					continue;
				stack[size++] = node.first;
				stack[size++] = node.first + 1;
				continue;
			}
			for (std::uint32_t index = node.first; index < node.first + node.count; ++index)
				nearest = std::min(nearest, Hit(m_order[index], origin, direction, nearest));
		}
		return nearest;
	}

  private:
	void Build(std::uint32_t node, std::uint32_t first, std::uint32_t count)
	{
		Box bounds;
		Box centres;
		for (std::uint32_t index = first; index < first + count; ++index)
		{
			const std::size_t triangle = m_order[index];
			for (std::size_t corner = 0; corner < 3; ++corner)
				bounds.Add(m_triangles[triangle * 3 + corner]);
			centres.Add(m_centres[triangle]);
		}
		m_nodes[node].bounds = bounds;
		if (count <= kLeafTriangles)
		{
			m_nodes[node].first = first;
			m_nodes[node].count = count;
			return;
		}
		const glm::vec3 extent = centres.high - centres.low;
		const int axis =
		    extent.x >= extent.y && extent.x >= extent.z ? 0 : (extent.y >= extent.z ? 1 : 2);
		const std::uint32_t half = count / 2;
		// Ties broken by the triangle's index, so the split is the same on every run.
		std::nth_element(
		    m_order.begin() + first, m_order.begin() + first + half, m_order.begin() + first + count,
		    [&](std::uint32_t a, std::uint32_t b)
		    {
			    return m_centres[a][axis] != m_centres[b][axis]
			               ? m_centres[a][axis] < m_centres[b][axis]
			               : a < b;
		    });
		const auto children = static_cast<std::uint32_t>(m_nodes.size());
		m_nodes.emplace_back();
		m_nodes.emplace_back();
		m_nodes[node].first = children;
		m_nodes[node].count = 0;
		Build(children, first, half);
		Build(children + 1, first + half, count - half);
	}

	// Whether the ray meets the box before the distance (the slab test).
	static bool Crosses(const Box &box, const glm::vec3 &origin, const glm::vec3 &inverse, float within)
	{
		const glm::vec3 a = (box.low - origin) * inverse;
		const glm::vec3 b = (box.high - origin) * inverse;
		const glm::vec3 near = glm::min(a, b);
		const glm::vec3 far = glm::max(a, b);
		const float enter = std::max({near.x, near.y, near.z, 0.0f});
		const float leave = std::min({far.x, far.y, far.z, within});
		return enter <= leave;
	}

	// The distance along the ray to the triangle, either face (Moller and Trumbore), or within where
	// it misses or is no nearer.
	float Hit(
	    std::size_t triangle, const glm::vec3 &origin, const glm::vec3 &direction, float within) const
	{
		const glm::vec3 &a = m_triangles[triangle * 3];
		const glm::vec3 edge1 = m_triangles[triangle * 3 + 1] - a;
		const glm::vec3 edge2 = m_triangles[triangle * 3 + 2] - a;
		const glm::vec3 p = glm::cross(direction, edge2);
		const float determinant = glm::dot(edge1, p);
		if (determinant == 0.0f)
			return within;
		const float inverse = 1.0f / determinant;
		const glm::vec3 s = origin - a;
		const float u = glm::dot(s, p) * inverse;
		if (u < 0.0f || u > 1.0f)
			return within;
		const glm::vec3 q = glm::cross(s, edge1);
		const float v = glm::dot(direction, q) * inverse;
		if (v < 0.0f || u + v > 1.0f)
			return within;
		const float distance = glm::dot(edge2, q) * inverse;
		return distance > kMinHitDistance && distance < within ? distance : within;
	}

	std::span<const glm::vec3> m_triangles;
	std::vector<std::uint32_t> m_order;
	std::vector<glm::vec3> m_centres;
	std::vector<Node> m_nodes;
};
} // namespace


std::vector<float> BakeThickness(
    std::span<const glm::vec3> points, std::span<const glm::vec3> normals,
    std::span<const glm::vec3> triangles)
{
	std::vector<float> thickness(points.size(), kMaxThickness);
	if (triangles.size() < 3)
		return thickness;
	const Hierarchy hierarchy{triangles};

	// The rays about +z, evenly over the cone's solid angle, the same for every point.
	std::array<glm::vec3, kThicknessRays> cone{};
	for (std::uint32_t ray = 0; ray < kThicknessRays; ++ray)
	{
		const float cosine =
		    1.0f - (1.0f - kConeCosine) * (static_cast<float>(ray) + 0.5f) / kThicknessRays;
		const float sine = std::sqrt(std::max(1.0f - cosine * cosine, 0.0f));
		const float turn = kGoldenAngle * static_cast<float>(ray);
		cone[ray] = {sine * std::cos(turn), sine * std::sin(turn), cosine};
	}

	for (std::size_t point = 0; point < points.size(); ++point)
	{
		const float length = glm::length(normals[point]);
		if (!(length > 0.0f))
			continue;
		const glm::vec3 inward = -normals[point] / length;
		// A frame about the inward normal (Frisvad's, as Duff et al. made it continuous).
		const float sign = std::copysign(1.0f, inward.z);
		const float a = -1.0f / (sign + inward.z);
		const float b = inward.x * inward.y * a;
		const glm::vec3 across{1.0f + sign * inward.x * inward.x * a, sign * b, -sign * inward.x};
		const glm::vec3 up{b, sign + inward.y * inward.y * a, -inward.y};
		float reciprocals = 0.0f;
		for (const glm::vec3 &ray : cone)
		{
			const glm::vec3 direction = across * ray.x + up * ray.y + inward * ray.z;
			reciprocals += 1.0f / hierarchy.Nearest(points[point], direction, kMaxThickness);
		}
		thickness[point] = static_cast<float>(kThicknessRays) / reciprocals;
	}
	return thickness;
}
} // namespace Jettison::Geometry
