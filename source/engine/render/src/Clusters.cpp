#include <jettison/render/Clusters.h>

#include <algorithm>
#include <cmath>
#include <format>
#include <limits>
#include <vector>

#include <jettison/scene/Components.h>

namespace Jettison::Render
{
// The shaders' own source, as C++: clusters.glsl is written in the subset of GLSL that GLM accepts.
namespace Glsl
{
using namespace glm;
#include "clusters.glsl"
#include "light_shapes.glsl"
} // namespace Glsl

static_assert(Glsl::kClusterTilesX == kClusterTilesX);
static_assert(Glsl::kClusterTilesY == kClusterTilesY);
static_assert(Glsl::kClusterSlices == kClusterSlices);
static_assert(Glsl::kClusterCount == kClusterCount);
static_assert(Glsl::kClusterGroupSize == kClusterGroupSize);
static_assert(Glsl::kClusterAllLights == kClusterAllLights);

namespace
{
// The rounding allowance, as a share of the largest distance a test involves, and its floor. The
// GPU's pow and log are allowed a few ulps times the size of their argument, which at 24 slices is
// a few millionths of a slice's depth; ten times that leaves room for the transforms around them.
constexpr float kRelativeTolerance = 1.0e-5f;
constexpr float kAbsoluteTolerance = 1.0e-4f;

// The space between floats just under one, where a narrow cone's cosines are.
constexpr float kCosineStep = std::numeric_limits<float>::epsilon() / 2.0f;


std::string DescribeCluster(std::uint32_t cluster)
{
	return std::format(
	    "cluster {} (tile {}, {}, slice {})", cluster, cluster % kClusterTilesX,
	    (cluster / kClusterTilesX) % kClusterTilesY, cluster / (kClusterTilesX * kClusterTilesY));
}


Glsl::ClusterBounds ToGlsl(const ClusterBox &box)
{
	Glsl::ClusterBounds bounds;
	bounds.minimum = box.minimum;
	bounds.maximum = box.maximum;
	return bounds;
}
} // namespace


glm::vec2 ClusterTileSize(glm::vec2 viewport)
{
	return Glsl::ClusterTileSize(viewport);
}


float ClusterSliceDepth(std::uint32_t slice, float nearPlane, float range)
{
	return Glsl::ClusterSliceDepth(slice, nearPlane, range);
}


std::uint32_t ClusterSlice(float depth, float nearPlane, float range)
{
	return Glsl::ClusterSlice(depth, nearPlane, range);
}


std::uint32_t ClusterAt(glm::vec2 pixel, float depth, const ClusterView &view)
{
	return Glsl::ClusterAt(pixel, depth, ClusterTileSize(view.viewport), view.nearPlane, view.range);
}


ClusterBox ClusterBoundsOf(std::uint32_t cluster, const ClusterView &view)
{
	const Glsl::ClusterBounds bounds = Glsl::ClusterBoundsOf(
	    cluster, view.viewport, ClusterTileSize(view.viewport), view.projectionScale, view.nearPlane,
	    view.range);
	return {bounds.minimum, bounds.maximum};
}


bool LightReachesCluster(
    const GpuLight &light, const glm::mat3 &view, const ClusterBox &bounds, float margin)
{
	// As cluster_lights.comp does it: the view matrix's rotation takes render space to view space.
	return Glsl::LightReachesCluster(
	    view * glm::vec3{light.positionRange}, light.positionRange.w,
	    Glsl::LightIsSpot(light.directionType.w), view * glm::vec3{light.directionType}, light.cone.z,
	    light.cone.w, ToGlsl(bounds), margin);
}


bool BeyondClusters(
    const glm::dvec3 &relative, double range, const glm::dvec3 &forward, double clusterRange)
{
	return glm::dot(relative, forward) - range > clusterRange;
}


float RangeAttenuation(float distanceSquared, float range)
{
	return Glsl::RangeAttenuation(distanceSquared, range);
}


float SpotAttenuation(const GpuLight &light, const glm::vec3 &lightToSurface)
{
	return Glsl::SpotAttenuation(glm::vec3{light.directionType}, lightToSurface, light.cone);
}


namespace
{
// The shape's sides, for a light that has one.
void PackShape(const Scene::LightComponent &light, bool fineBalls, GpuLight &packed)
{
	std::uint32_t shape = fineBalls ? Glsl::kShapeBall : Glsl::kShapeEverydayBall;
	glm::vec2 half{0.0f, light.size * 0.5f};
	if (light.shape == Scene::LightShape::Tube)
	{
		shape = Glsl::kShapeTube;
		half.x = light.length * 0.5f;
	}
	else if (light.shape == Scene::LightShape::Panel)
	{
		shape = Glsl::kShapePanel;
		half = glm::vec2{light.length, light.width} * 0.5f;
	}
	packed.directionType.w += static_cast<float>(shape) * Glsl::kLightShapeStep;
	packed.along.w = half.x;
	packed.lamp.z = half.y;

	// A shadow's edge is blurred alike all round, so by the disc nearly as large as the shape.
	if (light.castsShadows && light.shape != Scene::LightShape::Ball)
		packed.lamp.x = std::sqrt(half.x * half.y);
}
} // namespace


GpuLight PackLight(
    const Scene::LightComponent &light, const glm::vec3 &renderPosition, const glm::vec3 &direction,
    const glm::vec3 &along, bool fineBalls)
{
	GpuLight packed;
	packed.positionRange = glm::vec4{renderPosition, light.range};
	packed.colorCandelas = glm::vec4{light.color, light.lumens / Scene::LightSolidAngle(light)};
	const float casts = light.castsShadows ? Glsl::kLightCasts : 0.0f;
	const float inHaze = std::clamp(light.haze, 0.0f, Scene::kMostInHaze) / Glsl::kLightMostInHaze;
	packed.directionType.w = Glsl::kLightPoint + casts + ((1.0f - inHaze) * Glsl::kLightOutOfHaze);
	packed.lamp.x = light.castsShadows ? light.size * 0.5f : 0.0f;
	if (light.shape || !light.profile.empty() || !light.pattern.empty())
	{
		packed.directionType = glm::vec4{direction, packed.directionType.w};
		packed.along = glm::vec4{along, 0.0f};
	}
	if (light.shape)
		PackShape(light, fineBalls, packed);
	if (light.type != Scene::LightType::Spot)
		return packed;

	// KHR_lights_punctual's falloff, on the cosine past the outer angle's: taken before it is scaled,
	// as a narrow cone's scale on the whole cosine leaves no digits of the difference. Angles whose
	// cosines round to one are a hard edge, full at that cosine and dark a rounding short of it.
	const float cosOuter = std::cos(light.outerConeAngle);
	const float falloff = std::cos(light.innerConeAngle) - cosOuter;
	packed.directionType = glm::vec4{direction, packed.directionType.w + Glsl::kLightSpot};
	packed.cone = glm::vec4{
	    1.0f / (falloff > 0.0f ? falloff : kCosineStep), falloff > 0.0f ? 0.0f : 1.0f, cosOuter,
	    std::sin(light.outerConeAngle)};
	return packed;
}


ClusterCheck CheckClusterAssignment(
    const ClusterView &view, const glm::mat3 &viewMatrix, std::span<const GpuLight> lights,
    std::span<const glm::uvec2> grid, std::span<const std::uint32_t> indices, std::uint32_t reserved)
{
	ClusterCheck check;
	if (grid.size() < kClusterCount)
	{
		check.mismatch = std::format("the grid has {} clusters, not {}", grid.size(), kClusterCount);
		return check;
	}

	// Which clusters found no room is the order the atomic adds chose: each shades with every light, so
	// has none listed to compare.
	check.overflowed = reserved > indices.size();

	std::vector<std::uint8_t> listed(lights.size());
	for (std::uint32_t cluster = 0; cluster < kClusterCount; ++cluster)
	{
		const glm::uvec2 entry = grid[cluster];
		if (entry.y == kClusterAllLights)
		{
			++check.litClusters;
			check.mostLights = static_cast<std::uint32_t>(lights.size());
			if (!check.overflowed && check.mismatch.empty())
				check.mismatch = std::format(
				    "{} shades with every light, though the index list had room",
				    DescribeCluster(cluster));
			continue;
		}
		check.entries += entry.y;
		check.mostLights = std::max(check.mostLights, entry.y);
		if (entry.y != 0)
			++check.litClusters;
		if (!check.mismatch.empty())
			continue;
		const std::size_t held = std::min<std::size_t>(reserved, indices.size());
		if (entry.x > held || entry.y > held - entry.x)
		{
			check.mismatch = std::format(
			    "{} lists entries {} to {}, past the {} reserved", DescribeCluster(cluster), entry.x,
			    entry.x + entry.y, held);
			continue;
		}

		std::ranges::fill(listed, std::uint8_t{0});
		for (std::uint32_t entryIndex = entry.x; entryIndex < entry.x + entry.y; ++entryIndex)
		{
			const std::uint32_t light = indices[entryIndex];
			if (light >= lights.size() || listed[light] != 0)
			{
				check.mismatch = std::format(
				    "{} lists light {} {}", DescribeCluster(cluster), light,
				    light >= lights.size() ? "of a list that is shorter" : "twice");
				break;
			}
			listed[light] = 1;
		}
		if (!check.mismatch.empty())
			continue;

		const ClusterBox bounds = ClusterBoundsOf(cluster, view);
		const glm::vec3 extent = glm::max(glm::abs(bounds.minimum), glm::abs(bounds.maximum));
		const float boxReach = std::max({extent.x, extent.y, extent.z});
		for (std::uint32_t light = 0; light < lights.size(); ++light)
		{
			const GpuLight &candidate = lights[light];
			const float margin = kRelativeTolerance * (glm::length(glm::vec3{candidate.positionRange}) +
			                                           candidate.positionRange.w + boxReach) +
			                     kAbsoluteTolerance;
			if (listed[light] != 0 && !LightReachesCluster(candidate, viewMatrix, bounds, margin))
				check.mismatch = std::format(
				    "{} lists light {}, which does not reach it", DescribeCluster(cluster), light);
			else if (listed[light] == 0 && LightReachesCluster(candidate, viewMatrix, bounds, -margin))
				check.mismatch = std::format(
				    "{} does not list light {}, which reaches it", DescribeCluster(cluster), light);
			if (!check.mismatch.empty())
				break;
		}
	}
	return check;
}
} // namespace Jettison::Render
