#include <jettison/render/FarHills.h>

#include <algorithm>
#include <bit>
#include <cmath>
#include <numbers>

#include <glm/common.hpp>
#include <glm/geometric.hpp>

namespace Jettison::Render
{
// The shaders' own source, as C++: far_hills.glsl is written in the subset of GLSL that GLM accepts.
namespace Glsl
{
using namespace glm;
#include "far_hills.glsl"
} // namespace Glsl

namespace
{
// How many rows are made in a frame: a field of 8 km in 16, some 0.03 ms each.
constexpr std::uint32_t kRowsAFrame = 32;

// How many squares off a hill is at least that shades one: the ground nearer is its own slope, which
// its light knows.
constexpr std::uint32_t kNearestHill = 2;

// How far below the lowest ground the map's 0 is, in metres, so that what is on it with no shadow is
// well clear of one.
constexpr float kBelowGround = 100.0f;

// The turn of the sun, as the sine, that is made for anew: under a hundredth of its disc.
constexpr double kLeastTurn = 1.0e-4;

// And the one, three degrees, past which it is not gone to evenly but made at once, as the sun has been
// moved rather than moves.
constexpr double kMostTurn = 0.052;

// How far ahead of it the sun is made for at most, a degree.
constexpr double kMostAhead = 0.0175;

// The least part of the sun's way that is along the level, so that one overhead has one.
constexpr double kLeastLevel = 1.0e-4;


// Of a number from 0 to 1, as a half float: glm's takes ten times as long, one at a time.
std::uint16_t HalfOf(float share)
{
	constexpr float kExponents = 0x1p-112f;
	constexpr std::uint32_t kHalfAUnit = 0x1000;
	constexpr int kMantissaBits = 13;
	return static_cast<std::uint16_t>(
	    (std::bit_cast<std::uint32_t>(share * kExponents) + kHalfAUnit) >> kMantissaBits);
}


// What the map's 1 stands for: the terrain's whole height, and the furthest a shadow is thrown over it
// by a sun under 45 degrees.
float HeightRange(const Geometry::TerrainRelief &relief)
{
	return relief.highest - relief.lowest + kBelowGround;
}


float WayRange(const Geometry::TerrainRelief &relief)
{
	return static_cast<float>(
	    std::numbers::sqrt2 * relief.cell * std::hypot(relief.columns, relief.rows));
}
} // namespace


std::optional<std::uint32_t> FarHills::Step(
    const std::shared_ptr<const Geometry::TerrainRelief> &relief, const glm::dvec3 &towardsSun)
{
	const bool other = relief != m_relief;
	m_relief = relief;
	if (!m_relief)
		return std::nullopt;
	++m_since;
	if (other || glm::distance(towardsSun, m_madeFor) > kMostTurn)
	{
		m_begunAt = towardsSun;
		m_since = 0;
		Begin(towardsSun);
		Make(m_rows);
		return Show(1.0f);
	}
	const double frames = std::ceil(double(m_rows) / kRowsAFrame);
	m_share = std::min(m_share + static_cast<float>(1.0 / frames), 1.0f);
	if (!m_making && !m_whole && glm::distance(towardsSun, m_madeFor) > kLeastTurn)
	{
		// It is drawn alone when it has been made and then gone to, as many frames again.
		glm::dvec3 ahead = (towardsSun - m_begunAt) * (2.0 * frames / m_since);
		ahead *= std::min(kMostAhead / std::max(glm::length(ahead), kLeastTurn), 1.0);
		m_begunAt = towardsSun;
		m_since = 0;
		Begin(glm::normalize(towardsSun + ahead));
	}
	if (m_making && Make(kRowsAFrame))
	{
		m_making = false;
		m_whole = true;
	}
	if (!m_whole || m_share < 1.0f)
		return std::nullopt;
	return Show(0.0f);
}


std::uint32_t FarHills::Show(float share)
{
	m_making = false;
	m_whole = false;
	m_share = share;
	m_newest = 1 - m_newest;
	m_shades[m_newest] = m_anyShade;
	return m_newest;
}


void FarHills::Begin(const glm::dvec3 &towardsSun)
{
	m_madeFor = towardsSun;
	m_making = true;
	m_row = 0;
	m_anyShade = false;
	m_texels.resize(m_relief->heights.size());

	const bool alongX = std::abs(towardsSun.x) > std::abs(towardsSun.z);
	const double major = alongX ? towardsSun.x : towardsSun.z;
	const double minor = alongX ? towardsSun.z : towardsSun.x;
	const double level = std::max(std::abs(major), kLeastLevel);
	const auto across = static_cast<std::ptrdiff_t>(m_relief->columns);
	m_rows = alongX ? m_relief->columns : m_relief->rows;
	m_columns = alongX ? m_relief->rows : m_relief->columns;
	m_down = alongX ? 1 : across;
	m_along = alongX ? across : 1;
	m_first = 0;
	if (major > 0.0)
	{
		m_first = m_down * (std::ptrdiff_t{m_rows} - 1);
		m_down = -m_down;
	}
	m_lean = -minor / level;
	m_way = static_cast<float>(m_relief->cell / level);

	// Under the horizon it is taken as on it.
	m_drop = static_cast<float>(m_relief->cell * std::max(towardsSun.y, 0.0) / level);

	// The lines that cross any row between its first column and its last, and one past each.
	const double aside = m_lean * (m_rows - 1);
	m_firstLine = static_cast<std::int64_t>(std::floor(std::min(-aside, 0.0)));
	const auto last = static_cast<std::int64_t>(std::ceil(std::max(-aside, 0.0))) + m_columns;
	const auto lines = static_cast<std::size_t>(last - m_firstLine + 1);
	m_shadows.assign(lines, m_relief->lowest - kBelowGround);
	m_ways.assign(lines, 0.0f);
	m_heights.resize(m_columns);
}


void FarHills::Gather(std::uint32_t row)
{
	const float *pHeight = m_relief->heights.data() + m_first + (m_down * std::ptrdiff_t{row});
	for (std::uint32_t column = 0; column < m_columns; ++column, pHeight += m_along)
		m_heights[column] = *pHeight;
}


bool FarHills::Make(std::uint32_t rows)
{
	const float floor = m_relief->lowest - kBelowGround;
	const float perHeight = 1.0f / HeightRange(*m_relief);
	const float perWay = 1.0f / WayRange(*m_relief);
	const std::uint32_t end = std::min(m_row + rows, m_rows);
	for (; m_row < end; ++m_row)
	{
		for (std::size_t line = 0; line < m_shadows.size(); ++line)
		{
			m_shadows[line] = std::max(m_shadows[line] - m_drop, floor);
			m_ways[line] += m_way;
		}

		// The ground so many rows nearer the sun, where the lines crossed it.
		if (m_row >= kNearestHill)
		{
			const std::uint32_t row = m_row - kNearestHill;
			Gather(row);
			const double aside = m_lean * row;
			const double whole = std::floor(aside);
			const auto part = static_cast<float>(aside - whole);
			const float fallen = m_drop * kNearestHill;
			const float way = m_way * kNearestHill;
			const std::int64_t to = -static_cast<std::int64_t>(whole) - m_firstLine;
			float *const pShadows = m_shadows.data() + to;
			float *const pWays = m_ways.data() + to;
			for (std::uint32_t column = 0; column + 1 < m_columns; ++column)
			{
				const float height =
				    m_heights[column] + (m_heights[column + 1] - m_heights[column]) * part - fallen;
				pWays[column] = height > pShadows[column] ? way : pWays[column];
				pShadows[column] = std::max(height, pShadows[column]);
			}
		}

		// The row's own squares, each between two lines.
		Gather(m_row);
		const double aside = -m_lean * m_row;
		const double whole = std::floor(aside);
		const auto part = static_cast<float>(aside - whole);
		const std::int64_t from = static_cast<std::int64_t>(whole) - m_firstLine;
		const float *const pShadows = m_shadows.data() + from;
		const float *const pWays = m_ways.data() + from;
		glm::u16vec2 *pTexel = m_texels.data() + m_first + (m_down * std::ptrdiff_t{m_row});
		bool any = false;
		for (std::uint32_t column = 0; column < m_columns; ++column, pTexel += m_along)
		{
			const float shadow = pShadows[column] + (pShadows[column + 1] - pShadows[column]) * part;
			const float way = pWays[column] + (pWays[column + 1] - pWays[column]) * part;
			any |= shadow > m_heights[column];
			*pTexel = {HalfOf((shadow - floor) * perHeight), HalfOf(std::min(way * perWay, 1.0f))};
		}
		m_anyShade |= any;
	}
	return m_row == m_rows;
}


std::array<glm::vec4, 2> FarHills::Placed(
    const glm::dvec3 &origin, const glm::dvec3 &camera, double reach) const
{
	if (!m_relief || !(m_shades[m_newest] || (m_share < 1.0f && m_shades[1 - m_newest])))
		return {};
	const glm::dvec3 least =
	    origin + glm::dvec3{m_relief->start.x, m_relief->lowest - kBelowGround, m_relief->start.y} -
	    camera;
	const glm::dvec3 most = least + glm::dvec3{
	                                    m_relief->columns * m_relief->cell, HeightRange(*m_relief),
	                                    m_relief->rows * m_relief->cell};
	if (glm::length(glm::max(glm::abs(least), glm::abs(most))) < reach * double{Glsl::kFarHillsFrom})
		return {};
	return {
	    glm::vec4{
	        glm::vec3{least}, 1.0f / static_cast<float>(m_relief->cell * Geometry::kMostReliefSide)},
	    glm::vec4{HeightRange(*m_relief), WayRange(*m_relief), static_cast<float>(m_newest), m_share}};
}
} // namespace Jettison::Render
