#include "LevelError.h"

#include <fastgltf/core.hpp>
#include <fastgltf/glm_element_traits.hpp>
#include <fastgltf/tools.hpp>
#include <glm/glm.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <format>
#include <limits>
#include <numeric>
#include <stdexcept>
#include <vector>

#include <jettison/geometry/GltfFile.h>
#include <jettison/math/Vector.h>

namespace Jettison::Geometry
{
namespace
{
// The most cells a grid has along an axis. It has about the cube root of its triangles' count, which
// leaves a surface (two-dimensional in a three-dimensional grid) a few triangles a cell; this bounds
// its cells at two million.
constexpr std::size_t kMaxGridSide = 128;

using Triangle = std::array<std::uint32_t, 3>;

// A mesh's triangles at rest, its primitives' together, and the vertices they use.
struct Surface
{
	std::vector<glm::dvec3> positions;
	std::vector<Triangle> triangles;
};


std::runtime_error Error(const GltfFile &file, std::size_t mesh, std::string_view what)
{
	return std::runtime_error(std::format("Cannot cook {}: mesh {} {}", file.Name(), mesh, what));
}


Surface ReadSurface(const GltfFile &file, std::size_t mesh)
{
	const fastgltf::Asset &asset = file.Asset();
	Surface surface;
	for (const fastgltf::Primitive &primitive : asset.meshes.at(mesh).primitives)
	{
		const auto position = primitive.findAttribute("POSITION");
		if (primitive.type != fastgltf::PrimitiveType::Triangles ||
		    position == primitive.attributes.end())
			throw Error(file, mesh, "has a primitive that is not triangles of positions");
		const auto base = static_cast<std::uint32_t>(surface.positions.size());
		const std::size_t count = asset.accessors.at(position->accessorIndex).count;
		bool finite = true;
		fastgltf::iterateAccessor<glm::vec3>(
		    asset, asset.accessors.at(position->accessorIndex),
		    [&](const glm::vec3 &value)
		    {
			    finite = finite && Math::IsFinite(value);
			    surface.positions.emplace_back(value);
		    });
		if (!finite)
			throw Error(file, mesh, "has a position that is not finite");
		std::vector<std::uint32_t> indices;
		if (primitive.indicesAccessor)
			fastgltf::iterateAccessor<std::uint32_t>(
			    asset, asset.accessors.at(*primitive.indicesAccessor),
			    [&](std::uint32_t index) { indices.push_back(index); });
		else
		{
			indices.resize(count);
			std::iota(indices.begin(), indices.end(), 0u);
		}
		if (indices.size() % 3 != 0 ||
		    std::ranges::any_of(indices, [&](std::uint32_t index) { return index >= count; }))
			throw Error(file, mesh, "has a primitive whose indices are not triangles of its vertices");
		for (std::size_t corner = 0; corner < indices.size(); corner += 3)
			surface.triangles.push_back(
			    {base + indices[corner], base + indices[corner + 1], base + indices[corner + 2]});
	}
	if (surface.triangles.empty())
		throw Error(file, mesh, "has no triangles");
	return surface;
}


// The point of triangle abc nearest p (Ericson, Real-Time Collision Detection, 5.1.5).
glm::dvec3 ClosestPoint(
    const glm::dvec3 &p, const glm::dvec3 &a, const glm::dvec3 &b, const glm::dvec3 &c)
{
	const glm::dvec3 ab = b - a;
	const glm::dvec3 ac = c - a;
	const double d1 = glm::dot(ab, p - a);
	const double d2 = glm::dot(ac, p - a);
	if (d1 <= 0.0 && d2 <= 0.0)
		return a;
	const double d3 = glm::dot(ab, p - b);
	const double d4 = glm::dot(ac, p - b);
	if (d3 >= 0.0 && d4 <= d3)
		return b;
	const double vc = (d1 * d4) - (d3 * d2);
	if (vc <= 0.0 && d1 >= 0.0 && d3 <= 0.0)
		return a + ((d1 / (d1 - d3)) * ab);
	const double d5 = glm::dot(ab, p - c);
	const double d6 = glm::dot(ac, p - c);
	if (d6 >= 0.0 && d5 <= d6)
		return c;
	const double vb = (d5 * d2) - (d1 * d6);
	if (vb <= 0.0 && d2 >= 0.0 && d6 <= 0.0)
		return a + ((d2 / (d2 - d6)) * ac);
	const double va = (d3 * d6) - (d5 * d4);
	if (va <= 0.0 && (d4 - d3) >= 0.0 && (d5 - d6) >= 0.0)
		return b + (((d4 - d3) / ((d4 - d3) + (d5 - d6))) * (c - b));

	// A triangle with no area has no inside, and its edges have answered above.
	const double sum = va + vb + vc;
	if (!(sum != 0.0))
		return a;
	return a + (ab * (vb / sum)) + (ac * (vc / sum));
}


// A uniform grid of cubic cells over a surface's triangles, each held by every cell its bounds touch.
class TriangleGrid
{
  public:
	explicit TriangleGrid(const Surface &surface) : m_surface{surface}
	{
		m_low = glm::dvec3{std::numeric_limits<double>::max()};
		glm::dvec3 high{std::numeric_limits<double>::lowest()};
		for (const Triangle &triangle : surface.triangles)
			for (const std::uint32_t corner : triangle)
			{
				m_low = glm::min(m_low, surface.positions[corner]);
				high = glm::max(high, surface.positions[corner]);
			}
		const glm::dvec3 extent = high - m_low;
		const double longest = std::max({extent.x, extent.y, extent.z});
		const auto side = std::clamp(
		    static_cast<std::size_t>(
		        std::ceil(std::cbrt(static_cast<double>(surface.triangles.size())))),
		    std::size_t{1}, kMaxGridSide);

		// A mesh of a single point has no extent, and one cell.
		m_cell = longest > 0.0 ? longest / static_cast<double>(side) : 1.0;
		for (int axis = 0; axis < 3; ++axis)
			m_dims[axis] = std::clamp(
			    static_cast<std::ptrdiff_t>(std::ceil(extent[axis] / m_cell)), std::ptrdiff_t{1},
			    static_cast<std::ptrdiff_t>(side));
		m_starts.assign((static_cast<std::size_t>(m_dims[0] * m_dims[1] * m_dims[2])) + 1, 0);

		// Counted, then filled in triangle order, so the same mesh gives the same grid.
		for (int pass = 0; pass < 2; ++pass)
		{
			std::vector<std::uint32_t> next{m_starts.begin(), m_starts.end() - 1};
			for (std::uint32_t index = 0; index < surface.triangles.size(); ++index)
			{
				glm::dvec3 low{std::numeric_limits<double>::max()};
				glm::dvec3 up{std::numeric_limits<double>::lowest()};
				for (const std::uint32_t corner : surface.triangles[index])
				{
					low = glm::min(low, surface.positions[corner]);
					up = glm::max(up, surface.positions[corner]);
				}
				const auto first = CellOf(low);
				const auto last = CellOf(up);
				for (std::ptrdiff_t z = first[2]; z <= last[2]; ++z)
					for (std::ptrdiff_t y = first[1]; y <= last[1]; ++y)
						for (std::ptrdiff_t x = first[0]; x <= last[0]; ++x)
						{
							const std::size_t cell = Index(x, y, z);
							if (pass == 0)
								++m_starts[cell + 1];
							else
								m_triangles[next[cell]++] = index;
						}
			}
			if (pass == 0)
			{
				std::partial_sum(m_starts.begin(), m_starts.end(), m_starts.begin());
				m_triangles.resize(m_starts.back());
			}
		}
	}


	// The squared distance from p to the nearest triangle: the cells round p's in rings, each ring
	// after the last, until the nearest found is nearer than any cell not yet visited can hold.
	double NearestSquared(const glm::dvec3 &p) const
	{
		const auto home = CellOf(p);
		const std::ptrdiff_t rings = std::max({m_dims[0], m_dims[1], m_dims[2]});
		double best = std::numeric_limits<double>::max();
		for (std::ptrdiff_t ring = 0; ring < rings; ++ring)
		{
			for (std::ptrdiff_t z = std::max<std::ptrdiff_t>(home[2] - ring, 0);
			     z <= std::min(home[2] + ring, m_dims[2] - 1); ++z)
				for (std::ptrdiff_t y = std::max<std::ptrdiff_t>(home[1] - ring, 0);
				     y <= std::min(home[1] + ring, m_dims[1] - 1); ++y)
				{
					// Inside the ring's square only its two sides' cells are new.
					const bool edge = std::abs(z - home[2]) == ring || std::abs(y - home[1]) == ring;
					const std::ptrdiff_t step = edge || ring == 0 ? 1 : 2 * ring;
					for (std::ptrdiff_t x = home[0] - ring; x <= home[0] + ring; x += step)
						if (x >= 0 && x < m_dims[0])
							best = std::min(best, CellNearestSquared(Index(x, y, z), p));
				}

			// The point is in its cell, or nearest the cell its position is clamped to, so a cell one
			// ring further is at least this many cells away.
			const double reached = static_cast<double>(ring) * m_cell;
			if (best <= reached * reached)
				break;
		}
		return best;
	}

  private:
	glm::i64vec3 CellOf(const glm::dvec3 &p) const
	{
		glm::i64vec3 cell{};
		for (int axis = 0; axis < 3; ++axis)
			cell[axis] = std::clamp(
			    static_cast<std::ptrdiff_t>(std::floor((p[axis] - m_low[axis]) / m_cell)),
			    std::ptrdiff_t{0}, m_dims[axis] - 1);
		return cell;
	}


	std::size_t Index(std::ptrdiff_t x, std::ptrdiff_t y, std::ptrdiff_t z) const
	{
		return static_cast<std::size_t>((((z * m_dims[1]) + y) * m_dims[0]) + x);
	}


	double CellNearestSquared(std::size_t cell, const glm::dvec3 &p) const
	{
		double best = std::numeric_limits<double>::max();
		for (std::uint32_t at = m_starts[cell]; at < m_starts[cell + 1]; ++at)
		{
			const Triangle &triangle = m_surface.triangles[m_triangles[at]];
			const glm::dvec3 nearest = ClosestPoint(
			    p, m_surface.positions[triangle[0]], m_surface.positions[triangle[1]],
			    m_surface.positions[triangle[2]]);
			const glm::dvec3 offset = p - nearest;
			best = std::min(best, glm::dot(offset, offset));
		}
		return best;
	}

	const Surface &m_surface;
	glm::dvec3 m_low{};
	double m_cell{1.0};
	glm::i64vec3 m_dims{1};
	std::vector<std::uint32_t> m_starts;
	std::vector<std::uint32_t> m_triangles;
};


// The most any vertex a surface's triangles use is from the grid's.
double FurthestSquared(const Surface &from, const TriangleGrid &to)
{
	std::vector<bool> used(from.positions.size(), false);
	for (const Triangle &triangle : from.triangles)
		for (const std::uint32_t corner : triangle)
			used[corner] = true;
	double furthest = 0.0;
	for (std::size_t vertex = 0; vertex < used.size(); ++vertex)
		if (used[vertex])
			furthest = std::max(furthest, to.NearestSquared(from.positions[vertex]));
	return furthest;
}
} // namespace


float MeshDistance(const GltfFile &file, std::size_t mesh, std::size_t other)
{
	const Surface surface = ReadSurface(file, mesh);
	const Surface otherSurface = ReadSurface(file, other);
	const TriangleGrid grid{surface};
	const TriangleGrid otherGrid{otherSurface};
	return static_cast<float>(
	    std::sqrt(std::max(FurthestSquared(surface, otherGrid), FurthestSquared(otherSurface, grid))));
}
} // namespace Jettison::Geometry
