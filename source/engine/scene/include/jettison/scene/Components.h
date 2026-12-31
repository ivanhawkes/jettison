#pragma once

#include <entt/entt.hpp>
#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <numbers>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <jettison/animation/Components.h>
#include <jettison/animation/Rig.h>
#include <jettison/core/Handle.h>
#include <jettison/math/Flicker.h>
#include <jettison/math/Wave.h>
#include <jettison/resource/ResourceHandle.h>
#include <jettison/scene/CameraRigs.h>
#include <jettison/scene/Sequence.h>
#include <jettison/scene/Shape.h>
#include <jettison/serialise/Archive.h>

namespace Jettison::Resource
{
class ResourceManager;
}

// The presentation scene's components (docs/architecture.md, "Simulation and presentation"): what is
// drawn, lit and looked through, in the scene's own registry. They name no device: the renderer
// reads them, and finds what a mesh draws with itself. The scene file (Scene::Scene) stores the
// authored fields; the runtime ones are documented as such, and never reach the file.
namespace Jettison::Scene
{
struct SceneEntityId
{
	std::string value;
};

// The entity of the scene with that id, or null. A part of a group that stands still and has none
// (StillPartsComponent) is made one here, whole in the frame it is named in.
entt::entity FindById(entt::registry &registry, std::string_view id);

// The content layers within a scene (docs/scope.md, "Scene layers"): for loading in
// stages and for editor visibility.
enum class Layer : std::uint8_t
{
	Environment, // Bodies, platforms, the sky: what the scene file places.
	Traffic,     // Vehicles, loads, debris: what the simulation places.
	Effects      // Beacons, markers, transient visuals.
};
inline constexpr std::size_t kLayerCount = 3;

// The layer an entity is in, as authored. An entity without one is in its parent's layer, and a root
// without one is in the environment, so a platform's parts are where the platform is.
struct LayerComponent
{
	Layer layer{Layer::Environment};
};

// Which layers are shown: held in the scene registry's context, where Scene::SetLayerVisible writes
// it and the scene update reads it. A registry without one shows every layer.
struct LayerVisibility
{
	std::uint8_t visible{0xFF};

	bool IsVisible(Layer layer) const
	{
		return (visible & (1u << static_cast<unsigned>(layer))) != 0;
	}
};

// Runtime: the entity's layer is hidden, so the renderer neither draws it nor lights anything with
// it. The scene update adds and removes it from the layers' visibility; the sun and the sky are the
// system's, and are shown whatever their layer.
struct HiddenComponent
{
};

// Runtime: an entity a game made rather than the scene file authored (a body the file does not
// present, the sky or camera it lacks, a simulation entity's proxy). The writer leaves it out, so
// a scene saved from a running engine is the file that was loaded.
struct BuiltComponent
{
};

// A placement of a group (docs/scene.md, "Groups"): the group's file, and what this placement changes
// in it, each a patch of the file, applied in order over the mods' own. Its parts are made as it is,
// under it, their ids its own, the separator and theirs.
struct GroupComponent
{
	std::string file;
	std::vector<Serialise::YamlTree> changes;
};

// Between a placement's id and a part's: "lamp-2/bulb". An entity authored in a scene or a group may
// not have it in its id.
inline constexpr char kGroupSeparator = '/';

// Runtime: an entity made from a group's file, for the placement, the outermost one where groups are in
// groups. The writer leaves it out, and writes the placement.
struct GroupPartComponent
{
	entt::entity placement{entt::null};
};

// A presentation entity that shows a simulation entity. Presentation holds the simulation entity's
// identifier, never a reference into the world, and finds it in the snapshots.
struct SimProxyComponent
{
	entt::entity simEntity{entt::null};

	// Runtime, written by the sync phase (SyncSimProxies) and not to the scene file: where it last
	// showed the simulation entity, alpha of the way between the snapshots, in double precision in its
	// frame, once it has. It takes the place of the transform's translation and rotation, keeping its
	// scale, under a game's placement and a clip's pose, as the transform's would be.
	bool shown{false};
	glm::dvec3 position{0.0};
	glm::dquat orientation{1.0, 0.0, 0.0, 0.0};

	// Runtime, not written to the scene file: how far from the simulation entity the proxy is drawn
	// after a correction moved it (CorrectSimProxy), which the sync phase fades, so a prediction pulled
	// back to its server's state is drawn sliding there rather than jumping.
	glm::dvec3 correction{0.0};
	glm::dquat correctionTurn{1.0, 0.0, 0.0, 0.0};

	// Runtime, not written to the scene file: how fast the simulation entity moves in its frame, in
	// metres a second, for what is heard from it (CarriedBy); none until two snapshots show it in one
	// frame. Worked out by the sync phase once a step, the last of them the step it is of, and whether
	// that step was held to be a jump, whose speed is nobody's.
	std::optional<glm::dvec3> velocity;
	std::optional<std::uint64_t> velocityStep;
	bool jumped{false};
};

// Relative to the parent, or to the frame's origin for an entity without one. The
// translation is metres in double precision, so a scene can place a planet a hundred million
// kilometres out and a plate on a platform beside it; rotation and scale stay float, since
// neither grows with the distance from the origin.
struct TransformComponent
{
	glm::dvec3 translation{0.0};
	glm::vec3 rotation{0.0f};
	glm::vec3 scale{1.0f};
};

// Where something outside the scene puts an entity this frame: a game, for a body. It replaces the
// transform's translation and rotation, in double precision, and keeps its scale. Runtime state, not
// written to the scene file, so the transform stays as authored and a scene saved from a running engine
// is the scene that was loaded.
struct PlacementComponent
{
	glm::dvec3 position{0.0};
	glm::dquat orientation{1.0, 0.0, 0.0, 0.0};

	// The body's radius in metres, or 0 when it has none: the sky draws the sun's disc this size.
	double radius{0.0};
};

struct ParentComponent
{
	entt::entity entity{entt::null};
};

// The transform in the frame, composed in double precision. The renderer takes the
// camera's position off it before anything becomes a float (Render::ToRenderSpace).
struct WorldTransformComponent
{
	glm::dmat4 matrix{1.0};
};

// The camera as authored. There is no far plane: the projection is reversed-Z with an infinite far
// plane (Render::ReversedInfinitePerspective).
struct CameraComponent
{
	glm::dvec3 position{2.0, 2.0, 2.0};

	// Scene coordinates are right-handed and Y-up. Radians: pitch about X, roll about view, yaw about
	// Y.
	glm::vec3 rotation{-0.615479709f, 0.0f, std::numbers::pi_v<float> / 4};
	float verticalFovDegrees{kDefaultVerticalFovDegrees};
	float nearPlane{kDefaultNearPlane};
	bool active{true};

	// How strongly bright lights flare in its lens, from 0 to 1 (docs/rendering-effects.md, "Lens
	// flares"): for a camera that is one, in a level or on a screen, and none for a pilot's eye.
	float flares{0.0f};
};

// Where a camera is this frame, when something other than its authored pose moves it: a camera
// rig writes it in the presentation phase. Runtime state, not written to the scene file; a camera
// without one is where CameraComponent puts it.
struct CameraPoseComponent
{
	glm::dvec3 position{0.0};
	glm::dquat orientation{1.0, 0.0, 0.0, 0.0};

	// The vertical field of view, when the rig sets one; 0 for CameraComponent's.
	float verticalFovDegrees{0.0f};

	// The presentation entity the camera goes with, what it follows or sits in, when the rig says: the
	// listener moves as that does and hears through its body (CameraCarriedBy). Null for none said.
	entt::entity carrier{entt::null};
};

enum class LightType
{
	Point,
	Spot
};

// What a light's fitting is, for one whose light and highlight are its shape's (docs/rendering.md,
// "Light shapes"). A tube lies along the entity's X; a panel lies in its X and Y, and shines along its
// -Z alone.
enum class LightShape
{
	Ball,
	Tube,
	Panel
};

// How wide a tube and a ball are across, and how long and how wide a tube and a panel, for a scene that
// does not say, in metres: a T8 tube of 36 watts, a large bulb, and a ceiling's panel of 120 by 30.
inline constexpr float kTubeSize = 0.026f;
inline constexpr float kBallSize = 0.1f;
inline constexpr float kFittingLength = 1.2f;
inline constexpr float kPanelWidth = 0.3f;

// The most a lamp or the sun may light haze and fog by, in shares of its light: enough for a beam to be
// seen in a sixteenth of the dust.
inline constexpr float kMostInHaze = 16.0f;

// A local light (docs/rendering.md): a point or a spot, shining from the
// entity's position, with a finite range past which it lights nothing, so the cluster passes can
// assign it to the clusters it reaches and no others. A spot points along the entity's -Z, and its
// cone angles are half-angles from that axis in radians, full inside the inner and dark outside the
// outer, as glTF's KHR_lights_punctual has them. Its light is all it gives off, in lumens, whatever way
// it is sent: a spot's within its cone, so a narrower one is brighter. It falls off with the inverse
// square of the distance, windowed to reach zero at the range. The colour is a filter over that light,
// white as the lumens have it. The sun's light is SunComponent's, and the ambient light the sky's.
//
// Its light can move with presentation time, as a beacon's blinks: scaled from one share of it
// to another along a wave, as a material's animated parameter moves (geometry/Material.h), or as a
// lamp that flickers does. A mesh glows with it by MeshComponent::glowsWith.
struct LightAnimation
{
	Math::Wave wave{Math::Wave::Square};

	// Seconds per cycle, above zero, and where in its cycle the wave starts, in cycles.
	double period{1.0};
	double phase{0.0};

	// The share of the lumens at the wave's 0 and at its 1.
	float from{0.0f};
	float to{1.0f};

	// In place of the wave, its period and its phase: a tube failing, a flame, a bad contact.
	std::optional<Math::Flicker> flicker;
};

struct LightComponent
{
	LightType type{LightType::Point};
	glm::vec3 color{1.0f};

	// A flame's material, empty for none: the scene that reads it gives the light that flame's mean
	// colour, once (Geometry::FlameColor), and saves the name in the colour's place.
	std::string flame;
	float lumens{75000.0f};
	float range{10.0f};
	float innerConeAngle{0.0f};
	float outerConeAngle{std::numbers::pi_v<float> / 4};
	bool active{true};

	// Asks for its shadows, which only rays draw: on a device or in a run without them it shines
	// through everything, as one that does not ask does (docs/rendering.md, "Local shadows by rays").
	// What is within 0.25 m of its position shadows nothing of it, so a lamp's own glass does not; a
	// housing wider than that has the light stand outside it.
	bool castsShadows{false};

	// How much of its light haze and fog are lit by, from 0 to kMostInHaze (docs/rendering.md, "Light
	// shafts"): less for one that casts no shadow, whose light is seen in the haze past a wall, and
	// more for a beam to be seen in air as thin as a room's.
	float haze{1.0f};

	// How wide the lamp is, in metres across: the edge of a shadow by it widens with that, where the
	// player asks for soft shadows (docs/rendering.md, "Soft shadows by a lamp"). 0, a point, has a
	// hard one. A ball's or a tube's is as wide as its light is too, and is above 0.
	float size{0.0f};

	// None for a point, whose highlight is a point's. A tube's and a panel's are a point light's only,
	// and their lengths across their X, and a panel's width down its Y, are in metres.
	std::optional<LightShape> shape;
	float length{kFittingLength};
	float width{kPanelWidth};

	// How bright a fitting is each way, a virtual path to what the cook made of its maker's IES file,
	// empty for alike all round: a point light's, of no shape or a ball's, its axis along the entity's
	// -Z. It says how the lumens are spread and not how many there are.
	std::string profile;

	// A picture thrown through a spot's cone, a virtual path to a texture whose red is what comes
	// through, empty for none: a blind, a grille. Its top is towards the entity's Y. The lumens are
	// those before it.
	std::string pattern;
	std::optional<LightAnimation> animation;

	// What it sounds like, a dotted name, empty for nothing (docs/audio.md, "A light's sound"): the
	// driven sound of that name follows its brightness, and each time it arcs as it flickers a cue
	// goes from it, the name's strike or its crackle.
	std::string sound;
};

// A room, for what is heard in it (docs/audio.md, "Rooms"): the box a shape of box is, by the entity's
// transform. Several that name one sound are one room, for one with a bend in it.
struct RoomComponent
{
	// How it sounds, by the name of its definition (Audio::RoomSound).
	std::string sound;

	// How far outside the box, in metres, the last of the room is heard: a doorway's depth.
	float edge{1.0f};

	// The box's sides that stand open, as a cave's mouth does, each an axis of its own: "+z", "-x".
	// What is heard goes through one as through a door the size of the side.
	std::vector<std::string> mouths;
};

// A volume of probes, for the light that comes to a room from all it holds (docs/rendering.md, "Rooms
// lit by probes"): the box a shape of box is, by the entity's transform, from wall to wall.
struct ProbeVolumeComponent
{
	// The metres between its probes, as near as whole ones fit its box.
	float spacing{1.0f};

	// How far outside the box, in metres, the last of its light is.
	float margin{0.3f};
};

// A marking laid over whatever surfaces it falls on (docs/rendering.md, "Decals"): a box, which is
// the entity's transform. Its picture lies across X and up Y, and is laid along Z on what faces +Z.
struct DecalComponent
{
	// The material it lays, one of the program mesh, whose colour's alpha is how much it covers.
	std::string material;

	// Of two over one place, the one of the higher order lies over the other.
	std::int32_t order{0};

	// How many times its picture goes across the box and up it.
	glm::vec2 repeats{1.0f};
};

// Runtime: a decal put down in play (Scene::LayDecal).
struct LaidDecalComponent
{
	// Which it was: of two of one order the later lies over the earlier, and over the scene's own.
	std::uint64_t number{0};

	// How much of it shows, and whether that is on its way to nothing.
	float shows{1.0f};
	bool going{false};
};

// A door or any other opening, for what is heard through it: the box a shape of box is, by the entity's
// transform, right through the wall, whose shortest side is the way through. It leads between the two
// rooms its box meets, or from one to the open.
struct DoorComponent
{
	// How far open it is, from 0, shut, to 1.
	float open{1.0f};
};

// Runtime: how far open a game has an entity's doors, over what the scene says, from 0 to 1: its
// model's by their names (door-<name>), and its own DoorComponent's by the empty one. One not here is
// as it was authored, and a model's is open.
struct DoorsComponent
{
	std::map<std::string, float, std::less<>> open;
};

// A structure that carries sound: a vehicle's frame, a building's (docs/audio.md, "Structures"). The
// rooms at and under the entity are in it, and a sound from there that says so is fixed to it.
struct StructureComponent
{
	// How it sounds, by the name of its definition (Audio::StructureSound).
	std::string sound;
};

// The air out of doors, which takes the highs of what is heard from far off and lets a cliff answer. A
// scene has at most one; one with none is a vacuum's, in which nothing is taken and nothing answers,
// and which, in a scene that has a structure, no sound crosses.
struct AirComponent
{
	float celsius{20.0f};

	// Relative, from 0 to 1.
	float humidity{0.5f};
	float kilopascals{101.325f};
};

// The level's set of sound ranks, by the name of its definition (docs/audio.md, "The sounds that
// matter, first"), which is in force where the game asks for no other. A scene names one at most.
struct SoundRanksComponent
{
	std::string set;
};

// A moment a light arced within the last frame: how long ago, in seconds.
struct LightArc
{
	double age{0.0};
	bool strike{false};
};

// Runtime: what a sequence has a light at this frame, over what the scene says (Scene::SequenceLight).
// A light with this shines whether or not it is active, so a scene may be authored dark. The sequence
// system writes it and takes it away; one it holds is the light's until the scene goes, another
// sequence lights it, or a game removes this.
struct LightLevelComponent
{
	// The share of the light it would otherwise give, from 0 and past 1.
	float brightness{1.0f};
	std::optional<glm::vec3> color;
	std::vector<LightArc> arcs;

	// Where flashing is held down, the sequence's level at the clock's two moments about now, which
	// LightOutputAt combines with the lamp's own and eases once, in place of the two above.
	std::optional<std::array<SequenceLightLevel, 2>> turns{};
};

// The moment a frame's lights are at: the presentation time, in seconds, and whether flashing is held
// down (Math::Calmed), as a player may ask (render.reduceFlashing).
struct LightMoment
{
	double time{0.0};
	bool calm{false};
};

// What a light gives at a moment, its animation and its sequence's level together: the share of its
// lumens, 0 for one that is off, and its colour.
struct LightOutput
{
	float share{0.0f};
	glm::vec3 color{1.0f};
};

LightOutput LightOutputAt(
    const LightComponent &light, const LightLevelComponent *pLevel, const LightMoment &moment);

// The lumens a light shines with at a presentation time, in seconds: its own, or as its animation has
// them then.
float LightLumensAt(const LightComponent &light, double time);

// The solid angle, in steradians, a light's lumens are spread over: a point's whole sphere, and of a
// spot's cone as much as its falloff leaves, a tube's and a panel's by how they are turned. Its lumens
// over this are the candelas along its middle, and so the lux on what faces it a metre away.
float LightSolidAngle(const LightComponent &light);

// What an entity draws: a model file, or a shape made in code in one colour. Both are by name, and
// the renderer loads or makes what they name. The model is a virtual path (models/arm.glb), as the
// resource manager loads it, so a mod's mount can shadow it. A procedural shape is unit-sized (a
// sphere of radius one, a cube from -1 to 1), and the transform's scale sizes it. The material,
// when there is one, is a virtual path to a material file, which every primitive of the model draws
// with; without one, a model draws with its own textures and a shape with its colour, through the
// default mesh program.
struct MeshComponent
{
	std::string model;
	std::optional<Shape> shape;
	glm::vec3 color{1.0f};

	// The draw's own scale on the glow its material gives it, by channel: it multiplies the emissive
	// parameter (rgb: colour, a: nits), or the colour of a program that is all glow (unlit). rgb
	// is a tint and a a scale on the nits; the default leaves the material's glow as it is. It
	// is carried with the instance, so a game may move it each frame, smoothly, with no material or
	// model made for each value, and draws that differ in it are still one instanced draw.
	glm::vec4 emissiveScale{1.0f};

	// The light the glow goes with, over that scale: its share of its lumens, and its colour where a
	// sequence gives it another; null for a glow of its own. A lamp's fitting and its light so need
	// one animation between them.
	entt::entity glowsWith{entt::null};

	// A ring's inner radius, against its outer radius of one.
	float innerRadius{0.5f};
	std::string material;
};

// A screen in the world (docs/rendering.md, "A screen in the world"): an image drawn as the game runs,
// a UI document's, shown where a material names a screen. Ui::UiSystem makes them.
using ScreenHandle = Core::Handle<struct ScreenTag>;

// What one place on an entity shows: the place by the name the materials give it
// (Geometry::MaterialTexture::screen), and how bright, a scale on the material's glow, 0 or more.
struct ScreenPlace
{
	std::string place;
	ScreenHandle screen;
	float brightness{1.0f};
};

// What the screens of an entity's mesh show. Runtime state, not written to the scene file: the game
// sets it, and may move a brightness each frame with nothing redrawn. A place it does not name, one
// whose screen is gone or whose brightness is 0, and every screen of an entity without this, is off,
// which is black. Two entities of one model show what each of them names.
struct ScreensComponent
{
	std::vector<ScreenPlace> places;
};

// The camera of the window's right half, which the window is in while a camera has this, the active
// one's view in the left (docs/rendering.md, "Views"). Runtime state, not written to the scene file.
struct HalfCameraComponent
{
};

// A camera that draws onto a screen as well as, or without being, the one the window shows
// (docs/rendering.md, "Views"): beside its CameraComponent, whose active says nothing of this. The
// screen shows the last picture drawn. Runtime state, not written to the scene file: the game sets it,
// and one taken away, or whose screen is gone, is drawn no more.
struct ScreenCameraComponent
{
	ScreenHandle screen;

	// How many pictures a second, 0 for one every frame; and none while no view shows the screen.
	float rate{20.0f};

	// What costs the most of a picture, the first two off unless asked for.
	bool reflections{false};
	bool softShadows{false};
	bool ambientOcclusion{true};
};

// A model file's rig (animation/Rig.h), which its clip player samples and which places the mesh
// within the file. Runtime state, not written to the scene file: the scene loads it for every
// model mesh, and releases it with the scene. The revision is the rig's that the entity's clip was
// last looked up in, and checkedClip that clip, empty for none, so a missing clip is reported once
// for each rig that loads and each clip the player is set to.
struct RigComponent
{
	Resource::ResourceHandle<Animation::Rig> rig;
	std::uint32_t revision{0};
	std::string checkedClip;
};

// Where a still thing is from its holder: the first three rows of the transform of its place, turn and
// scale, in metres, as the rays' instances have theirs. In float, so a holder stands among its things.
using StillPlace = glm::mat3x4;
static_assert(sizeof(StillPlace) == 48);

// The place of a thing taken out of its holder's (FindById), which is nowhere and is not drawn.
inline constexpr StillPlace kTakenOut{0.0f};

// A holder's still things of one model.
struct StillModel
{
	// The model file's virtual path, and its rig, which whoever makes the component loads and the scene
	// releases with the entity (Scene::Destroy), as RigComponent's.
	std::string model;
	Resource::ResourceHandle<Animation::Rig> rig;

	// Never null and never written again, so that a copy of it elsewhere, as on the GPU, stays right.
	// One taken out keeps its row, as kTakenOut, so that the others keep theirs.
	std::shared_ptr<const std::vector<StillPlace>> places;

	// Runtime: the rig at rest, posed once for all of them (SceneUpdateSystem).
	Animation::SkeletonComponent pose;
};

// Things that stand still where they are put, such as a wood's trees: many of a few models, with no
// entity for each (docs/rendering.md, "Still things"). The holder's own transform places them all, so
// they may ride a vehicle. They draw their models as they are: what is animated, takes a material, a
// glow, a screen or an outline of its own, or has rooms or doors in its model, is an entity. Runtime
// state, not written to the scene file.
struct StillThingsComponent
{
	std::vector<StillModel> models;
};

// The most things a holder has, of all its models together, and the most mesh nodes a model of theirs
// has, by which the renderer tells their draws apart.
inline constexpr std::size_t kMostStillThings = std::size_t{1} << 20;
inline constexpr std::size_t kMostStillNodes = std::size_t{1} << 10;

// What a model's still things were in their group's file, in their places' order.
struct StillNames
{
	// Their ids one after another, and where each ends: tens of thousands are two allocations.
	std::string ids;
	std::vector<std::uint32_t> ends;
	std::vector<TransformComponent> transforms;

	std::string_view Id(std::size_t thing) const
	{
		const std::uint32_t first = thing == 0 ? 0 : ends[thing - 1];
		return std::string_view{ids}.substr(first, ends[thing] - first);
	}
};

// Runtime: a holder's still things are parts of a group that need no entity (docs/scene.md, "Parts that
// stand still"), each to be made the entity it would have been when it is named. In the order of the
// holder's StillThingsComponent's models.
struct StillPartsComponent
{
	Resource::ResourceManager *pResources{nullptr};
	entt::entity placement{entt::null};
	std::vector<StillNames> models;
};

// Runtime: an entity whose model stands, seen from far off, for all that is drawn under it (a cluster
// of ground's far model for its tiles: docs/terrain.md, "Clusters"). What is under it is loaded though
// not drawn, so that it is ready, and drawn in its place once near is set and every model of it is in:
// the one gives way to the other, and back, by the dithered fade there is (docs/rendering.md, "Fading
// in what loads late"). One that failed to load leaves the far model drawn. What is let go from under
// it is given up at once and not kept for later, as other models are.
struct StandInComponent
{
	bool near{false};
};

// A node of a clip file's (animation/ClipFile.h) bound to an entity, which the clip's tracks on that
// node move. A node may be bound to several entities, which move alike: a berth's four clamps.
struct ClipBinding
{
	std::string node;
	entt::entity entity{entt::null};
};

// A clip of a clip file played on the scene's entities, which need not be this one's: a rig built
// of entities, each of whose local transforms the clip replaces path by path while it is bound
// (NodePoseComponent). The scene's update loads the file and holds it, and reports as it changes a
// clip the file lacks, a node of the clip nothing is bound to and a binding to a node the file does
// not name or to an entity with no transform, and leaves the rig as authored. The events it crosses
// are this entity's (SceneSystems.h).
struct ClipPlayerComponent
{
	std::string file;
	std::string clip;
	std::vector<ClipBinding> nodes;
	float speed{1.0f};
	bool looping{false};
	bool playing{true};

	// The phase of the clip, owned by the frame loop and not written to the scene file. Set past the
	// clip's end, it shows the rig there without the events that would have brought it there
	// (Animation::AdvanceClip), as a rig first seen at the end of its clip is.
	float time{0.0f};

	// Runtime: what keeps the clip from playing on its bindings, as last found, empty when it plays.
	std::string problem;
};

// Where the clips bound to an entity put it this frame, for each path a clip moves; the authored
// transform's for any other. Runtime state, made again by each frame's update and never saved, so
// the transform stays as authored. A rotation animation turns the entity after its pose's rotation.
struct NodePoseComponent
{
	glm::dvec3 translation{0.0};
	glm::quat rotation{1.0f, 0.0f, 0.0f, 0.0f};
	glm::vec3 scale{1.0f};
	bool translated{false};
	bool rotated{false};
	bool scaled{false};
};

// A body: a round mesh of it is drawn as one, its air and rings about it and its sphere occluding
// what is behind it. A game may place it each frame by its name (PlacementComponent); one the game
// does not place stays as authored.
struct BodyComponent
{
	std::string name;
};

// The scene's one directional light (docs/rendering.md): it shines
// from the entity's position, which is normally the sun's, towards whatever the camera sees, and
// lives in the frame constants rather than the light list: its linear colour, and its illuminance on
// what faces it. In space by day at the Earth the Sun's is 133,000 lux, and an overcast sky's a few
// thousand.
struct SunComponent
{
	glm::vec3 color{1.0f};
	float lux{1000.0f};

	// How much of its light haze and fog are lit by, as a lamp's (LightComponent::haze).
	float haze{1.0f};
};

// The display's white in nits is 1.2 times two to the exposure value (render/Exposure.h), which this
// makes 1000 of: what a scene that gives no exposure is shown at.
inline constexpr float kDefaultExposureValue = 9.702750f;

// The exposure values a scene, a shot and the console may give: from starlight to past the sun on snow.
inline constexpr float kLeastExposureValue = -10.0f;
inline constexpr float kMostExposureValue = 24.0f;

// The scene's exposure (docs/rendering.md, "Exposure"), as an exposure value at ISO 100: higher is for
// brighter light, and shows the same light darker by half for each 1. Where the least is under the most
// it adapts between them to what the frame is metered at, starting from the value; else it stays at the
// value. A scene has at most one, and without one it is kDefaultExposureValue.
struct ExposureComponent
{
	float value{kDefaultExposureValue};
	float least{0.0f};
	float most{0.0f};

	friend bool operator==(const ExposureComponent &, const ExposureComponent &) = default;
};

// The scene's sky (assets/shaders/include/sky.glsl): a starfield, a band of dense stars and a
// nebula, made from a seed rather than painted. It is drawn behind the scene, and it is the
// environment the scene is lit by: the renderer captures it into a cube map and prefilters that
// for image-based lighting when the scene loads or the sky changes. A scene has at most one;
// without one the sky is black and lights nothing.
struct SkyComponent
{
	std::uint32_t seed{1};

	// About how many stars the sky has, over the whole sphere.
	float stars{6000.0f};

	// The brightest star's illuminance, which the faintest's is a tiny part of.
	float starLux{0.03f};

	// The band's plane, seen edge-on: its normal, its angular half-width in radians, and
	// its luminance along its centre line, in nits by colour; and the nebula's, where it is densest.
	glm::vec3 bandNormal{0.0f, 1.0f, 0.0f};
	float bandWidth{0.2f};
	glm::vec3 bandColor{0.0f};
	glm::vec3 nebulaColor{0.0f};

	// How many times the nebula's pattern repeats around the sky: larger is smaller clouds.
	float nebulaScale{2.0f};

	friend bool operator==(const SkyComponent &, const SkyComponent &) = default;
};

// The scene's haze (docs/rendering.md, "Haze"), over everything that is seen through it. It is thickest
// at the entity's place and below it, and thins up the entity's own Y. A scene has at most one, hidden
// with its layer.
struct HazeComponent
{
	// What is seen where the haze lets nothing through, in nits by colour.
	glm::vec3 color{300.0f, 330.0f, 370.0f};

	// The share of the light through it that it stops a metre, at the entity's place.
	float density{0.01f};

	// The metres up over which it thins by e, 0 for one that is the same at every height.
	float height{0.0f};

	// The share of the sun's and the lamps' light it stops that it sends on, by colour, which shows the
	// light's way through it where the player has light shafts on (docs/rendering.md, "Light shafts"):
	// 0 for a haze that is seen by its own light alone.
	glm::vec3 albedo{0.0f};

	// It fills the box a shape of box is, by the entity's transform, a room's, and there is none
	// outside.
	bool boxed{false};

	friend bool operator==(const HazeComponent &, const HazeComponent &) = default;
};

enum class FogShape
{
	Box,
	Ball
};

// Fog where an artist puts it (docs/rendering.md, "Fog placed by hand"): the box or the ball a shape
// is, by the entity's transform, which it moves and hides with. A scene may have many.
struct FogComponent
{
	FogShape shape{FogShape::Box};

	// What is seen where the fog lets nothing through, in nits by colour: the light that comes to it
	// from all round, and its glow.
	glm::vec3 color{300.0f, 330.0f, 370.0f};

	// The share of the light through it that it stops a metre where it is thickest.
	float density{0.5f};

	// As HazeComponent::albedo: the sun's and the lamps' light in it, by colour.
	glm::vec3 albedo{0.9f};

	// A box's soft edges, from 0 for a sharp face to 1 for one that it thins to from the middle: at its
	// +X, +Y and +Z faces, kFogEdge if not given; and at those opposite, the same if not given. A ball
	// has none to give: it thins all the way out.
	std::optional<glm::vec3> edge{};
	std::optional<glm::vec3> edgeOpposite{};

	// How uneven it is, from 0 to 1, the metres across the largest of its billows, and the metres a
	// second they drift along the entity's axes.
	float noise{0.5f};
	float noiseSize{1.0f};
	glm::vec3 drift{0.0f};

	// Its density over time, as a light's lumens are animated: a leak that starts and stops.
	std::optional<LightAnimation> animation{};
};

inline constexpr float kFogEdge = 0.5f;

// Runtime: the share of its density a game has a fog at, over what the scene says: a vent that opens, a
// bay that empties.
struct FogLevelComponent
{
	float share{1.0f};
};

// What a fog's density is at a moment, its animation and its level together.
float FogDensityAt(const FogComponent &fog, const FogLevelComponent *pLevel, const LightMoment &moment);

// The scene's colour grade (render/ColourGrade.h): a .cube's table over the display's colours, after
// the tonemap and under the UI, by a strength from 0 (none) to 1 (the table's grade). A scene has at
// most one; without one, or while its table loads, the frame is shown as tonemapped. When the grade
// changes (its table or its strength) and blend is above 0, the renderer cross-fades from what was
// shown to the new grade over that many seconds, once the new table is in, the old one showing
// until then; 0 changes it at once.
struct ColourGradeComponent
{
	std::string lut;
	float strength{1.0f};
	float blend{0.0f};

	friend bool operator==(const ColourGradeComponent &, const ColourGradeComponent &) = default;
};

// A body's atmosphere (docs/rendering.md, "Atmospheres and rings"): air over the surface of the
// sphere the entity's mesh draws, which scatters the sun's light towards the camera, as a limb about
// the body seen from space and a haze over its surface, and reddens the sunlight that reaches the
// surface at the terminator. Single scattering by Rayleigh (the air) and Mie (haze), each of a
// density falling off exponentially with height; the surface's radius is the mesh's, the
// transform's smallest scale. SI units: metres, and per metre at the surface for the coefficients.
// The defaults are Earth's, as Hillaire has them (2020), which the haze of another world is a change
// of.
struct AtmosphereComponent
{
	// Above the surface, where the air is taken to end.
	double height{100000.0};
	glm::vec3 rayleigh{5.802e-6f, 13.558e-6f, 33.1e-6f};
	float rayleighHeight{8000.0f};

	// Mie scattering, and its extinction, which is scattering and absorption both and is not less
	// than it.
	float mie{3.996e-6f};
	float mieExtinction{4.44e-6f};
	float mieHeight{1200.0f};

	// The phase function's anisotropy, from -1 to 1: towards 1, the glow about the sun is tighter.
	float mieAnisotropy{0.8f};

	friend bool operator==(const AtmosphereComponent &, const AtmosphereComponent &) = default;
};

// A body's rings (docs/rendering.md, "Atmospheres and rings"): a flat annulus of ice and dust in
// the plane of the body's equator, the transform's XZ plane, between two radii from its centre in
// metres. Its bands and gaps are drawn from the seed; the opacity is the densest band's, the share
// of the light behind it that it stops. Lit by the sun, in the body's shadow, and casting its own
// onto the body.
struct RingsComponent
{
	double innerRadius{0.0};
	double outerRadius{0.0};
	glm::vec3 color{0.8f, 0.74f, 0.64f};
	float opacity{0.8f};
	std::uint32_t seed{1};

	friend bool operator==(const RingsComponent &, const RingsComponent &) = default;
};

// What a particle does where it meets a surface that the camera sees (docs/rendering-effects.md,
// "Particles that land"): goes on through it, which costs nothing, goes out, bounces off, scatters and
// dies on it, slides along it until it is held, or stays where it touched it until it goes out.
enum class ParticleLanding : std::uint8_t
{
	Pass,
	Die,
	Bounce,
	Slide,
	Stick,
};

// Where a particle leaves another in the emitter its own names: each time it comes down on a surface,
// or where it goes out, of its age or its landing.
enum class ParticleLeaving : std::uint8_t
{
	Landing,
	Death,
};

// How an emitter's particles look so far through their life, from 0 to 1.
struct ParticlePoint
{
	float at{0.0f};

	// The diameter in metres.
	float size{0.1f};

	// rgb: linear colour, a: luminance in nits.
	glm::vec4 color{1.0f, 1.0f, 1.0f, 0.0f};

	// The share of what is behind it that it hides, at its middle.
	float opacity{0.0f};

	friend bool operator==(const ParticlePoint &, const ParticlePoint &) = default;
};

// The most points an emitter's particles go through (particles.glsl's kMostParticlePoints).
inline constexpr std::size_t kMostParticlePoints = 6;

// An emitter's particles drawn as one strip through them all, each to the one born after it and the
// last to the emitter (docs/rendering-effects.md, "Ribbons"): the trail of what moves.
struct ParticleRibbon
{
	// The seconds of its trail that its material's picture covers, before it is laid again.
	float repeat{1.0f};

	friend bool operator==(const ParticleRibbon &, const ParticleRibbon &) = default;
};

// An emitter's particles drawn as small models, lit and casting shadows as any model does
// (docs/rendering-effects.md, "Debris").
struct ParticleDebris
{
	// A virtual path to a model, whose meshes are shared out among the particles: each as it lies on a
	// floor, Y up. A particle's size is how far across its mesh's bounds are.
	std::string model;

	// The most a particle turns as it flies, in radians a second.
	float tumble{8.0f};

	// The most of its size any is without, from 0 to 1: at random from none of it to that.
	float sizeJitter{0.0f};

	friend bool operator==(const ParticleDebris &, const ParticleDebris &) = default;
};

// A particle emitter (docs/rendering-effects.md, "Particles"): sprites simulated on the GPU, born about
// the entity's position and sent along its -Z, as a spot shines, within a cone, then slowed by drag,
// and drawn in the transparent pass as discs facing the camera that fade towards their edges. Each
// is born with the first colour and size and dies with the end ones, mixed linearly over its life.
// It adds light, its colour times its nits, and hides its
// opacity's share of what is behind it; with an albedo it is lit as well, by the sun, the clusters'
// lights and the sky, as a small dusty sphere would be.
//
// Particles are at rest in the frame of the entity named, its position and its turn: by default the
// emitter's own, so they keep to it as it moves and turns, as a nozzle's glow does. A vehicle's
// exhaust, left behind as it flies, is in the frame of what it flies by. Presentation's alone, as a
// mesh is: nothing the simulation decides waits on one.
struct ParticleEmitterComponent
{
	// Particles a second while it is active, and how many at once when it is first drawn active and
	// each time pulses goes up, which the game counts.
	float rate{10.0f};
	std::uint32_t burst{0};
	std::uint32_t pulses{0};

	// The cue a burst answers besides, by its name or one above it, empty for none: a cue of no entity,
	// or of the emitter's own or one it is beneath (Scene::PulseEmitters). An emitter that is not
	// active bursts for nothing else.
	std::string burstOn;

	// Runtime: how long before now the last pulse was, in seconds, so its particles are where they
	// would be by now whatever the frame rate.
	double pulseAge{0.0};

	// Seconds each lives, and the share by which each is shortened at random, from 0 to 1.
	float lifetime{1.0f};
	float lifetimeJitter{0.0f};

	// Metres a second at birth, and the share by which each is slowed at random, from 0 to 1.
	float speed{1.0f};
	float speedJitter{0.0f};

	// The cone's half-angle about -Z, in radians, from 0 (a line) to pi (every way).
	float spread{0.0f};

	// Born anywhere within a sphere of this radius about the entity, in metres.
	float radius{0.0f};

	// The share of its speed each loses a second, as an exponential: 1 is about two thirds.
	float drag{0.0f};

	// What pulls on each, in metres a second squared, along the axes of the frame they are at rest in:
	// [0, -9.81, 0] for sparks that fall in an upright room's. 0 is no pull.
	glm::vec3 pull{0.0f};

	// The share of the scene's wind that reaches them, from 0 to 1: their drag slows them to it and not
	// to rest. 1 for smoke; 0 indoors, and for what has no drag to be carried by.
	float wind{0.0f};

	// How far a picture's top is carried over its foot by a metre a second of the wind, as a share of
	// its height: a flame's, whose bed holds it. 0.2 or so leans one as a camp fire's does.
	float windLean{0.0f};

	// What each does where it meets a surface the camera sees.
	ParticleLanding landing{ParticleLanding::Pass};

	// The emitter each leaves a particle in where it lands or goes out, null for none, and the file's
	// id for it (docs/rendering-effects.md, "What a particle leaves"): a spark, a wisp of smoke. What
	// is left there is sent as that emitter's own are, along its entity's -Z; it sends none itself, so
	// its rate is 0, and its capacity against this one's is the share of these that leave one.
	std::string leavesInId;
	entt::entity leavesIn{entt::null};
	ParticleLeaving leavesAt{ParticleLeaving::Landing};

	// Its diameter in metres at birth and at death.
	glm::vec2 size{0.1f, 0.1f};

	// The seconds of its path behind it that it is drawn out along, in perspective, for streaks and
	// sparks; 0 for a round sprite.
	float stretch{0.0f};

	// rgb: linear colour, a: luminance in nits, at birth and at death.
	glm::vec4 color{1.0f, 1.0f, 1.0f, 1000.0f};
	glm::vec4 colorEnd{1.0f, 1.0f, 1.0f, 0.0f};

	// The share of what is behind it that it hides, at its middle: 0 adds light alone, as a flame.
	float opacity{0.0f};

	// Two to kMostParticlePoints points of its life in place of the size, the colours and the opacity
	// above, each mixed into the next; empty for those.
	std::vector<ParticlePoint> overLife;

	// A strip through them in place of a dot each: its width at each is that one's size.
	std::optional<ParticleRibbon> ribbon;

	// A model each in place of a dot.
	std::optional<ParticleDebris> debris;

	// The picture each is drawn with, a material of the `particle` program (docs/rendering-effects.md,
	// "Particles with pictures"); empty for a round dot.
	std::string material;

	// The share of the light on it that it scatters, by colour: 0 for one that is not lit.
	glm::vec3 albedo{0.0f};

	// The metres over which a particle fades where it nears a surface behind it, so it meets a floor
	// or a wall as a haze rather than a seam: 0 for none. A frame with such an emitter in view draws
	// its transparent draws in a pass of their own, after the opaque pass has resolved its depth.
	float soft{0.0f};

	// The most alive at once: a new particle past it takes the oldest's place.
	std::uint32_t capacity{256};
	std::uint32_t seed{1};
	bool active{true};

	// Started as if it had been running: its first frame active is born a lifetime of its rate, or
	// as much of one as its slots hold, spread through that time, so a smoke column is whole from the
	// first frame shown. Its first burst is spread with them.
	bool warm{false};

	// The entity whose frame the particles are at rest in, null for the emitter's own, and the file's
	// id for it; the entity is runtime state, as an orbit camera's target is.
	std::string frameId;
	entt::entity frame{entt::null};

	// The light whose flicker and colour what they give off goes with, as MeshComponent::glowsWith,
	// null for none: a fire's flames and the lamp that is its light swell as one.
	std::string glowsWithId;
	entt::entity glowsWith{entt::null};
};

// What a field does to the light things within its reach.
enum class ForceFieldKind : std::uint8_t
{
	// Air along the entity's -Z, as a vent or a fan blows.
	Wind,

	// Towards the entity, or away from it by a strength below 0, whatever they weigh.
	Pull,

	// Air round the entity's -Z, as a right hand's fingers go about its thumb, or the other way by a
	// strength below 0.
	Whirl,

	// Air in eddies, each way by turns.
	Turbulence,
};

// A field that pushes light things about an entity (docs/rendering-effects.md, "Fields"), whole within
// half its reach and faded to nothing at its edge. What it is of air carries what has drag, by that
// drag; a pull moves all alike. Presentation's alone, as a particle is: nothing the simulation decides
// waits on one. Particles read it, and clothes.
struct ForceFieldComponent
{
	ForceFieldKind kind{ForceFieldKind::Wind};

	// Metres from the entity, whatever its scale.
	float reach{2.0f};

	// Metres a second, the most its air comes to; of a pull, metres a second squared.
	float strength{1.0f};

	// How far across a turbulence's largest eddies are, in metres.
	float size{0.5f};
	bool active{true};

	friend bool operator==(const ForceFieldComponent &, const ForceFieldComponent &) = default;
};

// A mesh outlined on the screen, and every mesh under it, as one shape (docs/rendering-effects.md,
// "Outlines"): the selected, by a crisp line a pixel wide just outside it, or the targeted, by a soft
// glow that fades out over its width. Either reads at any distance, since both are measured in
// pixels, and is drawn over whatever is about the shape, under the UI. Presentation's alone: the game
// says what is selected or targeted, and marks it.
enum class OutlineStyle : std::uint8_t
{
	Selected,
	Targeted,
};

struct OutlineComponent
{
	OutlineStyle style{OutlineStyle::Selected};

	// rgb: linear colour, a: intensity, in the display's whites: a mark on the screen and no light in
	// the scene, so no exposure changes it.
	glm::vec4 color{1.0f, 0.75f, 0.2f, 1.0f};

	// The glow's width in pixels, from 1 to kMaxOutlineWidth; the selected line is a pixel wide.
	float width{12.0f};
};

// The widest glow: the jump flood (render/PostProcess.h) reaches 31 pixels, and a glow this wide has
// faded to nothing well inside that.
inline constexpr float kMaxOutlineWidth = 24.0f;

// The marks a mesh, and every mesh under it, leaves in the depth target's stencil for the frame's
// later passes (docs/rendering-effects.md, "Masks"): whether it is the cockpit the camera sits in,
// which outlines are not drawn over; whether post-processing leaves it as it is shaded, as a display a
// game draws in the world wants; and five bits that are the game's, for its own passes. The engine's
// third bit, the outlined, follows from OutlineComponent.
struct MaskComponent
{
	bool cockpit{false};
	bool unprocessed{false};

	// Bits 3 to 7 of the stencil, as a number from 0 to 31.
	std::uint8_t game{0};
};

// The most particles an emitter may keep alive at once.
inline constexpr std::uint32_t kMaxEmitterParticles = 65536;

// A camera that orbits another entity. The authored fields are where it starts; the rig and the
// resolved target are runtime state, not written to the scene file.
struct OrbitCameraComponent
{
	std::string targetId;
	double distance{10.0};
	double yaw{0.0};
	double pitch{0.3};
	double minDistance{1.0};

	entt::entity target{entt::null};

	// Braced, so the component can be value-initialised: the rig's constructor is explicit.
	OrbitCamera rig{};
	CameraTransition transition;
	bool placed{false};
};

// Which of a pilot camera's rigs places the camera.
enum class PilotView : std::uint8_t
{
	Chase,
	Cockpit,
	Mounted
};

// Runtime: a camera on a piloted vehicle, which the game adds and the scene file never holds, since
// what it follows is a simulation entity's proxy (SimProxyComponent) that a game makes.
// Every rig follows the target's world transform every frame, so switching between them is a
// transition from where one has the camera to where the other has it, never a swing as the chase
// rig catches up. The target's world transform is interpolated between the simulation's steps, so
// the camera moves as smoothly as the display does. While it has one, a camera's pose is this
// component's rather than its orbit rig's.
//
// The frame is the entity the vehicle flies by, the platform whose frame its physics is in: what the
// sun's shadow grid is fixed to (Render::CameraView::frameOrigin), as an orbit camera's target is.
struct PilotCameraComponent
{
	entt::entity target{entt::null};
	entt::entity frame{entt::null};
	PilotView view{PilotView::Chase};
	ChaseCamera chase{};
	CockpitCamera cockpit{};
	MountedCamera mounted{};
	CameraTransition transition;
};

// Runtime: a cinematic playing on a camera (scene/Sequence.h), which the game adds, binding each of
// the sequence's roles to an entity of the scene, and the scene file never holds. Its update
// (SequenceSystem) runs after the camera rigs and places the camera over where they put it, in the
// player, and removes the component once the sequence has ended, or cannot be played.
struct SequencePlayerComponent
{
	// The sequence file's virtual path, and the entity each role is bound to, which may be none until
	// the player starts (SequenceSystem).
	std::string file;
	std::map<std::string, entt::entity, std::less<>> roles;

	// Seconds into the sequence: set before the first update to start part-way through.
	double time{0.0};

	// What it does at its end, the file's for none. A game that sets Once while it loops has it play on
	// to its end, back to its start first if it is on its way there, and hand the camera back.
	std::optional<SequenceLoop> loop;

	// What the frame shows of it, which the update writes for the game to draw: the fade's colour and
	// amount, the letterbox's bars, how much of the camera is the sequence's, and the sequence's own
	// colour grade (its table's path, empty for none, and its strength) which the same weight blends
	// in over the scene's.
	glm::vec3 fadeColor{0.0f};
	float fade{0.0f};
	float letterbox{0.0f};
	float weight{0.0f};
	std::string gradeLut;
	float gradeStrength{1.0f};

	// The shot's depth of field (SequenceView): its focus in metres, its f-number, and how much of it
	// is shown, 0 for none.
	float focus{0.0f};
	float fNumber{0.0f};
	float depthOfField{0.0f};

	// How long the shot's shutter is open, as a share of the frame, and how strongly its lens flares
	// (SequenceView); and whether the frame is the first of a shot cut to, which nothing before it
	// moved to.
	float shutter{0.0f};
	float flares{0.0f};
	bool cut{false};

	// Whether the shot has hair at its best (SequenceView).
	bool cinematicHair{false};

	// The exposure value the shot holds over the scene's exposure, and by how much, 0 for not at all.
	float exposure{0.0f};
	float exposureHeld{0.0f};

	// Whether a cut to the shot leaves the scene's exposure to adapt as an eye does (SequenceView).
	bool eyeAdapts{false};

	// Where the sequence has the camera, and its field of view, once it has started: the camera's view
	// while the player is on it (Render::ActiveCameraView). The rigs' pose, CameraPoseComponent, is
	// what it blends from and back to, and is never written, so the camera is the rigs' again, or as
	// authored, once the player goes.
	CameraPose pose;
	float verticalFovDegrees{0.0f};

	// Runtime: whether the update has shown its first frame, from which its time runs, and the shot it
	// last showed.
	bool started{false};
	std::size_t shot{0};

	// Runtime: whether it is on its way back to its start, what its first shot blends in from, by how
	// it last came to its start, and its shots' lags.
	bool backward{false};
	SequenceEntry entry{SequenceEntry::Game};
	std::vector<SequenceLag> lags;

	// Runtime: the places far off the camera will be at in the seconds to come (kSequenceAhead), over
	// the scene's terrain if it has one, so that the ground there is ready for a cut (ReadyTerrain).
	std::vector<glm::dvec3> ahead;
};
} // namespace Jettison::Scene
