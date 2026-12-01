#pragma once

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace Jettison::Animation
{
// One node of a rig's hierarchy, at rest or as a pose has it. parent is an index into Rig::nodes, or
// -1 for a root.
struct RigNode
{
	int parent{-1};
	glm::vec3 translation{0.0f};
	glm::quat rotation{1.0f, 0.0f, 0.0f, 0.0f};
	glm::vec3 scale{1.0f};
};

// A rig's local pose (docs/characters.md, "Poses, cross-fades and layers"): each node's transform, in
// the order of Rig::nodes, and each mesh node's shape weights, in the order of Rig::meshes. Each value
// has a cover, how much of it the pose's clips move, from 0 (the rest's, held) to 1, so a layer moves
// only what its clip moves and a blend of a clip that moves a node with one that does not leaves it
// partly to the layer below.
struct Pose
{
	std::vector<RigNode> nodes;
	std::vector<float> nodeCover;
	std::vector<std::vector<float>> weights;
	std::vector<std::vector<float>> weightCover;
};

// A pose in a blend, at a weight not below 0, and its place in the list it comes from (a fade's: what
// it fades from first), unique within the blend, which settles an exact tie in weight.
struct WeightedPose
{
	const Pose *pPose{nullptr};
	float weight{};
	std::size_t place{};
};

// The poses' weighted sum, normalised, into out, every pose of one rig. Each value is summed at its
// pose's weight times its cover; a rotation is turned into the hemisphere of the rotation weighed
// heaviest there before it is summed, then normalised. The poses are summed from the heaviest, an
// exact tie in the order of place, so the result is the same to the bit whatever order they are
// given in. Where no pose covers a value, it is the heaviest pose's, with a cover of 0; out's cover is
// the poses' covers by their normalised weights. Not with an empty list, nor out among the poses.
void BlendPoses(std::span<const WeightedPose> poses, Pose &out);

// The layer laid over below at weight, from 0 to 1, on the nodes the mask holds (Rig::JointMask), on
// every node for an empty mask, and on the shapes shapeMask holds, for each mesh node (Rig::ShapeMask),
// on every shape for an empty one: each value moved towards the layer's by weight times the layer's
// cover, so what the layer's clips do not move stays as below has it.
void ApplyLayer(
    const Pose &layer, float weight, std::span<const std::uint8_t> mask,
    std::span<const std::vector<std::uint8_t>> shapeMask, Pose &below);
} // namespace Jettison::Animation
