#pragma once

#include <entt/entt.hpp>
#include <glm/glm.hpp>

#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include <jettison/animation/BlendSpace.h>
#include <jettison/animation/ClipFile.h>
#include <jettison/animation/ClothFile.h>
#include <jettison/animation/ControlFile.h>
#include <jettison/animation/ControlRig.h>
#include <jettison/animation/Rig.h>
#include <jettison/resource/ResourceManager.h>
#include <jettison/scene/Components.h>
#include <jettison/scene/Sequence.h>

namespace Jettison::Jobs
{
class WorkerPool;
}

namespace Jettison::Scene
{
// A still thing's place in its holder, from the transform an entity there would have as its child.
StillPlace StillPlaceOf(const TransformComponent &transform);

// Makes an entity of each of a holder's still things of the model at that index in its components,
// which are parts of a group (StillPartsComponent), and takes the model from them.
void TakeOutModel(entt::registry &registry, entt::entity holder, std::size_t model);

// An event of a clip crossed in a frame (Animation::ClipEvent): the entity whose ClipPlayerComponent
// played it, or whose model's player or layers did, and the event's name, for the game to hear: a
// clamp closing, for a sound.
struct ClipEventFired
{
	entt::entity player{entt::null};
	std::string name;
};

// What clothes are seen from: where, the tangent of half the view's height as an angle, whether the
// picture cut since the frame before, and whether they move at all, by the player's setting.
struct GarmentView
{
	glm::dvec3 from{0.0};
	double tangent{1.0};
	bool cut{false};
	bool moving{true};
};

// The presentation phase's scene update: rotation animations and clip players advanced, each model
// posed from its rig and each clip file's clip sampled onto the entities bound to it
// (NodePoseComponent), then every world transform composed in double precision. A model's rig loads
// through the resource manager (RigComponent); until it is ready the entity has no
// SkeletonComponent, and the renderer does not draw it, since the rig is what places the mesh within
// its file. A clip the rig does not have is reported once, and the model is posed at rest; so is what a
// control file asks for that is not there: a clip, an event of a clip, or a value the game has not set
// (Animation::ValuesComponent) a second after the control began. A blend
// space a model's player, layer or control file names is loaded likewise and played at the entity's
// Animation::LocomotionComponent, a still one for none, the rest until it is in. A model with
// control rigs beside it, <name>.body.rig and <name>.head.rig for <name>.glb (Animation::ControlRig),
// loads them likewise, and once they and its rig are in each entity drawing it has them bound to its
// rig (Animation::ControlRigComponent) and driven each frame on the workers, after its layers. A
// line's lip-sync clip is played by its control file's voice rule while the entity says it
// (Animation::SpeechComponent), a line the model has no clip for leaving the face as it is, and an
// entity's limbs and look its control file names are sent to its Animation::PoseTargetsComponent's. A
// model's clip event named hold:<tag> holds the tag on the entity, and release:<tag> lets one hold go
// (Animation::kHoldTagEvent), which its control reads the next frame. A still model
// (StillThingsComponent) is posed at rest, once for each revision of its rig. The garments models have
// are stepped after it, by UpdateGarments on the workers (Animation::GarmentsComponent), each as the
// skin has it until its cloth's file is in. Last, each entity of a layer the scene hides is tagged
// HiddenComponent (Scene::SetLayerVisible).
class SceneUpdateSystem
{
  public:
	// The rigs and the clip files are read from the resource manager, which outlives the system;
	// without one, no model is posed and no clip played. The entities' own transforms are composed on
	// the workers, which outlive it too, when it has them, as its rigs are posed, and on the caller
	// otherwise: the same result either way.
	explicit SceneUpdateSystem(
	    Resource::ResourceManager *pResources = nullptr, Jobs::WorkerPool *pWorkers = nullptr)
	    : m_pResources{pResources}, m_pWorkers{pWorkers}
	{
	}

	SceneUpdateSystem(const SceneUpdateSystem &) = delete;

	SceneUpdateSystem &operator=(const SceneUpdateSystem &) = delete;

	// Appends the clip events crossed this frame to events, if given: the models' first, in the order
	// of the rigs, then the clip files' players', and for each the order played. seconds is the
	// presentation's time, by which the eddies clothes are blown in go round as the particles' do.
	void Update(
	    entt::registry &registry, float deltaTime,
	    std::vector<ClipEventFired> *pEvents = nullptr) const;

	// After Update, and after whatever places the camera: the garments of all it posed, from where each
	// wearer stood to where they are placed now, in the air of the fields about them. Someone within a
	// room (RoomComponent, or a model's) is carried by it and its air with them, so that the clothes
	// feel only how they move in it. seconds is the presentation's time, by which the eddies clothes
	// are blown in go round as the particles' do.
	//
	// Those small in the view have them as the skin does, and come to the other way over half a second,
	// or at once where the picture cuts. One of the small a frame is stepped all the same, in turn, so
	// that a cut to them finds their clothes hung. With no view everyone is close.
	void UpdateGarments(
	    entt::registry &registry, float deltaTime, double seconds = 0.0,
	    const GarmentView *pView = nullptr) const;

  private:
	// Says what a control file asks for that the entity it plays on cannot give: clips its rig lacks
	// and events they lack, looked for once a revision of either, and values the game has not set.
	void CheckControl(
	    Animation::AnimationControlComponent &control, const RigComponent &rig,
	    const MeshComponent &mesh, const Animation::ValuesComponent *pValues) const;

	Resource::ResourceManager *m_pResources;
	Jobs::WorkerPool *m_pWorkers;

	// The entities with a transform and their own transforms by entity index, kept from frame to
	// frame so they are not allocated again each one.
	mutable std::vector<entt::entity> m_entities;
	mutable std::vector<glm::dmat4> m_locals;

	// The rigged entities, and whether each is left to be posed after the workers, kept likewise.
	mutable std::vector<entt::entity> m_rigged;
	mutable std::vector<std::uint8_t> m_rigsLeft;

	// The models drawn by an entity with no rig, each reported once.
	mutable std::set<std::string> m_unrigged;

	// Each clip file a player has named, loaded as it is first named and held while the system
	// lives: a handful of small files a game, which a rig built again plays without waiting. A cache,
	// so an update that fills it is still const.
	mutable std::map<std::string, Resource::Held<Animation::ClipFile>, std::less<>> m_clipFiles;

	// Each control file an entity has named (Animation::AnimationControlComponent), held likewise.
	mutable std::map<std::string, Resource::Held<Animation::ControlFile>, std::less<>> m_controlFiles;

	// What CheckControl has said, so a crowd playing one file says each fault of it once.
	mutable std::set<std::string> m_controlFaults;

	// Each blend space a player, a layer or a loaded control file's rule has named, held likewise.
	mutable std::map<std::string, Resource::Held<Animation::BlendSpace>, std::less<>> m_blendSpaces;

	// Whether any model posed wears a garment, and whose turn it is of those small in the view.
	mutable bool m_dressed{false};
	mutable std::size_t m_smallTurn{0};

	// Where each entity with a room stood as garments were last stepped, whose air is carried with it.
	mutable std::map<entt::entity, glm::dmat4> m_roomsWere;

	// Each cloth a garment has named, held likewise.
	mutable std::map<std::string, Resource::Held<Animation::Cloth>, std::less<>> m_cloths;

	// A rigged model's control rigs: its body's and then its head's, those of the two beside it
	// (Animation::kBodyRigExtension), none for most models; and the revision of the model's rig they
	// were looked for at, as a recook may add or remove one. A file added or removed on its own, which
	// no handle sees, is found by looking again, at the paths that exist, once per resource poll
	// (ResourceManager::ChangeChecks).
	struct ControlRigFiles
	{
		std::uint32_t revision{0};
		std::uint64_t checks{0};
		std::vector<std::string> paths;
		std::vector<Resource::Held<Animation::ControlRigFile>> files;
	};

	// Each rigged model's, by the model's path; held likewise.
	mutable std::map<std::string, ControlRigFiles, std::less<>> m_controlRigs;
};

// What an entity's control file has it doing, a line each, for the dev tools and the console: each of
// its layers' state or rule and how long it has been in it, with the changes before and why; the tags
// held; and the values set, with those its file asks for that the game has not. None without a control.
std::vector<std::string> DescribeControl(const entt::registry &registry, entt::entity entity);

// The presentation phase's camera rigs: each OrbitCameraComponent follows its target's world
// position (so it runs after the world transforms) and writes the camera's CameraPoseComponent,
// through any transition it is in.
void UpdateOrbitCameras(entt::registry &registry, double deltaTime);

// After the orbit cameras: each PilotCameraComponent's rigs follow their target's world transform,
// and the one its view names writes the camera's CameraPoseComponent, through any transition, over
// whatever the orbit rig wrote. A camera whose target has gone is left where it was.
void UpdatePilotCameras(entt::registry &registry, double deltaTime);

// An event of a sequence crossed in a frame: the camera whose SequencePlayerComponent played it, and
// the event's name, for the game to give a meaning, and the entity of the role it comes from, null for
// none.
struct SequenceEventFired
{
	entt::entity camera{entt::null};
	std::string name;
	entt::entity entity{entt::null};
};

// After the camera rigs: each SequencePlayerComponent's sequence advanced by the frame's time and
// sampled over the pose its camera's rigs left (or its authored one), into the player's pose with its
// field of view, which the camera is seen from, and what the frame shows of it into the player. A
// sequence is loaded through the resource manager as a player first names it, and held while the
// system lives; until it is in, and until each role it names is bound to an entity with a world
// transform, the player waits at its time, so a game may bind what it does not show yet. A file that
// fails, a role the sequence names and the player has no binding for at all, or, once it has
// started, an entity bound that is gone, is reported once and the player removed, the camera left to
// its rigs; so is a player whose sequence has ended. One that loops (SequenceLoop) turns at its ends
// until the player is removed, or the game sets it to play once: its events are heard each time round,
// on the way there and not on the way back. While a player's time is within a tag track's
// span, the role's entity holds the tag (Cues::HoldTag), from what the players have on each update, so
// a player removed by anything lets its tags go on the next; one held on is held before it is let go,
// so it is taken once and let go once. A light track's lights are lit likewise (LightLevelComponent),
// and given back to the scene on the update after, or left at what the track holds them at.
class SequenceSystem
{
  public:
	explicit SequenceSystem(Resource::ResourceManager &resources) : m_resources{resources}
	{
	}

	SequenceSystem(const SequenceSystem &) = delete;

	SequenceSystem &operator=(const SequenceSystem &) = delete;

	// Appends the events crossed this frame to events, if given, in the order of the cameras and,
	// for each, the order crossed. The aspect is the frame's, its width over its height. The time is
	// the frame's presentation time where flashing is held down, none where it is not: the lights and
	// the fade are then eased (Math::Calmed), and the arcs and the events are as they were.
	void Update(
	    entt::registry &registry, double deltaTime, std::vector<SequenceEventFired> *pEvents = nullptr,
	    double aspect = SequencePlay{}.aspect, const std::optional<double> &calmAt = std::nullopt);

  private:
	Resource::ResourceManager &m_resources;
	std::map<std::string, Resource::Held<Sequence>, std::less<>> m_sequences;

	// The glTFs the sequences' shots take a camera from, by their paths.
	std::map<std::string, Resource::Held<Animation::Rig>, std::less<>> m_cameras;

	// The tags the players held on the last update, and on which entities, let go on the next.
	std::vector<std::pair<entt::entity, std::string>> m_held;

	// The lights the players lit on the last update, each with what it is held at after, if it is.
	struct Lit
	{
		entt::entity entity{entt::null};
		std::optional<SequenceLightLevel> held;
	};
	std::vector<Lit> m_lit;
};
} // namespace Jettison::Scene
