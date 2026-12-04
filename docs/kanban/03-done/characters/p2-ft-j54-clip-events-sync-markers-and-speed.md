---
title: 'Clip events, sync markers and speed'
description: 'Clip events from the cook, clips in step'
date: '2026-12-01'
author: Ivan Hawkes
params:
    completionDate: '2026-12-01'
    due: null
    dependencies: null
    references: null
---

Clip events from the cook, sync markers and clip speed, J54, the characters track's, taking J20's
glTF-clip-events row and J52d's clip-event tags.

<!--more-->

**Checked:** Blender 5.2.3's glTF exporter writes no marker, pose or timeline, and writes an
action's custom properties to its animation's extras with Custom Properties on
(`io_scene_gltf2/blender/exp/animation/action.py`, and a file exported headless); it writes frame f
at f over the frame rate, not slid to 0.

**Authored:** an action's custom property `events`, each name to a time in seconds or a list of
them.

**Read:** `Geometry::GltfFile::Marks` (`ClipMarks`, `ClipMark`) reads a clip's extras' `events` and
`velocity`, events sorted by time then name; events not a name, not empty, to finite times not
negative, or a velocity not three finite numbers, refused naming the file and the clip.

**Rig:** `ReadClip` takes them into `Clip::events`, an event past the last key lengthening the clip,
and `Clip::velocity`; a `hold:` or `release:` event whose tag is not dotted names refused.

**Fired:** `PosePlayer` advances by `AdvanceClip` (`AdvancePlayer` removed), appending the events
crossed; `PoseRig` gathers the player's and each weighted layer's on `SkeletonComponent::events`;
`SceneUpdateSystem` hands them on as `ClipEventFired` after the rigs are posed, the models' before
the clip files', and takes `hold:<tag>` and `release:<tag>` as holds on the entity's
`AnimationTagsComponent` (`kHoldTagEvent`, `kReleaseTagEvent`).

**Found:** `Animation::FindStride` samples a clip at 120 a second as a cycle and follows the feet
the cook settings' `feet` names (`foot.L`, `foot.R` by default): landings where a foot first comes
within a tenth of its rise above its lowest, as `foot.left` and `foot.right` (`kLeftFootEvent`), and
the ground velocity from the middle half of each contact plus each foot's travel over the clip; the
cook tool, which links `animation`, adds them where the clip's own events and velocity give none,
and `Geometry::CookModel` writes each clip's to its extras (`kCookVersion` 16). **Decided**
([decisions](../../../decisions.md#animation-and-cinematics)): an action's custom property in
seconds, no exporter hook; tag events as counted holds, not spans; the stride found in the cook tool
from feet by name.

**Moved:** event delivery from blends to J55, with its sync groups.

**Test content:** `models/walker.glb`, made by `scripts/make-test-models.py` in Blender headless:
hips and two feet walking in place, a one-second Walk, the left foot landing at frame 3 and the
right at frame 15, each planted foot sliding back at 1.2 m/s, its events `cycle` at 0 and
`body.stride` held from 0.25 s to 0.75 s. Exit criterion as met: the animation suite cooks the
walker and plays Walk at 60 frames a second, each event fired within the stretch its frame played
and exactly once a lap through a loop's wrap, twice the speed, a fade in from no clip and a frame of
two and a half laps, and reads a clip's events and velocity from its extras cooked or not, refusing
six malformed and a bad tag; the scene suite hears the walker's events as `ClipEventFired` and holds
and lets go `body.stride`, a control file's rule winning and losing with it, once a lap; the cook
suite finds the walk's contacts at 0.117 s and 0.617 s (0.125 s and 0.625 s known, within a frame of
1/24 s) and its velocity at (0, 0, 1.2) m/s (within 5%), keeps the authored events, swaps the
contacts with the feet named the other way and finds none for feet the rig lacks; the 41 reference
views are unchanged to the pixel ([clip events](../../../animation.md#clip-events), [sync markers
and clip speed](../../../characters.md#sync-markers-and-clip-speed))
