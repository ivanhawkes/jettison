#pragma once

#include <glm/glm.hpp>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include <jettison/animation/BlendSpace.h>
#include <jettison/animation/Clip.h>
#include <jettison/animation/Components.h>
#include <jettison/animation/ControlFile.h>
#include <jettison/animation/Rig.h>
#include <jettison/cues/Tags.h>

namespace Jettison::Animation
{
// Advances a rotation animation's phase by frameTime seconds, kept inside one turn: the rotation
// is periodic, so the wrap is not visible, and an hour of running costs the precision of the
// first minute.
void AdvanceRotation(RotationAnimationComponent &animation, float frameTime);

// A clip's time moved by delta seconds (its speed by the frame's time, so negative plays it
// backwards), wrapped if it loops and held at an end if not, and the index of each event crossed
// on the way appended to crossed, in the order they were met. Returns the new time.
//
// Playing forwards an event fires as the time reaches it, so one at the start fires on the first
// advance from there; one at the end of a clip that does not loop fires as the end is reached,
// and not again while the clip is held there. Backwards is the mirror: an event fires as the time
// comes back to it, and one at the start as the start is reached. A looping clip's end is its
// start, so an event at either fires as it wraps. A clip passed over more than once in one advance
// fires each event once.
//
// A time outside the clip is taken to the nearer end, or wrapped, before the advance, firing
// nothing: setting a player's time past its clip's end shows the rig at the end without the events
// that would have brought it there.
float AdvanceClip(
    const Clip &clip, float time, float delta, bool looping, std::vector<std::size_t> &crossed);

// What a rig's blend spaces are played by (PoseRig): the files by their virtual paths, null for one
// not loaded, and the velocity they follow, in metres a second on the model's axes
// (LocomotionComponent).
struct BlendInputs
{
	std::function<const BlendSpace *(std::string_view)> find;
	glm::vec3 velocity{0.0f};
};

// Advances the player by frameTime at its playback speed, as AdvanceClip does, a paused player not at
// all, appending the names of the events crossed to events, if given, and writes its pose
// (player.pose): its clip's on the rig, or the rest with nothing covered for no clip or one the rig
// lacks. A change of clipName starts a fade of
// player.fadeTime from the pose the player was in, a fade's part-way included, held as it was then;
// the pose is the two blended, the new clip's weight rising evenly from 0 to 1 over the fade. The
// player's first pose, or one for a rig of another shape, does not fade.
//
// A player with a blend space (docs/characters.md, "Blend spaces") plays it instead, found by
// blends, at their velocity, the rest while it is not loaded; a change of it fades likewise. Its
// samples are weighed at the velocity (BlendWeights) and blended (BlendPoses), each at its time for
// the player's phase (SyncTime), so their sync markers meet. The phase moves at the rate that matches
// the blend's travel to the velocity: each weighed clip's velocity times its current segment's
// length, summed, is the blend's travel a segment, and the phase moves by the velocity's speed over
// that length for a space with a speed axis, or by the velocity's projection on it for one of the
// velocity's parts, a frame that crosses a marker playing on at the next segment's rate; at once
// below a twentieth of a metre a second of travel, the heaviest clip plays at its own rate. The
// playback speed scales it. The heaviest sample, the first of a tie, leads: its events are delivered as
// the phase crosses them, by AdvanceClip's rules for a looping clip, and no other sample's, so a blend
// gives one step a contact and a lead passed on mid-segment delivers from the phase delivered to.
void PosePlayer(
    const Rig &rig, AnimationPlayerComponent &player, float frameTime,
    std::vector<std::string> *pEvents = nullptr, const BlendInputs *pBlends = nullptr);

// Whether the player poses its rig at rest and will until its clip changes: no clip or blend space,
// and no fade.
bool AtRest(const AnimationPlayerComponent &player);

// The numbers a control file's ways ask for (RunControl): those the game set, null for none, and the
// velocity its speed, x, y and z are of (LocomotionComponent).
struct ControlValues
{
	const ValuesComponent *pSet{nullptr};
	glm::vec3 velocity{0.0f};
};

// The changes a layer remembers (ControlLayer::changes): enough to see two states trading places.
inline constexpr std::size_t kControlChanges = 8;

// The control file's choice this frame (docs/characters.md, "Tag-based control"), by the tags held,
// none for no tags: on each of its layers the first rule that holds and plays there, and for each
// shape it sets the first that holds and sets it. A layer whose rule changes is given the rule's clip,
// from its start if it is another clip, or the rule's blend space from its phase's start, and its
// fade, so its player cross-fades as any does
// (PosePlayer), and its weight moves to the rule's over the fade, or is set at once when no rule held
// it and its last clip has faded out, as the clip fades in by itself; a layer no rule holds any more
// fades its clip out over the last rule's fade and keeps its weight. A shape's value moves likewise,
// and how much the control holds it rises to 1 or falls to 0 over the fade. The control is built again
// for another path (control.file, where the caller found file) or revision than it was built for, and
// its first choice after that cuts. Nothing depends on the order the tags were held in.
//
// A voice rule holds only with a pSpeech, given while the entity says a line the rig has a clip for:
// its layer's player is held at that clip and the voice's time, not advanced, so it fires no events,
// and another line's clip cross-fades in over the rule's fade.
//
// A rule's machine starts in its first state, over the rule's fade, each time the rule wins, and from
// then on takes one way out at most a frame: the first of its state's that is open (ControlWay), a
// clip's end or its events those of the last frame posed. The state it leads to is played from its
// start, faded in over the way's fade from the pose shown, a fade part-way included, even where it
// plays what was playing. Built again for a revision of the same file, a layer stays in the state of
// the same machine by their names, its clip where it was, and starts again where the file has it no
// longer.
void RunControl(
    const ControlFile &file, std::uint32_t revision, const Cues::TagsComponent *pTags,
    AnimationControlComponent &control, float frameTime, const SpeechComponent *pSpeech = nullptr,
    const ControlValues &values = {});

// What a character's pose is sent to (PoseRig): its targets, and the control file that names its limbs
// and its look.
struct TargetInputs
{
	const ControlFile &file;
	PoseTargetsComponent &targets;
};

// The rig's pose this frame (docs/characters.md, "Poses, cross-fades and layers"): the player's,
// when there is one, laid over the rest, then the control's layers' over that in order, then the
// game's layers' (ApplyLayer), each player advanced by frameTime (PosePlayer), and the control's
// shapes mixed over them by how much it holds each, into skeleton.pose; then the control rigs', if
// given (below); and from it the mesh poses (Rig::MeshPoses), its pose drivers' correctives from the
// joints as they all leave them, shapeWeights' over the layers' and theirs, the control's and the
// control rigs' wrinkle regions added to them. The
// events its players crossed are skeleton.events, in the order played: the player's, then each
// layer's, a layer of no weight's none. Its players' blend spaces are played by blends, if given, and
// as not loaded if not. Throws as MeshPoses does.
//
// Its targets, if given (docs/animation.md, "Feet, hands and gaze"), are reached over the layers and
// the shapes and under the control rigs, whose correctives so follow the limbs and the neck turned: its
// feet on the ground, its limbs at theirs, and its look turned, each as far as it is held (its fade)
// and within its limits. An eye a control rig turns (BoundControlRig::gazes) is turned by its look
// controls, over their channels and under shapeWeights', and any other by its node.
//
// Each control rig (docs/characters.md, "RigLogic in the engine"), in order, at controlRigs' level:
// its controls from their channels where the pose covers them and where they start elsewhere, with
// shapeWeights' ctrl.<control> over them, evaluated (ControlRigState::Evaluate); the joints it drives
// set on the pose, its shapes' weights on the mesh nodes' of their names, each covered, and its maps'
// weights added to the wrinkle regions named for them as a set value is (wrinkle.<region>). The same to
// the bit for the same pose and controls, whatever other characters do and on whatever thread.
void PoseRig(
    const Rig &rig, AnimationPlayerComponent *pPlayer, AnimationControlComponent *pControl,
    AnimationLayersComponent *pLayers, const ShapeWeightsComponent *pShapeWeights, float frameTime,
    SkeletonComponent &skeleton, const BlendInputs *pBlends = nullptr,
    ControlRigComponent *pControlRigs = nullptr, const TargetInputs *pTargets = nullptr);

// The control rig on the rig it drives, by name (docs/characters.md, "RigLogic in the engine"): each
// control's channel, ctrl.<control>, the first mesh node's with one; each joint's node of its name;
// each shape on every mesh node with one of its name; each map a wrinkle region of a mesh node is
// named for; and each eye MetaHuman's look controls turn, FACIAL_L_Eye by CTRL_expressions.eyeLookUpL
// and its like, with how far each turns it, measured by evaluating the rig with it at 1. What either
// has that the other lacks is left out. revision is the rig file's.
BoundControlRig BindControlRig(
    const Rig &rig, std::shared_ptr<const ControlRig> pControlRig, std::uint32_t revision);
} // namespace Jettison::Animation
