#pragma once

#include <glm/glm.hpp>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <limits>
#include <map>
#include <numbers>
#include <string>
#include <utility>
#include <vector>

#include <jettison/animation/ControlRig.h>
#include <jettison/animation/Pose.h>

namespace Jettison::Animation
{
struct RotationAnimationComponent
{
	glm::vec3 rotationAxis{0.0f, 1.0f, 0.0f};
	float rotationSpeed{std::numbers::pi_v<float> / 4};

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

	// The names of the clip events its players crossed this frame (Animation::PoseRig), until the
	// scene's update hands them on.
	std::vector<std::string> events;
};

// Shape weights the game's code sets by name (a morph target's, Geometry::GltfFile::TargetNames), over
// what the rig's clip or its rest gives, on every mesh node of the rig with a shape of that name; a
// mesh without the name ignores it. A wrinkle region's name with Geometry::kWrinkleShapePrefix before
// it (wrinkle.forehead) is added to that region's weight instead, over its own channel's, and a
// control's with Geometry::kControlShapePrefix before it (ctrl.CTRL_expressions.jawOpen) sets that
// control of the entity's control rigs (ControlRigComponent) over its channel's and over a quaternion
// input the pose gives (ControlRig::QuaternionInputs). While it is set, the
// rig is posed every frame. Presentation's, set by the game each run: no scene file holds it.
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

	// A blend space's virtual path (animations/<name>.blendspace.yaml, BlendSpace.h), played in place
	// of clipName while set, by the entity's LocomotionComponent, always looping; a change of it fades
	// as one of clipName does. Set by the game's code or a control file's rule; no scene file holds it.
	std::string blendSpace;

	// The blend space's phase, in its sync markers' segments from its first (Animation::PosePlayer),
	// owned by the frame loop and not written to the scene file.
	float phase{0.0f};

	// The frame loop's, not written to the scene file (Animation::PosePlayer): the clip and the blend
	// space last posed, the player's pose, and the pose a fade started from, its length and the seconds
	// left of it.
	std::string posedClip;
	std::string posedBlend;
	Pose pose;
	Pose fadeFrom;
	float fadeLength{0.0f};
	float fadeLeft{0.0f};
};

// How fast and which way a character travels over what it stands on, in metres a second on its
// model's axes, which the blend spaces its players play follow (BlendSpace.h): the controller's
// locomotion velocity, turned into the model's axes. Presentation's, set by the game each frame; no
// scene file holds it, and an entity without one stands still.
struct LocomotionComponent
{
	glm::vec3 velocity{0.0f};
};

// An animation layer (docs/characters.md, "Poses, cross-fades and layers"; not a scene's layer): a
// player laid over the layers below it at weight, 0 to 1, on the joints named and their children,
// every joint for none, and on the shapes its clip moves.
struct AnimationLayer
{
	AnimationPlayerComponent player;
	float weight{1.0f};
	std::vector<std::string> joints;

	// The shapes it moves, by name, on every mesh node with them, a name ending in * every shape that
	// starts with the rest; every shape for none.
	std::vector<std::string> shapes;
};

// The layers over an entity's AnimationPlayerComponent, laid in order. Presentation's, set by the
// game's code each run: no scene file holds it.
struct AnimationLayersComponent
{
	std::vector<AnimationLayer> layers;
};

// An entity's animation tags (docs/characters.md, "Tag-based control"): dotted names that say what
// the character is doing or feeling (face.mood.angry, speech), which its control file reads, each
// held as many times as it was held and not let go (Animation::HoldTag), so the game and a sequence
// may hold one tag apart. Kept as counts, the same whatever order the tags were held in: each tag by
// its text, and each tag and each of its parents (face.mood and face for face.mood.angry) by its
// Core::StringId's hash, with the holds under it, so a query for a parent is one lookup.
// Presentation's, held each run: no scene file holds it.
struct AnimationTagsComponent
{
	std::map<std::string, std::uint32_t, std::less<>> tags;
	std::map<std::uint64_t, std::uint32_t> held;
};

// What an entity is saying: its line's name, which its lip-sync clip has too, and how far the voice has
// played, in seconds, where the clip is shown by a control file's voice rule (ControlFile.h). Audio's,
// made each frame (Audio::SoundSources::UpdateSpeech): no scene file holds it.
struct SpeechComponent
{
	std::string clip;
	float time{0.0f};
};

// A value a control file's rules set, moved evenly from where it was to where the winning rule puts
// it over that rule's fade (Animation::RunControl).
// A control layer or shape no rule holds.
inline constexpr std::size_t kNoRule = std::numeric_limits<std::size_t>::max();

struct ControlFade
{
	float from{0.0f};
	float to{0.0f};
	float length{0.0f};
	float left{0.0f};
};

// One of a control file's layers as a character plays it: the layer, and the rule that won it, an
// index into the file's rules or kNoRule, and the layer's weight on its way to that rule's.
struct ControlLayer
{
	AnimationLayer layer;
	std::size_t rule{kNoRule};
	ControlFade weight;
};

// One shape or wrinkle region a control file's rules set, by name: the rule that sets it, or kNoRule,
// the value it sets and how much of the shape it holds, from 0 (what the layers give) to 1.
struct ControlShape
{
	std::string name;
	std::size_t rule{kNoRule};
	ControlFade value;
	ControlFade amount;
};

// The control file that chooses what an entity plays by its tags (Animation::ControlFile): its
// virtual path, which the scene file holds, and the rest the frame loop's, not written to the scene
// file: the path and revision of the file it was built for, whether it has chosen since, as its first
// choice cuts rather than fades, its layers, laid over the entity's player and under the game's
// AnimationLayersComponent, and its shapes, the game's ShapeWeightsComponent over them.
struct AnimationControlComponent
{
	std::string file;
	std::string builtFile;
	std::uint32_t revision{0};
	bool started{false};
	std::vector<ControlLayer> layers;
	std::vector<ControlShape> shapes;
};

// A rig's control rig's value, mesh node and shape: what a control's channel or a shape of the control
// rig is on the rig it drives, by their places (BoundControlRig).
struct ControlRigShape
{
	std::size_t index{};
	std::size_t mesh{};
	std::size_t shape{};
};

// A rig's node no joint of a control rig names.
inline constexpr std::size_t kNoNode = std::numeric_limits<std::size_t>::max();

// One of a character's control rigs (docs/characters.md, "RigLogic in the engine"): its state, and
// where on the rig it drives its controls are keyed and its joints, shapes and maps go, by name
// (Animation::BindControlRig).
struct BoundControlRig
{
	ControlRigState state;

	// The revision of the rig file the state was made from, by the resource manager's count.
	std::uint32_t revision{0};

	// The sidecar's path, which the scene system binds it from and drops it with.
	std::string file;

	// Each control with a channel, the shape ctrl.<control> (Geometry::kControlShapePrefix), on the
	// first mesh node that has one: the control, the mesh node and the shape.
	std::vector<ControlRigShape> channels;

	// For each of its joints (ControlRig::Joints), the rig's node of its name, or kNoNode.
	std::vector<std::size_t> nodes;

	// Each of its shapes on each mesh node with a shape of its name.
	std::vector<ControlRigShape> shapes;

	// Each of its maps a mesh node's wrinkle region is named for, and the region as a set value names
	// it, wrinkle.<region> (ShapeWeightsComponent).
	std::vector<std::pair<std::size_t, std::string>> regions;
};

// A character's control rigs, evaluated in order each frame after its layers (Animation::PoseRig): a
// MetaHuman's body's and then its head's. Presentation's, made by the scene's update once its model's
// rigs are in; no scene file holds it.
struct ControlRigComponent
{
	// Moved, not copied, as its states are; said so, since a vector of them looks copyable.
	ControlRigComponent() = default;

	ControlRigComponent(const ControlRigComponent &) = delete;

	ControlRigComponent &operator=(const ControlRigComponent &) = delete;

	ControlRigComponent(ControlRigComponent &&) noexcept = default;

	ControlRigComponent &operator=(ControlRigComponent &&) noexcept = default;

	~ControlRigComponent() = default;

	std::vector<BoundControlRig> rigs;

	// The level of detail they evaluate at, 0 the finest: the finest of the entity's authored levels
	// (a DNA's level N is its meshes named _lod<N>) the renderer drew last frame, which the shell sets
	// after each frame's draw (Render::IRenderer::DrawnLevel), as posing runs before it. Kept while
	// none is drawn, 0 until one is.
	std::uint16_t level{0};

	// The scene's: the model and the revision of its rig they were bound to.
	std::string model;
	std::uint32_t revision{0};
};
} // namespace Jettison::Animation
