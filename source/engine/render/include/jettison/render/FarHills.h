#pragma once

#include <glm/ext/vector_uint2_sized.hpp>
#include <glm/vec3.hpp>
#include <glm/vec4.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <vector>

#include <jettison/geometry/Terrain.h>

namespace Jettison::Render
{
// The shadows a terrain's hills throw further than the sun's other shadows reach (docs/rendering.md,
// "Shadows of far hills"): over each square of its relief, the height below which it is in shadow and
// how far off the hill is that throws it. It is made of lines away from the sun, each holding the
// highest shadow it has met so far, a few rows of squares a frame as the sun moves. What is drawn goes
// evenly from the last whole one to the next, made for where the sun will be by then.
class FarHills
{
  public:
	// The two that are drawn between.
	static constexpr std::uint32_t kLayers = 2;

	// A frame's share of the work, for the terrain there is, null for none. Returns the layer that
	// Texels is to be copied to before this frame is drawn, none where there is nothing new.
	std::optional<std::uint32_t> Step(
	    const std::shared_ptr<const Geometry::TerrainRelief> &relief, const glm::dvec3 &towardsSun);

	// Half floats, a row of the relief after another: far_hills_map.glsl's.
	std::span<const std::byte> Texels() const
	{
		return std::as_bytes(std::span{m_texels});
	}

	// Null before the first Step with a terrain, and after one without.
	const Geometry::TerrainRelief *Relief() const
	{
		return m_relief.get();
	}

	// FrameUBO::farHills for a terrain there and a camera whose other shadows reach so far, in metres:
	// noughts where no hill throws a shadow, or all of the terrain is within that reach.
	std::array<glm::vec4, 2> Placed(
	    const glm::dvec3 &origin, const glm::dvec3 &camera, double reach) const;

  private:
	void Begin(const glm::dvec3 &towardsSun);

	// The next rows, so many at most. Returns whether that was the last of them.
	bool Make(std::uint32_t rows);

	// The relief's heights of a row away from the sun, by the lines that cross it: into m_heights.
	void Gather(std::uint32_t row);

	std::uint32_t Show(float share);

	std::shared_ptr<const Geometry::TerrainRelief> m_relief;
	std::vector<glm::u16vec2> m_texels;

	// What is drawn.
	std::uint32_t m_newest{0};
	float m_share{1.0f};
	std::array<bool, kLayers> m_shades{};

	// The sun the last one begun was made for, and where it was and how many frames ago that was.
	glm::dvec3 m_madeFor{0.0};
	glm::dvec3 m_begunAt{0.0};
	std::uint32_t m_since{0};

	// The one being made: the rows done, and whether it waits, whole, to be drawn.
	bool m_making{false};
	bool m_whole{false};
	std::uint32_t m_row{0};
	bool m_anyShade{false};

	// How it goes over the relief: the rows are across the axis the sun is more along, the first the
	// one nearest it. Texels from a row to the next and along one, and the first's first.
	std::uint32_t m_rows{0};
	std::uint32_t m_columns{0};
	std::ptrdiff_t m_down{0};
	std::ptrdiff_t m_along{0};
	std::ptrdiff_t m_first{0};

	// From a row to the next: the columns a line goes sideways, at most one, the metres its shadow
	// falls and those its light has come.
	double m_lean{0.0};
	float m_drop{0.0f};
	float m_way{0.0f};

	// The lines, the first by its column in the first row: the height of each one's shadow and how far
	// off its hill is.
	std::int64_t m_firstLine{0};
	std::vector<float> m_shadows;
	std::vector<float> m_ways;
	std::vector<float> m_heights;
};
} // namespace Jettison::Render
