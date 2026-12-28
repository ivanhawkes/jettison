#pragma once

#include <glm/glm.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace Jettison::Resource
{
class ResourceManager;
}

namespace Jettison::Animation
{
// A character's clips at points of its locomotion velocity (docs/characters.md, "Blend spaces"), which
// a player plays blended by where the velocity is among them, its clips kept in step on their sync
// markers (Playback.h). A file at animations/<name>.blendspace.yaml:
//
//   version: 1
//   axes: [speed]                # one or two of speed, x, y and z: the velocity's length, or its
//   samples:                     # parts on the model's axes (forward is +Z, left +X)
//     - {clip: Idle, at: [0]}
//     - {clip: Walk, at: [1.2]}  # a clip at its own velocity, as the cook found it, so the blend's
//     - {clip: Run, at: [3.5]}   # rate stays near one
//
// One axis blends the two samples either side of the point, linearly; two blend the three corners
// of the Delaunay triangle the point is in, by its barycentric weights. A point past the samples is
// taken to the nearest of them along the line, or to the nearest point on their boundary.
inline constexpr std::uint32_t kBlendSpaceVersion = 1;

// The most samples a file may have: a gait's handful, and a bound on the triangulation, which tries
// every triangle against every sample (32 samples, a million tests, a few milliseconds at load).
inline constexpr std::size_t kMostBlendSamples = 32;

enum class BlendAxis
{
	Speed,
	X,
	Y,
	Z
};

struct BlendSample
{
	std::string clip;

	// Its point, in the first coordinate for one axis.
	glm::vec2 at{0.0f};
};

struct BlendSpace
{
	std::vector<BlendAxis> axes;

	// In the file's order, which settles a tie in weight.
	std::vector<BlendSample> samples;

	// For two axes: the triangles, by their samples' places, each corner in rising order, and the
	// boundary's edges, each in one triangle alone, made as the file is read.
	std::vector<std::array<std::size_t, 3>> triangles;
	std::vector<std::pair<std::size_t, std::size_t>> boundary;
};

// The axis of that name, speed, x, y or z, or none.
std::optional<BlendAxis> FindBlendAxis(std::string_view name);

// How far along the axis a velocity is, in metres a second on the model's axes.
float AlongAxis(BlendAxis axis, const glm::vec3 &velocity);

// The space's point for a velocity in metres a second on the model's axes.
glm::vec2 BlendPoint(const BlendSpace &space, const glm::vec3 &velocity);

// Each sample's weight at the point, in the samples' order, summing to one, at most two (one axis)
// or three (two) of them above 0. The same point gives the same weights every run.
void BlendWeights(const BlendSpace &space, glm::vec2 point, std::vector<float> &weights);

// The file's space, checked: one or two axes, each named once; for each sample a clip and a point of
// a finite number for each axis, no two at one point; at least two samples, three for two axes, and
// no more than kMostBlendSamples; two axes' samples not all on one line. Throws
// Serialise::FormatError naming the file.
BlendSpace ReadBlendSpace(std::string_view text, std::string_view name);

// Registers the loader of Animation::BlendSpace, from its virtual path, with the resource manager, as a
// clip file's is (RegisterClipFileLoader). Once per manager.
void RegisterBlendSpaceLoader(Resource::ResourceManager &resources);
} // namespace Jettison::Animation
