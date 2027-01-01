# Review: animation

Reviewed at `c5ac8795`, 2026-12-31, by Astra 6.3 at medium effort.

All four earlier fixes hold. The first change worth making is to keep each limb's history with
its name when a control file changes. Reordering two feet moved the wrong foot by 28 cm in one frame.

## Findings

### 12. [bug] [medium] Reordering limbs on reload sends the wrong limb towards a target

- **Where:** `source/engine/animation/src/PoseTargets.cpp:252-258,285-289,540-578` (`Hold`, `StandFeet`,
  `ReachTargets`) and `source/engine/scene/src/SceneSystems.cpp:749-778` (control update).
- **Now:** The game sets targets by name. The solver keeps the last target, fade, ground height
  and normal by position in the list. If the count stays the same, a limb moved into another's
  slot inherits its history. An untargeted limb then fades out from the other limb's goal.
- **Better:** Keep the limb name and joint names with each saved state. When the list changes,
  remap matching chains before solving the feet and start new chains empty. Test that swapping
  the two definitions leaves both feet where they were.
- **Checked:** `build/reviews/modules/animation/limbs.cpp:4-14` used the suite's person and feet.
  After 14 frames at 60 Hz with only the left foot targeted, swapping the definitions changed
  the left foot's distance from rest from 224 to 16 mm and the right's from zero to 276 mm.
- **Effort:** small, in the target component, solver and pose target tests.

### 13. [bug] [medium] A change of gait can prevent a timed exit from the enclosing state

- **Where:** `source/engine/animation/src/ControlFile.cpp:406-443` (`MachineLayout::LayStates`) and
  `source/engine/animation/src/Playback.cpp:333-344,391-414` (`PlayState`, `TakeWay`).
- **Now:** Flattening a machine puts the enclosing state's ways first on each inner state.
  Every inner transition clears all their timers, even when the enclosing state and its condition
  persist. A character can stay in ground motion indefinitely while airborne.
- **Better:** Keep the flat list and the one transition per frame decided in `docs/decisions.md:2088-2094`.
  Give each inherited way the identity of its declaring state and way. Carry its elapsed time
  across internal transitions, clearing it on a false condition or exit from that state.
- **Checked:** In `build/reviews/modules/animation/check.cpp:5-18`, ground required 0.125 s airborne
  to fall. Stand and turn alternated with delays of 0.0625 s. After one second continuously
  airborne the layer was still in ground/stand. The nested case in
  `source/engine/animation/tests/ControlMachineTests.cpp:417-465` uses an immediate exit.
- **Effort:** medium, in machine layout, playback and the nested machine test.

### 14. [bug] [medium] Reloading a control file can lose the only event that ends a state

- **Where:** `source/engine/animation/src/Playback.cpp:733-758,786-830,890-905` (`RunControl`, `PoseRig`).
- **Now:** A reload retains the named state and clip time but clears the winning rule. Restoring
  the rule skips `TakeWay` that frame. Posing then overwrites the previous frame's events.
  A non-looping strike waiting for its own `swung` event can remain at its last pose forever.
- **Better:** When the same machine, state and clip continue across a revision, evaluate the
  new ways once against the previous frame's events before posing. Discard those events if the
  source changed. Extend the reload test to cover both cases.
- **Checked:** `build/reviews/modules/animation/check.cpp:19-32` crossed `swung` at 0.25 s.
  With the same file and only the revision advanced on the next frame, the layer was still in
  strike a second later. Without the revision change it reached rest.
- **Effort:** small, in playback and `ControlMachineTests.cpp`.

### 15. [bug] [medium] Cloth near the end of a box can be pushed sideways or refused by the cook

- **Where:** `source/engine/animation/include/jettison/animation/PlacedRod.h:32-47` (`Outside`),
  `source/engine/animation/src/Garments.cpp:336-340` (`KeepOut`),
  `source/tools/cook/Garments.cpp:113-122,248-276` (`NearestRod`, `Starts`) and
  `source/tools/blender/addons/jettison_clothes.py:541-551,872-879` (`Standing.outside`, export check).
- **Now:** Inside a rectangular core both implementations consider only the four side faces.
  Near a flat end this overstates penetration and points the correction sideways. It can also
  put a vertex past the 7 cm refusal threshold when it should only draw a warning.
- **Better:** Include the signed distances to both ends, `-local.z` and `local.z - length`, in
  the inside maximum before subtracting the radius. Return the corresponding axial normal when
  an end wins. Check both ends against known distances in the engine and Blender.
- **Checked:** With the box from `source/engine/animation/tests/GarmentsTests.cpp:188-198`,
  `build/reviews/modules/animation/check.cpp:33-34` measured 100 mm deep towards +Z at Y = 0.999 m.
  The top is at 1.020 m, only 21 mm away along +Y. At 1.001 m it returned 19 mm towards +Y.
  Traced the cook and Blender checks in source.
- **Effort:** small, across the two distance calculations and their tests.

## Looked at and sound

- The clang-debug build at `-j 5` and animation suite at `-j 4` passed through `scripts/heavy.sh`.
- Blend events and sampling now share `PlaceAt`. The tests cover adjacent frames at a contact
  and unequal cubic tangents over two seconds. The worker and skinning contracts were corrected.
- Checked interrupted fades, masked speech, control rig evaluation across threads and Manifest's
  helm and gear layer use. A held gear clip takes its time from the vehicle and fires no events.
