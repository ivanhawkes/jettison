#include <jettison/render/Canopy.h>

#include <algorithm>
#include <cmath>
#include <numbers>

#include <glm/gtc/packing.hpp>

namespace Jettison::Render
{
// The shaders' own source, as C++.
namespace Glsl
{
using namespace glm;
#include "canopy.glsl"
} // namespace Glsl

static_assert(Glsl::kCanopyLevels == kCanopyLevels);
static_assert(Glsl::kCanopySide == kCanopySide);

namespace
{
// A texel of the finest square, in metres: a few of them to a crown, whose edge is soft.
constexpr double kFinestTexel = 2.0;
constexpr double kCoarsestTexel = kFinestTexel * Glsl::kCanopyCoarser;

// The least texels a tree's leaves reach from their middle, or it would fall between them.
constexpr float kLeastReach = 1.5f;

// Where a tree is, in parts of a metre: its place comes to a frame as metres from a camera that moves,
// and rounded to these it is the same from one to the next.
constexpr float kPlaces = 32.0f;

// How far off light from about the zenith has come from for each metre down to the ground, so a crown
// dims more than what is straight under it.
constexpr double kZenithSlant = 0.6;

// How far off a place its sides are looked up, for the height trees go up to: light that slants in to
// the ground 21 degrees over the horizon, the mean of what does not come from about the zenith, is
// halfway through their leaves there.
constexpr double kBesideHeights = 1.4;


double Texel(std::size_t level)
{
	return level == 0 ? kFinestTexel : kCoarsestTexel;
}


double Side(std::size_t level)
{
	return Texel(level) * kCanopySide;
}


glm::dvec3 MiddleOf(const glm::dvec3 &camera)
{
	return glm::round(camera / kCoarsestTexel) * kCoarsestTexel;
}


// The tree's leaves over the texels of one square, densest in their middle, the whole of its area.
void Lay(const CanopyTree &tree, std::size_t level, std::span<glm::vec3> square)
{
	const auto texel = static_cast<float>(Texel(level));
	const auto half = static_cast<float>(Side(level)) / 2.0f;
	const glm::vec2 at = (glm::vec2{tree.middle.x, tree.middle.z} + half) / texel - 0.5f;
	const float reach = std::max(tree.reach / texel, kLeastReach);
	const glm::ivec2 from = glm::max(glm::ivec2{glm::ceil(at - reach)}, 0);
	const glm::ivec2 to = glm::min(glm::ivec2{glm::floor(at + reach)}, int{kCanopySide} - 1);
	const auto thickness = [&](int x, int z)
	{
		const glm::vec2 off = (glm::vec2{x, z} - at) / reach;
		const float rest = std::max(1.0f - glm::dot(off, off), 0.0f);
		return rest * rest;
	};

	// Over all it reaches, those past the square's edge too.
	float whole = 0.0f;
	for (int z = static_cast<int>(std::ceil(at.y - reach)); z <= static_cast<int>(at.y + reach); ++z)
		for (int x = static_cast<int>(std::ceil(at.x - reach)); x <= static_cast<int>(at.x + reach);
		     ++x)
			whole += thickness(x, z);
	if (whole <= 0.0f)
		return;
	const float leaves = tree.area / (texel * texel * whole);
	const glm::vec3 heights{1.0f, tree.middle.y + tree.half, tree.middle.y - tree.half};
	for (int z = from.y; z <= to.y; ++z)
		for (int x = from.x; x <= to.x; ++x)
			square[(static_cast<std::size_t>(z) * kCanopySide) + static_cast<std::size_t>(x)] +=
			    heights * (leaves * thickness(x, z));
}
} // namespace


CanopyTree MeasureCanopy(std::span<const glm::vec3> corners)
{
	double area = 0.0;
	glm::dvec3 middle{0.0};
	glm::dvec3 squares{0.0};
	for (std::size_t corner = 0; corner + 2 < corners.size(); corner += 3)
	{
		const glm::dvec3 first{corners[corner]};
		const glm::dvec3 second{corners[corner + 1]};
		const glm::dvec3 third{corners[corner + 2]};
		const double size = glm::length(glm::cross(second - first, third - first)) / 2.0;
		const glm::dvec3 at = (first + second + third) / 3.0;
		area += size;
		middle += at * size;
		squares += at * at * size;
	}
	CanopyTree tree;
	if (area <= 0.0)
		return tree;
	middle /= area;

	// The leaves are taken as even over a height, and on the level as (1 - r^2)^2 of what they reach,
	// whose spread is an eighth of its square along each axis.
	const glm::dvec3 spread = glm::max(squares / area - middle * middle, 0.0);
	tree.middle = middle;
	tree.area = static_cast<float>(area);
	tree.half = static_cast<float>(std::numbers::sqrt3 * std::sqrt(spread.y));
	const double slant = kZenithSlant * std::max(middle.y, 0.0);
	tree.reach = static_cast<float>(std::sqrt(4.0 * (spread.x + spread.z + slant * slant)));
	tree.top = tree.middle.y + tree.half;
	return tree;
}


CanopyTree Placed(const CanopyTree &tree, const glm::mat4 &transform, float scale)
{
	return {
	    glm::vec3{transform * glm::vec4{tree.middle, 1.0f}}, tree.area * scale * scale,
	    tree.half * scale, tree.reach * scale, tree.top * scale};
}


bool Canopy::Stays(const glm::dvec3 &camera) const
{
	return MiddleOf(camera) == m_middle;
}


bool Canopy::Draw(
    const glm::dvec3 &camera, std::span<const CanopyTree> trees,
    std::optional<std::span<const CanopyTree>> still)
{
	const glm::dvec3 middle = MiddleOf(camera);
	const glm::vec3 fromMiddle{camera - middle};
	const auto edge = static_cast<float>(Side(kCanopyLevels - 1)) / 2.0f;
	const auto standing = [&](std::span<const CanopyTree> given)
	{
		std::vector<CanopyTree> stand;
		stand.reserve(given.size());
		for (CanopyTree tree : given)
		{
			tree.middle = glm::round((tree.middle + fromMiddle) * kPlaces) / kPlaces;
			if (tree.area > 0.0f && std::max(std::abs(tree.middle.x), std::abs(tree.middle.z)) < edge)
				stand.push_back(tree);
		}
		return stand;
	};
	std::vector<CanopyTree> stand = standing(trees);
	std::optional<std::vector<CanopyTree>> stillStand;
	if (still)
		stillStand = standing(*still);
	const bool none = stand.empty() && (stillStand ? *stillStand : m_still).empty();
	const bool same =
	    stand == m_trees && (!stillStand || *stillStand == m_still) && (middle == m_middle || none);
	m_middle = middle;
	if (same)
		return false;
	m_trees = std::move(stand);
	if (stillStand)
		m_still = std::move(*stillStand);

	// shortcut: all of it at once, 0.9 ms for a thousand trees and 5 for ten thousand, each 16 m the
	// camera goes; the worker pool's once a game has woods so large.
	std::vector<glm::vec3> squares(
	    kCanopyLevels * std::size_t{kCanopySide} * kCanopySide, glm::vec3{0.0f});
	double area = 0.0;
	double tops = 0.0;
	for (const std::vector<CanopyTree> *pTrees : {&m_still, &m_trees})
		for (const CanopyTree &tree : *pTrees)
		{
			for (std::size_t level = 0; level < kCanopyLevels; ++level)
				Lay(tree, level,
				    std::span{squares}.subspan(
				        level * kCanopySide * kCanopySide, std::size_t{kCanopySide} * kCanopySide));
			area += double{tree.area};
			tops += double{tree.top} * double{tree.area};
		}
	m_beside = area > 0.0 ? static_cast<float>(kBesideHeights * tops / area) : 0.0f;
	m_texels.assign(squares.size(), glm::u16vec4{0});
	for (std::size_t texel = 0; texel < squares.size(); ++texel)
		if (squares[texel].x > 0.0f)
			m_texels[texel] = glm::packHalf(glm::vec4{squares[texel], 0.0f});
	return true;
}


std::array<glm::vec4, kCanopyLevels> Canopy::Squares(const glm::dvec3 &camera) const
{
	std::array<glm::vec4, kCanopyLevels> squares{};
	if (Empty())
		return squares;
	for (std::size_t level = 0; level < kCanopyLevels; ++level)
	{
		const double half = Side(level) / 2.0;
		squares.at(level) = glm::vec4{
		    glm::vec3{m_middle - glm::dvec3{half, 0.0, half} - camera},
		    static_cast<float>(1.0 / Side(level))};
	}
	return squares;
}


float Canopy::Over(const glm::dvec3 &camera) const
{
	if (Empty())
		return 0.0f;

	// The camera is always within the finest square's middle.
	const glm::dvec2 at =
	    (glm::dvec2{camera.x - m_middle.x, camera.z - m_middle.z} + Side(0) / 2.0) / Texel(0) - 0.5;
	const glm::dvec2 from = glm::floor(at);
	const glm::vec2 share{at - from};
	const auto texel = [&](std::size_t x, std::size_t z)
	{
		return glm::vec3{glm::unpackHalf(
		    m_texels
		        [((static_cast<std::size_t>(from.y) + z) * kCanopySide) +
		         static_cast<std::size_t>(from.x) + x])};
	};
	return Glsl::LeavesAbove(
	    glm::mix(
	        glm::mix(texel(0, 0), texel(1, 0), share.x), glm::mix(texel(0, 1), texel(1, 1), share.x),
	        share.y),
	    static_cast<float>(camera.y - m_middle.y));
}
} // namespace Jettison::Render
