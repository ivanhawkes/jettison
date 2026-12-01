#pragma once

#include <cstddef>
#include <vector>

#include <jettison/animation/Clip.h>
#include <jettison/animation/Components.h>
#include <jettison/animation/Rig.h>

namespace Jettison::Animation
{
// Advances a rotation animation's phase by frameTime seconds, kept inside one turn: the rotation
// is periodic, so the wrap is not visible, and an hour of running costs the precision of the
// first minute.
void AdvanceRotation(RotationAnimationComponent &animation, float frameTime);

// Advances a playing clip by frameTime seconds at its playback speed, wrapping a looping clip and
// clamping one that is not. A clip of no duration, or a paused player, does not move.
void AdvancePlayer(AnimationPlayerComponent &player, float duration, float frameTime);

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

// Advances the player by frameTime and writes its pose (player.pose): its clip's on the rig, or the
// rest with nothing covered for no clip or one the rig lacks. A change of clipName starts a fade of
// player.fadeTime from the pose the player was in, a fade's part-way included, held as it was then;
// the pose is the two blended, the new clip's weight rising evenly from 0 to 1 over the fade. The
// player's first pose, or one for a rig of another shape, does not fade.
void PosePlayer(const Rig &rig, AnimationPlayerComponent &player, float frameTime);

// Whether the player poses its rig at rest and will until its clip changes: no clip, and no fade.
bool AtRest(const AnimationPlayerComponent &player);

// The rig's pose this frame (docs/characters.md, "Poses, cross-fades and layers"): the player's,
// when there is one, laid over the rest, then each layer's over that in order (ApplyLayer), each
// player advanced by frameTime (PosePlayer), into skeleton.pose; and from it the mesh poses
// (Rig::MeshPoses), shapeWeights' over the layers'. Throws as MeshPoses does.
void PoseRig(
    const Rig &rig, AnimationPlayerComponent *pPlayer, AnimationLayersComponent *pLayers,
    const ShapeWeightsComponent *pShapeWeights, float frameTime, SkeletonComponent &skeleton);
} // namespace Jettison::Animation
