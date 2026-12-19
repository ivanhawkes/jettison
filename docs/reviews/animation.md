# Review: animation

Reviewed at `f6642c96`, 2026-12-20, by Astra 6.3 at medium effort.

Both previous fixes hold. The most useful change is to use the same end time for a blend's events
and its pose. Rounding the two separately can double a footstep and leave a counted tag held.

## Findings

### 8. [bug] [medium] A blend can fire the same contact and tag hold on successive frames

**Fixed 2026-12-20.**

- **Where:** `source/engine/animation/src/Playback.cpp:105-117,218-221,456-471` (`LapTime`, `PlayBlend`,
  `SyncTime`) and `source/engine/scene/src/SceneSystems.cpp:519-530` (tag delivery).
- **Now:** The player subtracts two unwrapped times, adds a lap and adds the result to a separately
  wrapped start. That can take the event interval just past the marker where the pose lands exactly.
  The next interval includes its start, so both frames fire the marker. One release then leaves a
  hold outstanding. This breaks the single delivery rule in `docs/characters.md:737`.
- **Better:** Factor out the looping event walk from `AdvanceClip`. Give it the actual wrapped start
  and end, direction and number of wraps, capped once a full lap is covered. For a blend, map each
  phase once to its clip time and lap offset, accounting for the first marker's offset from zero.
  Use that same end for sampling. Check the event list over two adjacent frames in both directions.
- **Checked:** `build/reviews/modules/animation/events.cpp` played a one-second walk at full weight
  with contacts at 0.1 and 0.6 s. From phase 1.875, two 0.0625 s frames ended at phases 0 and 0.125.
  Each reported both `foot.left` and `hold:a` from the single landing at 0.1 s.
- **Effort:** medium, in playback and its blend tests.

### 9. [tests] [medium] The entire suite passes with both cubic tangents ignored

**Fixed 2026-12-20.**

- **Where:** `source/engine/animation/src/Clip.cpp:43-55` (`Sample`) and
  `source/engine/animation/tests/AnimationTests.cpp:362-364,387-391,918-920` (scale and morph tracks).
- **Now:** The scale test uses flat tangents. The morph test samples the last key, which returns
  before interpolation. Losing the authored slopes changes motion between keys without failing either.
- **Better:** Keep the two-second scale interval from 1 to 3. Set the first outgoing X tangent to 2
  and the last incoming X tangent to 1. At 0.5 s expect 1.78125 and at 1.5 s expect 2.59375.
  The unequal slopes and non-unit interval check tangent order, sign and time scaling.
- **Checked:** Linked both test objects with `build/reviews/modules/animation/flat.cpp`, a copy of
  `Clip.cpp` with the tangent multiplier set to zero. All 50 cases and 10,342 assertions passed.
- **Effort:** small, one sampler test.

### 10. [docs] [medium] The public loader contracts put YAML decoding on the wrong thread

**Fixed 2026-12-20.**

- **Where:** Under `source/engine/animation/include/jettison/animation/`, `ClipFile.h:55-58`,
  `ControlFile.h:95-98` and `BlendSpace.h:82-85` (the three loader registrations).
- **Now:** All three promise main-thread parsing. A maintainer following that advice could move
  reflection registration into the first read or use main-thread state in a decoder.
- **Better:** State once that registration prepares reflection on the main thread before the I/O
  worker parses YAML. Refer the other two loaders to that contract.
- **Checked:** `source/engine/animation/src/ClipFile.cpp:203-204`, `ControlFile.cpp:192-193` and
  `BlendSpace.cpp:325-326` register types first. In
  `source/engine/resource/include/jettison/resource/ResourceManager.h:34-42,162-169`,
  `RegisterTextLoader` installs the reader as worker decode with no finish callback.
- **Effort:** small, three headers.

### 11. [docs] [medium] The rig documentation gives callers the wrong space for skinning

**Fixed 2026-12-20.**

- **Where:** `docs/animation.md:131-135` (mesh poses) and
  `source/engine/animation/include/jettison/animation/RigLoader.h:13-17` (`ReadGltfRig`).
- **Now:** The loader promises to refuse multiple mesh nodes and the guide describes joint matrices
  relative to the mesh node. A consumer following it could apply the node transform twice or try
  to invert a zero scale.
- **Better:** Document one or more drawable mesh nodes. Only an unskinned mesh takes its node's
  model-space transform. A skinned mesh gets identity and each joint's model transform multiplied
  by its inverse bind matrix.
- **Checked:** Read `source/engine/animation/src/RigLoader.cpp:219-228,285-286` and
  `source/engine/animation/src/Rig.cpp:232-239` (`MeshPoses`). The three-mesh test in
  `source/engine/animation/tests/AnimationTests.cpp:158-194` also checks zero scale.
- **Effort:** small, the loader header and feature guide.

## Looked at and sound

- The clang-debug build and `ctest -j 24 -R '^animation$'` passed through `scripts/heavy.sh`.
- `MakeSyncGroup` retains static clips and skips coincident marker boundaries. The regressions at
  `source/engine/animation/tests/AnimationTests.cpp:1959-2025` check pose, travel and both contacts.
- Checked interrupted fades, masks, control rig evaluation across threads and the body-to-head
  quaternion handover. Manifest's helm loads the rig and checks for the skeleton before showing it.
