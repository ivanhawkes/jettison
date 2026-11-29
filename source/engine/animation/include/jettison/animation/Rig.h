#pragma once

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include <cstddef>
#include <string_view>
#include <vector>

#include <jettison/animation/Clip.h>
#include <jettison/animation/Components.h>

namespace Jettison::Animation
{
// One node of a rig's hierarchy in its rest pose. parent is an index into Rig::nodes, or -1 for a
// root.
struct RigNode
{
	int parent{-1};
	glm::vec3 translation{0.0f};
	glm::quat rotation{1.0f, 0.0f, 0.0f, 0.0f};
	glm::vec3 scale{1.0f};
};

struct SkinJoint
{
	std::size_t nodeIndex{};
	glm::mat4 inverseBindMatrix{1.0f};
};

// A node that draws a mesh: the glTF mesh, by its index in the file, and the joints of its skin, none
// when the node's transform alone places the mesh.
struct RigMesh
{
	std::size_t nodeIndex{};
	std::size_t meshIndex{};
	std::vector<SkinJoint> joints;
};

// A mechanical rig: a node hierarchy, its mesh nodes with the joints of each one's skin bound to it,
// and the clips that move it, apart from the renderer so that sampling a clip needs no device. The
// model loader fills it in from glTF; nothing in it knows the file format. Its clips are sampled as a
// clip file's are (Clip.h), which move scene nodes rather than a rig's (ClipFile.h); glTF has no place
// for events, so a rig's clips have none.
struct Rig
{
	std::vector<RigNode> nodes;

	// In node order. Every mesh node shares the hierarchy and its clips.
	std::vector<RigMesh> meshes;
	std::vector<Clip> clips;

	// Whether any of its mesh nodes has a skin.
	bool HasSkin() const;

	bool HasSceneGraph() const
	{
		return !nodes.empty();
	}

	bool HasAnimation(std::string_view name) const;

	// The clip's duration in seconds, or zero for a clip the rig does not have.
	float AnimationDuration(std::string_view name) const;

	// Poses the rig at time seconds into the named clip, or at rest for an empty name, and writes a
	// pose for each mesh node, in the order of meshes: the node's transform, and for a skinned one a
	// matrix per joint in the node's space. Throws for a clip the rig does not have and for a hierarchy
	// with a cycle: both are load-time errors that reached the frame loop.
	void EvaluatePose(std::string_view animationName, float time, std::vector<MeshPose> &poses) const;
};
} // namespace Jettison::Animation
