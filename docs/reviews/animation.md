# Review: animation

Reviewed at `9cdcf511`, 2026-12-09, by Sol at high effort.

Clip sampling, pose layering and the RigLogic adapter are in good order. The first fix is to let the scene
run the base player it has now, since a check made when the rig loads can disable that player for the
rest of the run.

## Findings

### 1. [bug] [high] A base player starting with only a blend space stays idle

**Fixed 2026-12-09.**

- **Where:** `source/engine/scene/src/SceneSystems.cpp:192-205` (`CheckClip`) and `:486-497`
  (the player passed to `PoseRig`). `source/engine/animation/src/Playback.cpp:413-449` (`PosePlayer`).
- **Now:** The scene checks the base player's clip name when the rig revision changes, then uses the
  cached answer to decide whether to pass the player to animation at all. A game that gives its base
  player a blend space and leaves the clip name empty gets an error about the empty clip and a rig at
  rest. A valid clip player added after the rig first poses is also ignored. The base player is one of
  the three entry points promised by the J55 decision in `docs/decisions.md:1016-1018`.
- **Better:** Always pass the current player to `PoseRig` and let `PosePlayer` select its clip, blend space
  or rest. Keep the missing-clip diagnostic tied to changes of the selected clip and rig, and skip it for
  an empty name or an active blend space. Add scene tests for a blend-only player and a player added to
  an already posed rig. The existing scene blend test exercises a control layer
  (`source/engine/scene/tests/SceneTests.cpp:1154`).
- **Checked:** `build/reviews/modules/animation/probe.cpp` ran both cases through `SceneUpdateSystem` using
  the real walker. Both player poses stayed empty across updates. The base clip player installed before
  the rig settled advanced to 0.2 s.
- **Effort:** Small. Scene player selection, missing-clip reporting and two scene tests.

### 2. [bug] [high] Matrix-authored glTF mirrors lose their transform before posing

**Fixed 2026-12-09.**

- **Where:** `source/engine/geometry/src/GltfFile.cpp:1737` (`GltfFile::Parse`),
  `source/engine/animation/src/RigLoader.cpp:55-74` (`ReadNode`) and
  `source/engine/animation/src/Rig.cpp:39-44` (`LocalTransform`).
- **Now:** The shared parse asks fastgltf to decompose every matrix node. Its helper takes unsigned column
  lengths for the scale and feeds the reflected basis into a rotation conversion. Animation receives
  that result as TRS, and its own matrix branch calls the same helper. A static mirror with the matrix
  diagonal `[-1, 1, 1, 1]` becomes a stretch and rotation with positive determinant, which changes mesh
  placement and any descendants under that node. The cook keeps the already changed transform.
- **Better:** Keep authored matrices in the shared parse and use them directly for static matrix nodes
  when composing the rig. Keep the TRS path for animation, and use one decomposition that preserves
  reflections if a caller needs TRS from a matrix. Test a mirrored parent with an asymmetric mesh or
  socket before and after cooking, and compare the composed matrix to the authored one.
- **Checked:** `probe.cpp` parsed and posed a mirrored triangle, then cooked, parsed and posed it again.
  Both poses gave determinant +3, where the authored matrix gives -1. Read the pinned fastgltf
  decomposition at `build/clang-debug/_deps/fastgltf-src/include/fastgltf/math.hpp:967-1010`.
- **Effort:** Medium. The shared reader and rig representation, with round-trip tests for pose and cook.

### 3. [bug] [medium] Blend playback uses the old segment's rate after crossing a sync marker

**Fixed 2026-12-09.**

- **Where:** `source/engine/animation/src/Playback.cpp:120-137` (`PhaseRate`) and `:155-173` (`PlayBlend`).
  The segment rate and event delivery decisions are in `docs/decisions.md:1028-1042`.
- **Now:** A frame spends all its time at the phase rate of the segment it starts in. Crossing from a
  short segment into a long one advances the selected clip too far, even at full weight and its own
  authored speed. This shifts foot contacts and makes gait timing depend on frame rate. The event path
  also skips any advance that returns to the same wrapped phase, so a frame that advances exactly one
  lap drops every event.
- **Better:** Spend the frame's time up to each marker at that segment's rate and use the next segment's
  rate for the time left. Keep signed lap travel through wrapping and deliver the leader's events for
  any non-zero travel in its clip time. Test the same elapsed time in one frame and in smaller frames
  across unequal segments, and a whole lap with the same starting and ending phase.
- **Checked:** `probe.cpp` played a clip with 0.25 s and 0.75 s segments at full weight. One 0.1 s frame
  starting at clip time 0.2 s ended at 0.4 s. Ten 0.01 s frames ended at 0.3 s. An exact lap in a 62.5 ms
  frame gave no blend events, while the same lap through `AdvanceClip` gave both.
- **Effort:** Medium. Blend phase advancement and event tests, with the existing gait sweep retained.

### 4. [bug] [medium] A new rule can snap a shape that is still fading out

**Fixed 2026-12-09.**

- **Where:** `source/engine/animation/src/Playback.cpp:598-608` (`RunControl`, shape fade) and `:655-676`
  (`PoseRig`, application of the fade).
- **Now:** Losing a rule clears the winner at once, while the old value still contributes through the
  fading amount. If another rule wins before the fade ends, the value cuts to the new rule's weight
  because the previous winner is empty. The lingering amount applies that cut to the visible shape.
- **Better:** Start the new value's fade from its current value whenever the old amount is still above
  zero. Apply a new value immediately when the amount has reached zero, so a fresh fade-in still has
  a single ramp. Test a rule taking over midway through release and check that a zero-time update
  preserves the rendered weight.
- **Checked:** `probe.cpp` gave a blink a one-second release, then chose a rule setting it to zero
  after 0.1 s. The posed weight jumped from 0.9 to 0 without advancing the frame.
- **Effort:** Small. One transition in `RunControl` and one animation test.

### 5. [bug] [medium] Switching control files can leave the old rules playing

**Fixed 2026-12-09.**

- **Where:** `source/engine/animation/src/Playback.cpp:509-526` and `:544-553` (`RunControl`),
  `source/engine/scene/src/SceneSystems.cpp:510-521` (file selection),
  `source/engine/resource/src/ResourceManager.cpp:373` and `:533-536` (per-resource revision).
- **Now:** A character's control state records the revision and checks the layer and shape counts.
  When code changes its control path to another file with those same numbers, the masks and rule
  indices stay from the old file. A rule at the same index can then leave the previous clip playing
  indefinitely.
- **Better:** Key the built state by the file's virtual path and revision. Reset its derived state on
  either change, with the same first-choice cut a reload uses. Test a path switch between two files
  at revision 1 with matching counts and different clips or masks.
- **Checked:** `probe.cpp` switched between two valid control files, both at revision 1, one layer and
  one rule each. The second chose `Run`, but the layer kept `Walk`.
- **Effort:** Small. The control component, its rebuild check and one regression test.

## Looked at and sound

- The `clang-debug` build and `animation` suite passed through `scripts/heavy.sh` (suite 0.04 s).
- Skinning puts joint matrices in model space and ignores a skinned mesh node's placement, including a
  collapsed scale. The rig and the renderer pair the pose with geometry from the same model stamp.
- The tests cover a player fading again mid-fade, masked layers handing uncovered values back, blend
  summation in every input order and ordinary event delivery across a change of lead.
- RigLogic keeps one state per character with shared immutable behaviour. The suite covers evaluation
  on two threads and a head corrective driven by the body's posed joint.
- The current YAML loaders register their types before scheduling worker decodes, as required by the
  reflection review's fix. The local Manifest tree has no direct animation-header consumers.
