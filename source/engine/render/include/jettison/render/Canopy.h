#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

#include <glm/glm.hpp>
#include <glm/gtc/type_precision.hpp>

namespace Jettison::Render
{
// canopy.glsl's.
inline constexpr std::size_t kCanopyLevels = 2;
inline constexpr std::uint32_t kCanopySide = 256;

// A tree's leaves as the light under it has them, in metres: the middle of them, one side's area of
// them all, half the height they spread over, how far from the middle they reach on the level, and how
// high over the tree's foot they go. No area is no tree.
struct CanopyTree
{
	glm::vec3 middle{0.0f};
	float area{0.0f};
	float half{0.0f};
	float reach{0.0f};
	float top{0.0f};

	friend bool operator==(const CanopyTree &, const CanopyTree &) = default;
};

// Of a tree's triangles, its foot at the origin: its wood is counted with its leaves.
CanopyTree MeasureCanopy(std::span<const glm::vec3> corners);

// The same tree placed.
CanopyTree Placed(const CanopyTree &tree, const glm::mat4 &transform, float scale);

// How much leaf stands over each place about the camera, and between what heights, by which all that is
// lit there is lit (docs/rendering.md, "Light under trees"): on a square of fine texels and a broad one
// of coarse, drawn of the trees that stand as each frame has them, and drawn again only once they or
// the squares have changed.
class Canopy
{
  public:
	// The trees in render space, about a camera: those that stand still first, nothing where they are
	// what the last call had, which may be only while the squares stay (Stays). Returns whether what
	// Texels gives has changed.
	bool Draw(
	    const glm::dvec3 &camera, std::span<const CanopyTree> trees,
	    std::optional<std::span<const CanopyTree>> still = std::span<const CanopyTree>{});

	// Whether the squares are about the middle they would have for the camera.
	bool Stays(const glm::dvec3 &camera) const;

	bool Empty() const
	{
		return m_trees.empty() && m_still.empty();
	}

	// Half floats, a square after the other, a row of x at a time by z: canopy.glsl's LeavesAbove.
	std::span<const std::byte> Texels() const
	{
		return std::as_bytes(std::span{m_texels});
	}

	// Each square's corner in render space, and one over its side.
	std::array<glm::vec4, kCanopyLevels> Squares(const glm::dvec3 &camera) const;

	// The leaves that stand over the camera, square metres over a square metre.
	float Over(const glm::dvec3 &camera) const;

	// How far off a place the leaves beside it are looked up, by how high the trees are.
	float Beside() const
	{
		return m_beside;
	}

  private:
	// The middle of every square, a whole number of the coarsest texels.
	glm::dvec3 m_middle{0.0};
	std::vector<CanopyTree> m_still;
	std::vector<CanopyTree> m_trees;
	std::vector<glm::u16vec4> m_texels;
	float m_beside{0.0f};
};
} // namespace Jettison::Render
