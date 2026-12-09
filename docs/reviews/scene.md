# Review: scene

Reviewed at `8f4b41d4`, 2026-12-09, by Sol at high effort.

Scene round trips, proxy placement and worker posing have good coverage. Fix the cinematic clock
first, because a valid shot duration can keep the player running after its end cue has fired.

## Findings

### 1. [bug] [high] Ordinary decimal durations can leave a cinematic playing forever

**Fixed 2026-12-10.**

- **Where:** `source/engine/scene/src/Sequence.cpp:429` and `:463`, `ReadSequence`;
  `source/engine/scene/src/SceneSystems.cpp:803` and `:833`, `SequenceSystem::Update`.
- **Now:** The loader sums shot durations in double precision. Playback advances through a float clip
  that clamps to the rounded total, then compares the result with the original double total. When
  the float rounds down, the clock can never reach the end. The last shot and its effects retain
  control until someone stops the sequence, even after its end event has fired.
- **Better:** Use the same double clock for advance, event times, sampling and completion. The
  sequence only runs forwards, so it can walk its sorted events between the old and new time.
  Preserve first-frame seeking and delivery of the end event exactly once. Test a duration that
  rounds down and one that rounds up, with an event at each end.
- **Checked:** `build/reviews/modules/scene/probe.cpp` ran a 1.3 s shot for 31 frames at 0.1 s with
  a fresh rig pose each frame. Its end event fired once, but the player stayed at 1.2999999523162842 s.
  The suite's full playback case uses a 5 s total (`source/engine/scene/tests/SequenceTests.cpp:573`).
- **Effort:** Small. The sequence file's runtime representation, playback and the end-of-shot tests.

### 2. [bug] [high] Cinematics leave fixed cameras stuck at the last shot

**Fixed 2026-12-10.**

- **Where:** `source/engine/scene/src/SceneSystems.cpp:793` and `:812`, `SequenceSystem::Update`;
  `source/engine/app/src/Application.cpp:2253`, `StopSequence`;
  `source/engine/render/src/SceneView.cpp:23`, `ActiveCameraView`.
- **Now:** The sequence reads the game's pose from the same component it overwrites. On a camera
  without a rig writing each frame, the previous cinematic pose becomes the next frame's base.
  Blend-out then heads back towards the shot, and ending or stopping leaves the shot's pose in the
  registry. The shell allows any active camera to play a sequence. Manifest's default scene has a
  fixed camera (`../manifest/mods/manifest/scene/main.yaml:6`). This breaks the hand-back described in
  `docs/animation.md:301`.
- **Better:** Store the cinematic pose on the sequence player and keep the rig pose as its input.
  Have the camera view resolver use the cinematic pose while the player has one, then fall through
  to the rig or authored camera when the player goes. Preserve the point-of-aim blend in
  `docs/decisions.md:948`. Test blending to a moving rig, normal completion on a fixed camera and
  removal mid-shot.
- **Checked:** The probe started a fixed camera at Z = 50 m and ran a shot at Z = 10 m with a 0.5 s
  blend-out. The camera stayed at 10 m both after normal completion and when the player was removed.
  The suite supplies a fresh rig pose before each update in its hand-back test
  (`source/engine/scene/tests/SequenceTests.cpp:633`).
- **Effort:** Medium. The sequence system, camera view resolver and shell camera consumers.

### 3. [resilience] [medium] A short write can destroy the previous scene export and report success

**Fixed 2026-12-10.**

- **Where:** `source/engine/scene/src/Scene.cpp:1158`, `Scene::Save`;
  `source/engine/app/src/Application.cpp:1349`, `InitScene` and the `--save-scene` path.
- **Now:** Opening the output truncates the previous file. The stream state is checked before the
  buffer is closed, so a small export can appear to succeed even when the final write fails.
  Exporting over an existing scene on a full filesystem can lose the original.
- **Better:** Write the serialised text through `Core::WriteFileDurably`
  (`source/engine/core/include/jettison/core/File.h:26`). It writes to a sibling file before replacing
  the destination and reports flush failures. Keep a test that starts with a valid destination,
  forces a short write and checks that the old bytes are intact.
- **Checked:** The probe applied a 16-byte process file-size limit. `Scene::Save` returned normally and
  the old 33-byte file became 16 bytes. Under the same limit, the durable helper threw and preserved
  the old file.
- **Effort:** Small. The file-writing entry point and a regression test.

### 4. [resilience] [medium] A reparenting patch can pass scene preflight and fail on the first frame

**Fixed 2026-12-10.**

- **Where:** `source/engine/scene/src/Scene.cpp:552`, `Validate`, and `:874`, `SceneFile::Read`;
  `source/engine/scene/src/SceneSystems.cpp:156`, `ComputeWorldTransform`.
- **Now:** Validation checks that each parent exists and differs from its child. A reparenting patch
  can therefore close a loop between existing entities. The checked file replaces the scene, and
  only the presentation update throws, with neither entity named. Saving the same hierarchy also
  succeeds. This defeats the preflight described in `docs/scene.md:80`.
- **Better:** Follow parent links in the shared file validator and report the IDs in any cycle.
  Check the merged document before a caller commits the replacement. Keep the runtime check for
  parents set by game code. Add a layered read case and a save case for a two-entity loop.
- **Checked:** The probe put a base under its own arm in a patch. `SceneFile::Read` accepted the merged
  file, `Scene::Load` installed it and `SaveText` wrote it. The first update threw a parent-cycle error.
- **Effort:** Small. The shared validator and scene file tests.

### 5. [bug] [medium] A steady turn can wobble about a tilted axis

**Fixed 2026-12-10.**

- **Where:** `source/engine/scene/src/SceneSystems.cpp:94`, `LocalTransform`, especially `:120`
  and `:134`. The axis contract is in `docs/animation.md:43`.
- **Now:** The authored-transform path adds phase times axis to three Euler angles, then composes
  three rotations. Even with an identity authored orientation, this moves points on a tilted axis
  that should stay fixed. The clip and proxy paths already apply the phase as a single axis-angle turn.
- **Better:** Cache the authored turn on its own. After selecting the base rotation from the authored
  transform, clip or proxy, apply one local axis-angle turn before scaling. Test an off-axis marker
  and an on-axis point on a tilted shaft with an authored starting orientation.
- **Checked:** The probe loaded axis `[0.6, 0.8, 0]` and speed 1 rad/s. After 0.1 s, a point one metre
  along the axis had drifted 2.4 mm. The main round-trip case uses only a Y axis
  (`source/engine/scene/tests/SceneTests.cpp:97`).
- **Effort:** Small. Transform composition, a scene test and any reference frame that shows changed motion.

### 6. [bug] [medium] Changing a clip file or its bindings can keep an obsolete validation result

**Fixed 2026-12-10.**

- **Where:** `source/engine/scene/include/jettison/scene/Components.h:259`, `ClipPlayerComponent`;
  `source/engine/scene/src/SceneSystems.cpp:206` and `:582`, `ProblemWith` and `Update`.
- **Now:** The player caches whether it can play by clip name and revision number. Revisions are
  per resource (`source/engine/resource/src/ResourceManager.cpp:373`), so switching files can reuse
  the old answer. Rebinding without changing the name or file revision also leaves the old answer.
  A player can stay idle after a game gives it a clip and bindings it can play.
- **Better:** Include the resolved resource handle, its revision and the bindings in validation.
  Check bound transforms as entities come and go. Keep diagnostics tied to changes in the problem.
  Test two different files at revision 1 and a binding repaired with the same clip selected.
- **Checked:** The probe switched a player from a file without `move` to one with it, both at
  revision 1. Playback stayed at 0 s until the cached check was cleared. The existing binding test
  also changes the clip name (`source/engine/scene/tests/SceneTests.cpp:954`).
- **Effort:** Small. Clip player validation and two scene tests.

## Looked at and sound

- The `clang-debug` build and the `scene` suite passed through `scripts/heavy.sh`.
- Authored transforms and clip phases round-trip independently. Parent transforms keep millimetre
  offsets at orbital distances, and the worker and caller paths agree on the same hierarchy.
- Simulation proxies keep double positions and quaternion turns. A placement takes precedence, and
  removing a proxy restores the authored transform.
- The control rig tests cover sidecar replacement, a failed replacement and a reordered model while
  its new sidecar is still loading. The shell registers the YAML types before worker decodes.
- The local Manifest client uses scene content through the shell. Its source has no direct scene-header
  includes. Jettison's shell, renderer, audio sources, ground sample and belt benchmark use the SDK.
