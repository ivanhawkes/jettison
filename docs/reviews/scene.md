# Review: scene

Reviewed at `f6642c96`, 2026-12-20, by Astra 6.3 at medium effort.

All six earlier fixes hold. The most useful change is to keep the camera orientation valid when a
blend takes the eye through its point of aim. An existing test reaches exactly that frame.

## Findings

### 7. [bug] [high] A straight blend through the subject gives the renderer an invalid camera

**Fixed 2026-12-20.**

- **Where:** `source/engine/scene/src/Sequence.cpp:278-280,299,359-366` (`Aimed`, `PoseAt`, `Blend`),
  `source/engine/scene/src/CameraRigs.cpp:37-42` (`LookRotation`) and
  `source/engine/render/src/SceneView.cpp:22-26` (`ActiveCameraView`).
- **Now:** Blend from ten metres in front of a subject to ten metres behind it, looking at it
  throughout. Halfway through, the eye and target coincide. Normalising their zero difference
  produces NaNs before the fallback for a parallel up vector runs. A rail through its target has
  the same problem. The renderer takes the player's orientation directly.
- **Better:** Keep the point-of-aim blend decided in `docs/decisions.md:1040-1047`. Where the aim
  has no direction, supply a defined forward before applying up and roll. Use the outgoing view's
  forward for a blend and the shot frame's forward for a lone shot. Keep sampling independent of
  previous frames so seeking gives the same result.
- **Checked:** `build/reviews/modules/scene/check20.cpp` gave Z = 0 and quaternion length NaN at
  0.5 s. `source/engine/scene/tests/SequenceTests.cpp:489-496` checks only position there. Check
  for a finite unit quaternion there and during the stationary shot at line 751.
- **Effort:** small, in sequence sampling and its tests.

### 8. [bug] [medium] Elastic easing can turn a valid zoom into a negative field of view

**Fixed 2026-12-20.**

- **Where:** `source/engine/scene/src/Sequence.cpp:286-308,485` (`PoseAt`, `RailPoint`) and
  `source/engine/math/src/Easing.cpp:25-40` (`Ease`).
- **Now:** The rail clamps the eased fraction to its ends. The lens and roll use the unbounded
  result. Both `outElastic` and `outBack` overshoot, so a zoom can cross zero even though both
  ends passed validation. The projection uses the reciprocal tangent of half that angle
  (`source/engine/render/src/Camera.cpp:7-10`).
- **Better:** Clamp the result of `Ease` once in `PoseAt` and use that fraction for the rail, field
  of view, roll and focus. Leave the general easing functions free to overshoot. Check both curves
  during the overshoot and when the camera moves back along the rail.
- **Checked:** In `build/reviews/modules/scene/check20.cpp`, a one-second `outElastic` shot zooming
  from 70 to 15 degrees and focusing from 10 to 1 metre gave −4.44543 degrees and −2.18198 metres
  at 0.15 s.
- **Effort:** small, in the shot sampler and sequence tests.

### 9. [bug] [medium] Starting a sequence drops the rig's field of view even at zero weight

**Fixed 2026-12-20.**

- **Where:** `source/engine/scene/src/SceneSystems.cpp:778-785,801-804` (`SequenceSystem::Update`),
  `source/engine/render/src/SceneView.cpp:17-42` (`ActiveCameraView`) and
  `../manifest/source/apps/client/ClientGame.cpp:1138-1144` (`PlaceMarks`).
- **Now:** Playback reads the rig's position and orientation but always samples against the authored
  lens. A rig with its own zoom jumps to the authored angle on entry and back on removal. Shots
  without a field of view use the wrong lens throughout. Render and Manifest both honour a positive
  rig override outside playback.
- **Better:** Resolve the underlying pose and field of view together in scene. Share that calculation
  with render before it applies a started player's override. Exercise a moving rig with a changing
  zoom at entry, during a shot with no lens override and over the blend back.
- **Checked:** `build/reviews/modules/scene/check20.cpp` set 75 degrees on the rig and 50 on the
  camera. The first frame had weight zero and 50 degrees. The moving rig at
  `source/engine/scene/tests/SequenceTests.cpp:832-841` leaves its override at zero.
- **Effort:** small, in scene, the renderer's view resolver and camera tests.

### 10. [resilience] [medium] A failed disk read leaves the old scene live after unloading

**Fixed 2026-12-20.**

- **Where:** `source/engine/scene/src/Scene.cpp:899-925,932-953` (`Scene::Load`, `LoadText`),
  `source/engine/scene/include/jettison/scene/Scene.h:60-71` and
  `source/engine/app/src/Application.cpp:2024-2031,2052-2056` (`LoadScene`, `ReloadScene`).
- **Now:** The shell calls the game's unloading hook before reloading. If the explicit scene file
  has disappeared, reading throws before `LoadText` clears anything. The old entities and rigs
  survive despite the empty-on-failure contract. A parse error in the same file clears them.
- **Better:** Clear on a failed physical read before rethrowing with the path. Keep the existing
  cleanup for parse and construction errors so each failure clears once. Preserve the distinct
  return of false for an absent optional mounted scene.
- **Checked:** Loaded a camera and tried a missing physical path in
  `build/reviews/modules/scene/check20.cpp`. The camera was still active after the exception.
  The disk case at `source/engine/scene/tests/SceneTests.cpp:415-419` checks only the error text.
- **Effort:** small, in the physical file overload and its test.

### 11. [dry] [medium] Nineteen scene tests maintain their own scratch file handling

**Fixed 2026-12-20.**

- **Where:** Under `source/engine/scene/tests/`, `SceneTests.cpp:267,304,367,415,1090,1182,1254,1335,`
  `1469,1544,1600,1655,1740,1818,1903` and `SequenceTests.cpp:213,618,743,783` (temporary paths).
- **Now:** Both suites construct process-specific paths by hand, use unchecked streams and rely on
  reaching cleanup. A failed assertion can leave a sidecar for a later run with the same process
  ID. Several tests depend on that file being absent at the start.
- **Better:** Use `Test::Scratch` from `source/test/support/include/jettison/test/Scratch.h:10-37`
  for the directory, text and binary writes and removals. Declare it before the worker. Keep the
  actual export through `Scene::Save`. Share the repeated face model and sidecar setup in a fixture.
- **Checked:** `rg -n 'temp_directory_path' source/engine/scene/tests` found the sites above.
  The late and poll cases at `SceneTests.cpp:1544-1648` both start by expecting no sidecar.
- **Effort:** medium, confined to the tests. Scene already links test support.

### 12. [docs] [medium] The sequence loader promises YAML parsing on the wrong thread

**Fixed 2026-12-20.**

- **Where:** `source/engine/scene/include/jettison/scene/Sequence.h:212-215` (`RegisterSequenceLoader`)
  and `source/engine/scene/src/Sequence.cpp:552-557`.
- **Now:** The public contract puts parsing on the main thread. A maintainer relying on it could
  put main-thread state in the reader or defer reflection registration until worker decode.
- **Better:** State that registration prepares the reflection tables on the main thread before the
  worker reads and parses the file. Refer to the shared text loader contract for the thread rules.
- **Checked:** `source/engine/resource/include/jettison/resource/ResourceManager.h:34-42,162-169`
  installs the reader as worker decode with no finish callback. The same wording affects the three
  animation loaders listed in `docs/reviews/animation.md` finding 10.
- **Effort:** small, one public header.

## Looked at and sound

- The clang-debug build and scene suite passed through `scripts/heavy.sh` with CTest at `-j 24`.
  The scratch checks used the same lock and debug libraries. No graphical client was run.
- Decimal shots end and deliver their end cues once. Removing a player restores the fixed camera.
  Short writes preserve the previous export and merged parent cycles fail before installation.
- Tilted turns keep their axis fixed. Clip bindings are checked again after file or entity changes.
  The sidecar tests cover replacement, failure and a reordered model waiting for a new binding.
- Traced proxy placement, built children, rig release and screen handles through the shell, ground
  sample and Manifest client. The planned cabin map in Manifest L106 gives the map rig a likely use.
