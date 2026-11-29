#pragma once

#include <glm/glm.hpp>

#include <cstddef>
#include <string>
#include <vector>

namespace Jettison::Animation
{
struct RotationAnimationComponent
{
	glm::vec3 rotationAxis{0.0f, 1.0f, 0.0f};
	float rotationSpeed{0.785398163f};

	// The phase of the rotation, owned by the frame loop and not written to the scene file. The
	// world transform adds it to the authored rotation, which therefore stays authored: a rotation
	// accumulated in TransformComponent is authored state that the running engine overwrites, and
	// a scene saved from a running engine records where the animation had got to.
	float angle{0.0f};
};

// One mesh node of a rig, as its clip posed it this frame (Animation::Rig::EvaluatePose).
struct MeshPose
{
	// The glTF mesh the node draws, by its index in the model file.
	std::size_t mesh{};

	// The node in the model's space, which places the mesh within its file.
	glm::mat4 transform{1.0f};

	// A matrix for each of its skin's joints, relative to the node; none for a mesh without a skin.
	std::vector<glm::mat4> jointMatrices;
};

// The pose a rig's clip player produced this frame, a pose for each of the rig's mesh nodes in the
// rig's order, for the renderer's draws and its joint palette.
struct SkeletonComponent
{
	std::vector<MeshPose> meshes;
};

struct AnimationPlayerComponent
{
	std::string clipName;

	// The phase of the clip, owned by the frame loop and not written to the scene file.
	float time{0.0f};
	float playbackSpeed{1.0f};
	bool looping{true};
	bool playing{true};
};
} // namespace Jettison::Animation
