#pragma once

#include <glm/glm.hpp>

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include <jettison/math/Bounds.h>
#include <jettison/render/Mesh.h>

namespace Jettison::Render
{
// How far from the camera an instance is traced against, in metres, by the nearest point of its bounds:
// past it an instance casts no ray-traced shadow and shows in no reflection. A best guess until the
// effects that trace are tuned (docs/rendering.md, "Ray tracing").
inline constexpr double kRayTracingRange = 2000.0;

// A model rays are traced against, as the geometry budget sees it, its levels counted from the
// coarsest.
struct RayModelUse
{
	// What tracing its nth coarsest level takes, at n - 1: its bottom-level structure and the level's
	// own buffers, which a hit reads, past the coarsest's.
	std::vector<std::uint64_t> bytes;

	// The level its cook chose for rays, so counted; at least 1.
	std::uint32_t wanted{1};
};

// The level each model is traced at, counted from its coarsest, for all of them to take at most room
// bytes: each its wanted one where they fit, and past that the model that takes the most drops to its
// next coarser one, the first of two that take as much, until they fit or each is at its coarsest
// (docs/rendering.md, "The geometry budget").
std::vector<std::uint32_t> PlanRayLevels(std::span<const RayModelUse> models, std::uint64_t room);

// A draw that could be traced against: how far it is, the structure it shares with others, by a number
// of the caller's, the bytes the structure takes, which its first draw brings, and how many instances
// it is traced as.
struct RayCandidate
{
	std::uint32_t draw{0};
	double distance{0.0};
	std::uint32_t structure{0};
	std::uint64_t bytes{0};
	std::uint32_t instances{1};
};

// The candidates, given in draw order, that stay in the top-level structure, in that order: the
// nearest, the first of two as near, while their structures and instanceBytes each take at most room
// bytes and there are at most mostInstances instances of them. So the farthest leave first.
std::vector<RayCandidate> PlanRayInstances(
    std::vector<RayCandidate> candidates, std::uint64_t room, std::uint64_t instanceBytes,
    std::uint64_t mostInstances);

// How far what rays hit of an instance may stray from what is drawn of it, in metres, for a model of
// these levels drawn at one and traced at another, by the largest scale of its transform: what each
// strays from the finest, together. None where the two are the same triangles. For one drawn by a cut
// of its meshlets, which is no level, what the traced level alone strays, the cut straying by pixels.
float RayStray(
    std::span<const ModelLod> levels, std::optional<std::uint32_t> drawn, std::uint32_t traced,
    float largestScale);

// Whether a body, which rays test as the sphere it is and not in the structure, may stand between the
// sun and anything within a range of the camera, which is the origin; towardsSun is unit length, or
// zero for whether the body reaches into the range, where it may stand before a local light.
bool MayShade(const Math::DSphere &body, const glm::dvec3 &towardsSun, double range);

// What the ray check has found over a run (RendererOptions::rayCheck): the frames compared, the pixels
// traced, those whose ray hit anything, and those whose surface the depth prepass and a ray both drew
// from the same triangles and agreed on; the bottom-level structures built for deformed draws and those
// refitted; and the pixels that did not agree, with what was wrong at the first.
struct RayCheckTotals
{
	std::uint64_t frames{0};
	std::uint64_t pixels{0};
	std::uint64_t hits{0};
	std::uint64_t agreed{0};
	std::uint64_t builds{0};
	std::uint64_t refits{0};
	std::uint64_t failures{0};
	std::string firstFailure;
};
} // namespace Jettison::Render
