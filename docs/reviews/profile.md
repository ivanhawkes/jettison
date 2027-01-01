# Review: profile

Reviewed at `c5ac8795`, 2026-12-31, by Astra 6.3 at medium effort.

The recorder keeps nested timings exclusive and separates worker time from the frame total.
The most useful change is to explain what a worker entry proves when diagnosing a hitch.

## Findings

### 5. [docs] [medium] The guide rules out waits that the worker timings cannot exclude

- **Where:** `docs/runtime.md:439-440` and
  `source/engine/profile/include/jettison/profile/FrameEvents.h:26,63-69`
  (`FrameEvent::beside` and the frame boundaries).
- **Now:** The guide says worker events finished during the frame and did not hold it up. A pipeline
  build can finish during the frame limiter's sleep and appear beside the next frame. It can also
  finish while the frame thread is blocked waiting for that very pipeline. The flag alone cannot
  distinguish these cases.
- **Better:** Keep the accounting. Say that worker events are collected between successive calls to
  `EndFrame`, including the limiter's wait. Point readers to the frame thread's `waited for` entry
  for the time lost. Add a test joining a worker between frames and checking its event appears
  once beside the next frame, alongside the existing check that a frame-thread event there is dropped.
- **Checked:** Traced `source/engine/profile/src/FrameEvents.cpp:175-186,190-208` and
  `source/engine/app/src/Application.cpp:2605-2611,2679`. In
  `source/engine/render/src/vulkan/PipelineCache.cpp:235-237,488-493,502-511` the worker ends its
  event before signalling the thread waiting in `Finish`. The suite covers a worker inside a frame
  only (`source/engine/profile/tests/FrameEventsTests.cpp:75-105`).
- **Effort:** small, in the guide, header and frame event tests.

### 6. [yagni] [medium] A public function and a source file exist only to query Tracy in a test

- **Where:** `source/engine/profile/include/jettison/profile/Profile.h:16-17` and
  `source/engine/profile/src/Profile.cpp:5-12` (`IsEnabled`).
- **Now:** The function repeats the public compile definition. Its sole caller checks whether the
  test and library agree on that definition. This leaves a runtime API for a build check.
- **Better:** Remove the function and its translation unit. Keep the agreement check in the build
  by comparing the expected CMake option with the presence of `TRACY_ENABLE` in the test target.
  Keep the zone and plot tests in both configurations.
- **Checked:** `rg -n '\bIsEnabled\b' source ../manifest/source` finds only the declaration,
  definition and `source/engine/profile/tests/ProfileTests.cpp:21-28`. Neither open queue requests
  it. Tracy is public at `source/engine/profile/CMakeLists.txt:16-17`.
- **Effort:** small, in profile, its CMake list, `docs/architecture.md:134-148` and `docs/runtime.md:493`.

### 7. [dry] [medium] Frame times and UI numbers group digits with separate loops

- **Where:** `source/engine/profile/src/FrameEvents.cpp:33,69-77` (`Milliseconds`) and
  `source/engine/ui/src/StringTable.cpp:34-35,124-130,561-575` (`Grouped`, `Number` and `Decimal`).
- **Now:** Both walk whole digits from the right inserting a separator every three places. Each
  owns the group width and its own index arithmetic. Only the UI needs to look up the separator.
- **Better:** Move the UI's `Grouped` to core text. Pass a comma from profile and the translated
  separator from UI. Keep rounding, signs and the decimal point with the callers.
- **Checked:** Searched both source trees for `digits.insert`, `Grouped` and the grouping constants.
  These are the two loops. Keep the frame example in
  `source/engine/profile/tests/FrameEventsTests.cpp:21-33` and check several groups with a
  multi-byte separator in core.
- **Effort:** small, in core text, profile and UI. Both already depend on core.

## Looked at and sound

- The clang-debug build at `-j 5` and profile suite at `-j 4` passed through `scripts/heavy.sh`.
  All eight cases and 19 assertions passed with `JETTISON_PROFILE=OFF`. No connected capture was run.
- Verified both previous fixes. The renderer disables the GPU zone for a null Tracy context, and
  the header and guide explain the client's background work before connection.
- The buffer swap keeps the returned span stable through the next frame until it ends. Nested
  scopes subtract the whole direct child's duration once.
- Static zone names in Jettison and Manifest are literals.
