#pragma once

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <jettison/animation/Clip.h>
#include <jettison/animation/Components.h>
#include <jettison/animation/Pose.h>
#include <jettison/geometry/Garment.h>
#include <jettison/geometry/PoseDriver.h>

namespace Jettison::Animation
{
// The sync markers a clip's foot contacts are, by the event names the engine knows
// (docs/characters.md, "Sync markers and clip speed").
inline constexpr std::string_view kLeftFootEvent = "foot.left";

inline constexpr std::string_view kRightFootEvent = "foot.right";

struct SkinJoint
{
	std::size_t nodeIndex{};
	glm::mat4 inverseBindMatrix{1.0f};
};

// A wrinkle region of a mesh node's (Geometry::GltfFile::WrinkleRegions, docs/characters.md, "Wrinkle
// maps"): the shapes that drive it, by their place in RigMesh::shapes, with their gains, in that order
// whatever order the file gives them, so its weight is summed alike; and its own channel, the shape
// wrinkle.<name>, when the mesh has one. An unnamed one, a mask's channel no region uses, weighs 0.
struct RigRegion
{
	std::string name;
	std::vector<std::pair<std::size_t, float>> drivers;
	std::optional<std::size_t> channel;
};

// A node that draws a mesh: the glTF mesh, by its index in the file, and the joints of its skin, none
// when the node's transform alone places the mesh; its mesh's morph targets' names
// (Geometry::GltfFile::TargetNames) and their weights at rest, the node's own or else its mesh's.
struct RigMesh
{
	std::size_t nodeIndex{};
	std::size_t meshIndex{};
	std::vector<SkinJoint> joints;
	std::vector<std::string> shapes;
	std::vector<float> weights;
	std::vector<RigRegion> regions;
};

// A node named socket-<name> (Geometry::kSocketNodePrefix), an empty that marks where something
// attaches: its name without the prefix, and the node.
struct RigSocket
{
	std::string name;
	std::size_t nodeIndex{};
};

// An empty named room-<sound> or door-<name> (Geometry::kRoomNodePrefix), with nothing under it: its
// name without the prefix, nor the .001 Blender gives a second of one name, and its box from -1 to 1 on
// each axis, in the model's space at rest.
struct RigBox
{
	std::string name;
	glm::mat4 transform{1.0f};
};

// A rod: a part of a body, for cloth to lie on. It is all that is within its radius of a core, which
// goes from one end to the other and whose section is a rectangle about that line; radius and section
// go evenly from the first end's to the other's. With no section it is round, a limb; with one it is
// flat, a chest, or square.
struct Rod
{
	glm::vec3 from{0.0f};
	glm::vec3 to{0.0f};

	// The section's two ways, one long, at right angles to the line and to one another; and half its
	// size along them at either end.
	glm::vec3 across{1.0f, 0.0f, 0.0f};
	glm::vec3 deep{0.0f, 0.0f, 1.0f};
	std::array<glm::vec2, 2> section{glm::vec2{0.0f}, glm::vec2{0.0f}};
	std::array<float, 2> radius{};

	// Whether it goes over the cloth (Geometry::RodMark).
	bool over{};
};

// An empty named capsule-<name> (Geometry::kCapsuleNodePrefix) under a bone, as a garment's skin poses
// it: the joint among its mesh's, and the rod in the space that joint's matrix takes the skin from.
struct RigRod
{
	std::size_t joint{};
	Rod rod;
};

// A mesh node that is a garment (docs/characters.md, "Clothes"): its place in Rig::meshes, what of it
// is simulated, and the body it lies on, what is over it first. The poses it is drawn by have a joint
// for each of its vertices after its skin's own, which StepGarments writes.
struct RigGarment
{
	std::size_t mesh{};
	Geometry::Garment shape;
	std::vector<RigRod> body;

	// The finished meshes that follow it, by their places in Rig::meshes, which have its joints too.
	std::vector<std::size_t> followers;
};

// A node with a perspective camera, which looks along its -Z with its +Y up, and its vertical field of
// view at rest, in radians.
struct RigCamera
{
	std::size_t nodeIndex{};
	float verticalFov{};
};

// A camera as a clip has it, in the model's space.
struct CameraSample
{
	glm::vec3 position{0.0f};
	glm::quat orientation{1.0f, 0.0f, 0.0f, 0.0f};
	float verticalFov{};
};

// A mechanical rig: a node hierarchy, its mesh nodes with the joints of each one's skin bound to it,
// and the clips that move it, apart from the renderer so that sampling a clip needs no device. The
// model loader fills it in from glTF; nothing in it knows the file format. Its clips are sampled as a
// clip file's are (Clip.h), which move scene nodes rather than a rig's (ClipFile.h); their events and
// velocity are the file's extras' (Geometry::GltfFile::Marks).
struct Rig
{
	std::vector<RigNode> nodes;

	// The nodes' names, in node order, empty for a node the file does not name.
	std::vector<std::string> nodeNames;

	// In node order. Every mesh node shares the hierarchy and its clips.
	std::vector<RigMesh> meshes;

	// Each of the file's meshes' pose drivers, by its index (RigMesh::meshIndex), whose nodes are the
	// rig's; a mesh past the last has none.
	std::vector<std::vector<Geometry::PoseDriver>> poseDrivers;
	std::vector<Clip> clips;

	// In the order of meshes; none for most models.
	std::vector<RigGarment> garments;

	// In node order.
	std::vector<RigSocket> sockets;

	// The rooms and the doors the model says it has, for what is heard in it (Audio::Rooms).
	std::vector<RigBox> rooms;
	std::vector<RigBox> doors;

	// In node order, those of the file's scene whose lens is one, its field of view from 0 to half a
	// turn.
	std::vector<RigCamera> cameras;

	// The version of the model file it was read from (Geometry::GltfFile::Stamp), which each pose
	// carries.
	std::uint64_t source{0};

	// Whether any of its mesh nodes has a skin.
	bool HasSkin() const;

	bool HasAnimation(std::string_view name) const;

	// The rig at rest: its nodes, its mesh nodes' rest weights, and nothing covered.
	void RestPose(Pose &pose) const;

	// The rest pose with the clip's tracks at time seconds over it, what they move covered: a weight
	// track moves its own node's shapes, on whichever of the mesh nodes it is.
	void SampleClip(const Clip &clip, float time, Pose &pose) const;

	// For each node, 1 if it or one of its ancestors is named among joints, else 0; empty, every
	// joint, for no names. A name the rig lacks names nothing.
	void JointMask(std::span<const std::string> joints, std::vector<std::uint8_t> &mask) const;

	// For each mesh node, for each of its shapes, 1 if it is named among shapes, or starts with the
	// rest of one that ends in *, else 0; empty, every shape, for no names.
	void ShapeMask(
	    std::span<const std::string> shapes, std::vector<std::vector<std::uint8_t>> &mask) const;

	// Writes a pose for each mesh node from the rig's local pose, in the order of meshes: the node's
	// transform, and for a skinned one a matrix per joint in the model's space and the identity for
	// the transform; and its shapes' weights, the pose's, with what its mesh's pose drivers give in
	// place of the rest's, as far as the pose does not cover them (docs/characters.md, "Correctives
	// driven by the pose"), and over those shapeWeights' by name, on every mesh node with a shape of
	// that name; and its wrinkle regions' weights, each its drivers'
	// weights times their gains, plus its own channel's weight, plus shapeWeights' under
	// wrinkle.<region>, clamped to 0 to 1, its channel's own weight then 0, since it moves no vertex.
	// Throws for a hierarchy with a cycle: a load-time error that reached the frame loop.
	void MeshPoses(
	    const Pose &pose, std::vector<MeshPose> &poses,
	    const ShapeWeightsComponent *pShapeWeights = nullptr) const;

	// MeshPoses of the named clip sampled at time seconds, or of the rest for an empty name. Throws
	// for a clip the rig does not have, as MeshPoses does.
	void EvaluatePose(
	    std::string_view animationName, float time, std::vector<MeshPose> &poses,
	    const ShapeWeightsComponent *pShapeWeights = nullptr) const;

	// The camera of that place among cameras as the clip has it at time seconds, held before its first
	// key and after its last; at rest for no clip. Throws for a hierarchy with a cycle, as EvaluatePose
	// does.
	CameraSample SampleCamera(std::size_t camera, const Clip *pClip, float time) const;

	// The named socket's transform in the model's space, at rest; nothing for a name the rig lacks.
	// Throws for a hierarchy with a cycle, as EvaluatePose does.
	// shortcut: at rest, not as a clip poses it; pose it as EvaluatePose does once something attaches
	// to a moving node.
	std::optional<glm::mat4> SocketTransform(std::string_view name) const;

	// A node's transform in the model's space, at rest, throwing as SocketTransform does.
	glm::mat4 RestTransform(std::size_t node) const;
};

// A clip's foot contacts and its ground velocity (FindStride).
struct Stride
{
	// Each foot's landings, as kLeftFootEvent and kRightFootEvent, in time order.
	std::vector<ClipEvent> contacts;

	// How fast and which way the character travels over the ground, in metres a second on the model's
	// axes, with no vertical part.
	glm::vec3 velocity{0.0f};
};

// The clip's stride, from the paths of the joints named leftFoot and rightFoot through it, sampled as
// a cycle, its end its start. A foot is planted while its height (the model's +Y) is within a tenth of
// its rise above its lowest, and lands as it is first planted. The velocity is the planted feet's
// travel back, from the middle half of each contact, plus how far each foot ends from where it began,
// over the clip's length, so a clip played in place and one that moves its root give the same.
// Nothing for a clip shorter than two samples or longer than ten minutes, or where neither foot is in
// the rig or rises at least 2 cm, as an idle's do not.
std::optional<Stride> FindStride(
    const Rig &rig, const Clip &clip, std::string_view leftFoot, std::string_view rightFoot);
} // namespace Jettison::Animation
