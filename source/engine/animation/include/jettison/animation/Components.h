#pragma once

#include <glm/glm.hpp>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <vector>

#include <jettison/animation/Pose.h>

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

// One mesh node of a rig, as its players and layers posed it this frame (Animation::Rig::MeshPoses).
struct MeshPose
{
	// The glTF mesh the node draws, by its index in the model file.
	std::size_t mesh{};

	// The node in the model's space, which places the mesh within its file; the identity for a skinned
	// mesh, which its joints place (glTF ignores a skinned mesh node's own transform).
	glm::mat4 transform{1.0f};

	// A matrix for each of its skin's joints, in the model's space, as glTF poses a skinned mesh
	// whatever its own node's transform; none for a mesh without a skin.
	std::vector<glm::mat4> jointMatrices;

	// Its mesh's morph targets' weights, in the targets' order; none for a mesh without targets. Any
	// value, negative or past 1, as glTF allows and a cubic track overshoots to.
	std::vector<float> weights;

	// Its mesh's wrinkle regions' weights, in the regions' order (Geometry::GltfFile::WrinkleRegions),
	// each 0 to 1 (Rig::MeshPoses); none for a mesh without regions.
	std::vector<float> regions;

	// The version of the model file the rig was read from (Geometry::GltfFile::Stamp): a draw
	// pairs the pose with the model's geometry only when theirs is the same.
	std::uint64_t source{0};
};

// The pose a rig's clip player produced this frame, a pose for each of the rig's mesh nodes in the
// rig's order, for the renderer's draws and its joint palette.
struct SkeletonComponent
{
	std::vector<MeshPose> meshes;

	// The rig revision whose rest pose meshes holds, so a rig no clip moves is posed once, not every
	// frame; 0 while it holds a clip's pose, or none.
	std::uint32_t restRevision{0};

	// The rig's local pose that meshes was made from (Animation::PoseRig).
	Pose pose;
};

// Shape weights the game's code sets by name (a morph target's, Geometry::GltfFile::TargetNames), over
// what the rig's clip or its rest gives, on every mesh node of the rig with a shape of that name; a
// mesh without the name ignores it. A wrinkle region's name with Geometry::kWrinkleShapePrefix before
// it (wrinkle.forehead) is added to that region's weight instead, over its own channel's. While it is
// set, the rig is posed every frame. Presentation's, set by the game each run: no scene file holds it.
struct ShapeWeightsComponent
{
	std::map<std::string, float, std::less<>> weights;
};

// How long a changed clip fades in from the pose its player was in, when the change gives no time of
// its own: a fifth of a second hides the cut without lagging a turn or a stop.
inline constexpr float kDefaultFadeTime = 0.2f;

struct AnimationPlayerComponent
{
	std::string clipName;

	// The phase of the clip, owned by the frame loop and not written to the scene file.
	float time{0.0f};
	float playbackSpeed{1.0f};
	bool looping{true};
	bool playing{true};

	// Seconds a change of clipName takes to fade in from the pose the player was in, 0 for a cut: the
	// game's code sets it with the change, and the scene file, whose clip is the first, holds none.
	float fadeTime{kDefaultFadeTime};

	// The frame loop's, not written to the scene file (Animation::PosePlayer): the clip last posed,
	// the player's pose, and the pose a fade started from, its length and the seconds left of it.
	std::string posedClip;
	Pose pose;
	Pose fadeFrom;
	float fadeLength{0.0f};
	float fadeLeft{0.0f};
};

// An animation layer (docs/characters.md, "Poses, cross-fades and layers"; not a scene's layer): a
// player laid over the layers below it at weight, 0 to 1, on the joints named and their children,
// every joint for none, and on the shapes its clip moves.
struct AnimationLayer
{
	AnimationPlayerComponent player;
	float weight{1.0f};
	std::vector<std::string> joints;
};

// The layers over an entity's AnimationPlayerComponent, laid in order. Presentation's, set by the
// game's code each run: no scene file holds it.
struct AnimationLayersComponent
{
	std::vector<AnimationLayer> layers;
};
} // namespace Jettison::Animation
