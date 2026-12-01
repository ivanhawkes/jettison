#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include <jettison/animation/Clip.h>
#include <jettison/animation/Components.h>
#include <jettison/animation/ControlFile.h>
#include <jettison/animation/Rig.h>
#include <jettison/core/StringId.h>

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

// Advances the player by frameTime at its playback speed, as AdvanceClip does, a paused player not at
// all, appending the names of the events crossed to events, if given, and writes its pose
// (player.pose): its clip's on the rig, or the rest with nothing covered for no clip or one the rig
// lacks. A change of clipName starts a fade of
// player.fadeTime from the pose the player was in, a fade's part-way included, held as it was then;
// the pose is the two blended, the new clip's weight rising evenly from 0 to 1 over the fade. The
// player's first pose, or one for a rig of another shape, does not fade.
void PosePlayer(
    const Rig &rig, AnimationPlayerComponent &player, float frameTime,
    std::vector<std::string> *pEvents = nullptr);

// Whether the player poses its rig at rest and will until its clip changes: no clip, and no fade.
bool AtRest(const AnimationPlayerComponent &player);

// Holds a tag once more, a tag by IsTag: it and each of its parents.
void HoldTag(AnimationTagsComponent &tags, std::string_view tag);

// Lets one hold on the tag go; false, and nothing changed, for a tag not held (one only a child of
// it holds included).
bool ReleaseTag(AnimationTagsComponent &tags, std::string_view tag);

// Whether the tag, or a child of it, is held.
bool HasTag(const AnimationTagsComponent &tags, Core::StringId query);

// The control file's choice this frame (docs/characters.md, "Tag-based control"), by the tags held,
// none for no tags: on each of its layers the first rule that holds and plays there, and for each
// shape it sets the first that holds and sets it. A layer whose rule changes is given the rule's clip,
// from its start if it is another clip, and its fade, so its player cross-fades as any does
// (PosePlayer), and its weight moves to the rule's over the fade, or is set at once when no rule held
// it, as the clip fades in by itself; a layer no rule holds any more fades its clip out over the last
// rule's fade and keeps its weight. A shape's value moves likewise, and how much the control holds it
// rises to 1 or falls to 0 over the fade. The control is built again for a revision of the file other
// than its own, and its first choice after that cuts. Nothing depends on the order the tags were held
// in.
void RunControl(
    const ControlFile &file, std::uint32_t revision, const AnimationTagsComponent *pTags,
    AnimationControlComponent &control, float frameTime);

// The rig's pose this frame (docs/characters.md, "Poses, cross-fades and layers"): the player's,
// when there is one, laid over the rest, then the control's layers' over that in order, then the
// game's layers' (ApplyLayer), each player advanced by frameTime (PosePlayer), and the control's
// shapes mixed over them by how much it holds each, into skeleton.pose; and from it the mesh poses
// (Rig::MeshPoses), shapeWeights' over the layers', the control's wrinkle regions added to them. The
// events its players crossed are skeleton.events, in the order played: the player's, then each
// layer's, a layer of no weight's none. Throws as MeshPoses does.
void PoseRig(
    const Rig &rig, AnimationPlayerComponent *pPlayer, AnimationControlComponent *pControl,
    AnimationLayersComponent *pLayers, const ShapeWeightsComponent *pShapeWeights, float frameTime,
    SkeletonComponent &skeleton);
} // namespace Jettison::Animation
