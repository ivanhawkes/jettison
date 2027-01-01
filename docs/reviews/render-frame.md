# Review: render-frame

Reviewed at `c5ac8795`, 2026-12-31, by Astra 6.3 at medium effort.

The frame tests cover individual effects well. The most urgent fix is to refresh every view's colour
grade before it draws, since a second camera can keep sampling an image the renderer has freed.

## Findings

### 41. [bug] [high] A second view keeps the old colour grade after its image is freed

**Fixed 2026-12-31.**

- **Where:** `source/engine/render/src/vulkan/Renderer.cpp:2495-2497,3169-3173,3205-3213,6233-6235`
  (`WritePostSets`, `UpdateGrade`, `StageGradeTable`, retirement), `:7047,8311` (both output paths).
- **Now:** All views bind the shared tables when created. Replacing one marks only the window's two
  sets stale and only the window refreshes them. A screen or right half already drawing gets the new
  strength with the old table. Two frames later the old view can be destroyed while those sets still
  refer to it, including in a submission made after retirement began.
- **Better:** Mark both turns of every live view stale on replacement. Refresh the current turn of
  each view about to draw after the slot wait, including a camera returning after several frames.
  Keep the other turn untouched until its own wait.
- **Checked:** On llvmpipe, `build/reviews/modules/render-frame/probe.cpp:9-21` gave identical cameras
  a solid red grade after five frames. The centres were (255, 0, 0) and (240, 240, 240)
  (`probe-out.log:97,108-110` there). I stopped before destruction and traced the later lifetime.
- **Effort:** Small. Renderer and a grade change in `source/engine/render/tests/ViewTests.cpp:365`.

### 42. [bug] [medium] Removing a lamp can leave the renderer reporting loading indefinitely

- **Where:** `source/engine/render/src/vulkan/Renderer.cpp:5930,6236,6261-6262` (`Streaming`, `Render`),
  `source/engine/render/src/vulkan/PipelineCache.cpp:247-265,289-307,337` (`Take`, `FitLights`,
  `ReloadChanged`) and `source/engine/render/src/vulkan/PipelineCache.h:312-315` (`Making`).
- **Now:** Remove the last shaped lamp while its pipelines build. With no other lighting features,
  the frame stops calling FitLights. Take collects only initial builds. The completed rebuild stays
  queued and counts as loading until another feature appears or a shader poll collects it. Release
  disables that poll by default. A benchmark in warm-up keeps waiting.
- **Better:** Collect completed rebuilds every frame, even with an empty feature mask. Calling
  FitLights unconditionally suffices. Keep its existing check for new bits before starting work.
- **Checked:** In `build/reviews/modules/render-frame/vanish.cpp:663-682` I removed the tube light
  after releasing the held workers. Streaming stayed true for 12 frames and cleared when I added
  a tube again (`vanish.log:108-114`). Traced the poll and wait in
  `source/engine/app/src/Application.cpp:1405,2388-2394,2924-2926` and the default in
  `source/engine/resource/include/jettison/resource/ResourceManager.h:105-108`.
- **Effort:** Small. Frame start and the existing held-worker test.

### 43. [speed] [medium] A 20 Hz camera can rebuild every static instance buffer on every picture

- **Where:** `source/engine/render/src/vulkan/Renderer.cpp:3021,6068-6081,6211` (`CreateViewRenderers`,
  `CollectView`, `PlanViews`), `source/engine/render/src/vulkan/ViewState.h:41` (`kViewTurns`) and
  `source/engine/render/src/vulkan/StillRenderer.cpp:146-165,197-236` (`BeginFrame`, `Takes`).
- **Now:** Each camera owns a cache. Its entries expire by window frame number before the camera
  asks for them. At 60 frames a second the default camera draws every third frame, beyond the
  two-frame limit. Even unchanged arrays are copied, spatially grouped, bounded and uploaded again.
  This defeats the one upload described in `docs/rendering.md:355`.
- **Better:** Evict after collection, once this picture's arrays have renewed their frame numbers.
  Keep the existing fence age for entries no longer wanted.
- **Checked:** `build/reviews/modules/render-frame/still.cpp:9-24` gave the same 1,000 places to a
  two-slot renderer on frames 0, 3 and 6. The owner count rose from one to two each time
  (`still.log:55-64`). Only insertion takes that reference and writes the buffer. No timing claim.
- **Effort:** Small. StillRenderer and a test with gaps between pictures.

### 44. [bug] [medium] A lighting rebuild can silently consume an unrelated shader edit

- **Where:** `source/engine/render/src/vulkan/PipelineCache.cpp:296-300,396-426` (`FitLights`, `Start`)
  and `source/engine/render/src/vulkan/ProgramFiles.cpp:180-186,197-201,218-244` (`Locate`, `Record`,
  `TakeChanged`).
- **Now:** Between the two polls that settle a shader edit, the first shaped light can cause every
  graphics pipeline to read its stages again. Each read resets the watched revision before Start
  decides whether the program uses lighting. An unlit program keeps its old pipeline and the next
  poll sees its new file as unchanged.
- **Better:** Record whether a pipeline uses the lighting constant when building it. Skip unrelated
  slots before reading files. Keep the polling baseline separate from incidental reads so a new
  variant cannot consume a pending edit either.
- **Checked:** `build/reviews/modules/render-frame/fit.cpp:6-15` used the suite's line shader and
  file timestamp change. With FitLights between polls the second returned no programs and the
  pipeline handle stayed the same (`fit-out.log:54-57`). The ordinary reload case passed.
- **Effort:** Medium. Pipeline build metadata, file tracking and the reload test.

### 45. [bug] [medium] Two camera feeds can show different frames depending on draw order

- **Where:** `source/engine/render/src/vulkan/Renderer.cpp:6187-6197,7028-7055` (`PlanViews`,
  `RecordViews`, `RecordViewOutput`) and `source/engine/render/src/vulkan/ScreenRenderer.cpp:557-569,647`
  (`RecordView`, `RecordOne`).
- **Now:** Two cameras set to draw every frame can see one another's screens. The first reads the
  previous picture and writes its new one straight onto its screen. The second then sees the new
  picture. Reversing their order changes which feed lags. J146 promises the last picture for both
  (`docs/decisions.md:697-702`, `docs/rendering.md:259`).
- **Better:** Record all the views through their final scene passes before writing any camera
  pictures onto screens. Keep the barriers between views and publish the pictures before the HUD.
- **Checked:** Traced the per-view loop and its full barrier. The self-view case in
  `source/engine/render/tests/ViewTests.cpp:228` cannot distinguish the orders. No two-feed run.
  Test a colour change in one room with the cameras created in both orders.
- **Effort:** Medium. Split the output step from view recording and extend the view tests.

### 46. [bug] [medium] Shader reload leaves secondary light bounds and paused film images stale

- **Where:** `source/engine/render/src/vulkan/Renderer.cpp:5976-5979,7580-7592` (`ReloadChangedPrograms`,
  `RecordClusterBounds`) and `source/engine/render/src/vulkan/ScreenRenderer.cpp:266,407-408,543-546`
  (picture pipeline, `Prepare`, `DrawAgain`).
- **Now:** Reloading cluster_bounds resets only the window's cached projection. A stationary second
  camera keeps assigning lights with the previous bounds. Reloading screen_picture never requests
  a redraw, so a paused film keeps the old conversion until its picture or overlay changes.
- **Better:** Reset the bounds key on every live view, including those between pictures. Include
  screen_picture in the programs that invalidate screen images.
- **Checked:** Traced the per-view key in `source/engine/render/src/vulkan/ViewState.h:564` and the
  film revision in `source/engine/video/src/Films.cpp:175-176`. The overlay reload test passed.
  Repeat it for a fixed picture and check one bounds dispatch per view after a rebuild.
- **Effort:** Small. Reload handling and screen and view tests.

## Looked at and sound

The clang-debug build at `-j 5` and 14 individual render cases passed through `scripts/heavy.sh`.
The four scratch probes above were separate. GPU checks used llvmpipe, with no window or full suite.

The fence waits and reset are checked, and final slot checks drain once. Saved translucent layers
round-trip correctly. Acquisition retries frames with layer saves. The camera cut, ordinary shader
reload, self-view and unchanged split-screen comparisons passed.
