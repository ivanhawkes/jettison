# Review: render

Reviewed at `f6642c96`, 2026-12-20, by Astra 6.3 at medium effort.

The module was reviewed in four parts and joined here: device, frame, materials and models. A finding two
parts made is kept once. First come the two high ones: a failed fence wait lets the renderer reuse what
the device still reads (23), and a level that will not upload keeps a fixed-step run waiting (37).

## Findings

### 23. [resilience] [high] A failed fence wait lets the renderer reuse resources still in flight

**Fixed 2026-12-20.**

- **Where:** `source/engine/render/src/vulkan/Renderer.cpp:3095-3118,3164-3166,3290-3293`
  (`Renderer::Render`) and `source/engine/render/src/vulkan/DeviceContext.h:34-43` (`check_vk_result`).
- **Now:** Both fence waits discard their result. If the slot wait fails under memory pressure,
  the renderer immediately frees retired grades, advances both caches and reads back GPU data.
  The image wait comes too late to protect any of that. Its own failure also permits reuse, and a
  failed fence reset still leads to submission. This breaks the ownership and error rules.
- **Better:** Require `VK_SUCCESS` after each wait and the reset. Report device loss through the
  existing fault handler. Stop the frame on any other result, including timeout, with the operation
  and slot in the error. Let teardown wait for the device before releasing the outstanding work.
- **Checked:** In `build/reviews/modules/render-device/probe.cpp:5-11` the third wait returned
  `VK_ERROR_OUT_OF_HOST_MEMORY` after the real wait completed for safety. The offscreen kit run
  went straight on to query readback (`run.log:28-29` in that directory), wrote its screenshot and
  exited successfully. The probe demonstrated continuation without racing an actual GPU write.
- **Effort:** Small. Extend `source/engine/render/tests/InjectedResultTests.cpp:43-87` to refuse each
  call in turn and check that no slot readback or submission follows the corresponding failure.

### 24. [bug] [medium] Losing GPU timestamps makes a benchmark report total wall time per frame

**Fixed 2026-12-20.**

- **Where:** `source/engine/render/src/vulkan/GpuProfiler.cpp:54-62,104-116` (`Init`, `Collect`) and
  `source/engine/app/src/Application.cpp:1898-1907,1919-1942` (`AdvanceBenchmark`, `ReportBenchmark`).
- **Now:** A queue without timestamps leaves the sample count at zero. Failed query reads silently
  discard samples too. With no samples the shell divides the whole timed interval by one, regardless
  of how many frames ran. A partial failure leaves a mean over only the surviving samples.
- **Better:** Always divide a completed run's wall time by its timed frame count. Report unavailable
  GPU timings explicitly. On a failed read, report the result once, handle device loss and mark
  incomplete measurements. Test five timed frames with no timestamps and with one refused read.
- **Checked:** The same probe refused timestamp reads on lavapipe. In
  `build/reviews/modules/render-device/bench.log:116,153`, five frames with zero GPU samples gave
  713.907 ms per frame. The recorded interval divided by five gives 142.781 ms.
- **Effort:** Small. Profiler, shell report and timing tests.

### 25. [bug] [medium] Device choice can prefer a GPU that cannot create the frame targets

**Fixed 2026-12-20.**

- **Where:** Under `source/engine/render/src/vulkan/`, `DeviceContext.cpp:462-505,560-565,733-774`
  (`Unsuitable`, `PickPhysicalDevice`, depth and shadow formats) and `Renderer.cpp:281-284,829-850`.
- **Now:** The display preference runs before checking for sampled float depth with stencil and a
  filterable shadow format. A preferred card missing either wins and then stops start-up, even
  with a usable second device. This reverses the order agreed in `docs/decisions.md:836-840`.
- **Better:** Evaluate the target requirements per candidate. Keep the depth and shadow formats
  and a common supported multisample count for the actual attachment formats and usages. Give
  the candidate a specific refusal if any is missing. Use the winning values in `Renderer::Init`.
- **Checked:** `build/reviews/modules/render-device/format.cpp` removed just the sampled-image bit
  for D32_SFLOAT_S8_UINT on lavapipe. The shell logged the device as usable and selected it, then
  exited with “failed to find supported format” (`format.log:7-20`). Traced the second-device case
  through the single call to `ChooseDevice`. Test a preferred card with that bit clear beside a
  usable one and check both automatic selection and an explicit request for the first.
- **Effort:** Medium. Candidate probing, target creation and device-choice tests.

### 26. [tests] [medium] The final two frames can escape the smoke test's GPU comparisons

**Fixed 2026-12-20.**

- **Where:** `source/engine/render/src/vulkan/Renderer.cpp:341-349,2860,3105-3109,3844,4434-4439`
  (`Finish`, pending checks and `CollectPassTimings`) and
  `source/engine/app/src/Application.cpp:1134-1161,1669-1672` (`RunFrameLoop` and verdict).
- **Now:** Only reuse of a slot compares its cluster and meshlet readbacks. The shell copies both
  totals before draining the timestamps. That drain reads only timings and Finish saves only
  screenshots. A disagreement confined to either final slot never reaches the verdict.
- **Better:** Share the completed slot checks between normal reuse and the final drain. Run the
  drain before copying any totals. Keep the pending flags so a second drain counts nothing twice.
- **Checked:** Traced the two slots from `Renderer.h:105` through both pending flags and their only
  consumers. A two-frame offscreen test with cluster checking enabled should count two comparisons
  after draining and still two after draining again. No smoke run was made.
- **Effort:** Small. Renderer, shell shutdown order and an offscreen test.

### 27. [simplify] [medium] Swapchain recreation rediscovers queues and waits for the device twice

**Fixed 2026-12-20.**

- **Where:** Under `source/engine/render/src/vulkan/`, `DeviceContext.cpp:413-455,464,576,691,956`
  (`FindQueueFamilies` and `WaitOnWindowResized`), `Renderer.cpp:1474-1477`, `Swapchain.cpp:51-73,157-168`
  and `Swapchain.h:52-70,117-125,139-146`.
- **Now:** Probing each candidate rewrites the context's graphics index. Logical device creation,
  command pool creation and every swapchain creation repeat the search. Only the families used
  to create the device matter. Recreation also waits for device idle both before and after the
  window wait, with no submission between them.
- **Better:** Retain the chosen pair and use it for queues, pool and sharing mode. Keep the idle
  wait after the window wait. Keep surface limits local to creation and derive the actual count
  from the images. Drop the unused queue member, count pointer, limit getters and size predicates.
- **Checked:** Traced all four searches. Ran
  `rg 'Get(Min|Max)ImageCount|GetImageCountAddress|IsMinimised|IsWindowSizeValid|m_indicies'`
  over both source trees and open cards. Only the declarations matched. Preserve the fresh surface
  capabilities query on resize and test differing graphics and present families.
- **Effort:** Small. Device context, swapchain and the renderer's recreate call.

### 28. [bug] [medium] Saving a translucent UI layer makes it brighter

**Fixed 2026-12-20.**

- **Where:** `source/engine/render/src/vulkan/OverlayRenderer.cpp:468` and `:587`, `Prepare` and
  `LayeredRecording::Run`, and `assets/shaders/overlay.frag:77` and `:83`, `main`.
- **Now:** An sRGB attachment stores the encoding of premultiplied linear light. The byte copy into
  a UNORM texture preserves that encoding. On reuse the shader expects an encoded colour multiplied
  by alpha, divides by alpha and decodes again. A coloured box shadow can glow too brightly, including
  the amber shadow in `source/test/content/ui/screen-gauges.rml:16`.
- **Better:** For sRGB layers, sample the saved image as sRGB and mark it as already premultiplied in
  linear light. Convert it to the overlay's encoded premultiplied convention before tinting, handling
  zero alpha explicitly. Keep the existing UNORM path. Compare direct and saved draws at partial alpha.
- **Checked:** On llvmpipe, `build/reviews/modules/render-frame/alpha.cpp` drew RGBA (128, 0, 0, 128)
  over black on a screen. The same screenshot pixel's red channel rose from 188 to 241 after saving
  and reusing the layer. `source/engine/render/tests/ScreenRendererTests.cpp:300` uses opaque green,
  for which both conventions agree.
- **Effort:** Medium. Saved texture format, overlay draw constants, shader and pixel test.

### 29. [bug] [medium] A skipped resize frame can lose a box shadow until the UI rebuilds it

**Fixed 2026-12-20.**

- **Where:** `source/engine/render/src/vulkan/Renderer.cpp:3151` (`Render`),
  `source/engine/render/src/vulkan/OverlayRenderer.cpp:441` (`Prepare`) and
  `source/engine/ui/src/RmlInterfaces.cpp:682` (`SaveLayerAsTexture`).
- **Now:** During a live resize a second out-of-date acquire can return before either overlay runs.
  RmlUi already holds the texture handle. The next layout clears the one list containing the save.
  Later draws name a texture with no CPU texels and no GPU copy, so Prepare silently skips them.
- **Better:** When either overlay contains a layer save, use the existing bounded acquisition retry
  for frames that must draw. If a frame can still be skipped, invalidate the affected callback textures
  before the next layout. Test two out-of-date results followed by success and a draw using the saved ID.
- **Checked:** Traced `source/engine/ui/src/UiSystem.cpp:106` and the pinned RmlUi sources under
  `build/clang-debug/_deps/rmlui-src/Source/Core/`. `GeometryBoxShadow.cpp:236` saves the layer and
  `TextureDatabase.cpp:50` skips regeneration while the handle exists. No windowed run.
- **Effort:** Medium. Acquisition, overlay save detection and a resize regression.

### 30. [bug] [medium] Shader reload leaves cluster bounds and static screens stale

**Fixed 2026-12-20.**

- **Where:** `source/engine/render/src/vulkan/Renderer.cpp:3029` (`ReloadChangedPrograms`) and
  `:3722` (`RecordClusterBounds`), `source/engine/render/src/vulkan/ScreenRenderer.cpp:215` (`Prepare`).
- **Now:** Reload refreshes environment bakes but leaves two other shader results cached. A rebuilt
  `cluster_bounds` can leave light assignment using the old bounds until the projection or grid changes.
  A new overlay shader reaches the HUD while a stationary screen still shows the old image.
- **Better:** Reset the cached cluster view when `cluster_bounds` rebuilds. Invalidate each screen's
  drawn revision after a successful rebuild of `overlay`, `overlay_gradient` or `overlay_filter`.
  Keep the visibility check so hidden screens catch up when next seen.
- **Checked:** Traced successful rebuilds from `source/engine/render/src/vulkan/PipelineCache.cpp:76`.
  Neither cache key includes the program. Test a reload with fixed projection and screen revision,
  checking for one fresh dispatch and redraw, then none. No live shader edit run.
- **Effort:** Small. Reload handling and a screen invalidation method, plus regression tests.

### 31. [docs] [medium] The ray tracing decision gives the wrong deformed vertex stride

**Fixed 2026-12-20.**

- **Where:** `docs/decisions.md:519` (J51) and `docs/rendering.md:1321` (the deform pass).
- **Now:** The decision directs the acceleration structure build and refit to read positions every
  24 bytes. The tangent now occupies the next 16 bytes. Following the decision would read the first
  tangent as the second position.
- **Better:** Amend J51 to record the tangent and point J42 and J47 to `sizeof(GpuDeformedVertex)`
  for the stride. Keep the decision to share the deformation buffer.
- **Checked:** `source/engine/render/include/jettison/render/FrameData.h:210` asserts 40 bytes and
  `assets/shaders/include/frame.glsl:93` specifies ten floats. The rendering guide agrees.
- **Effort:** Small. Decision record only.

### 32. [bug] [medium] GPU scheduling decides which clusters lose lights when the list fills

**Fixed 2026-12-20.**

- **Where:** `assets/shaders/cluster_lights.comp:50-62`, `main`, and
  `assets/shaders/include/lighting.glsl:484-488,540-543`, `ShadeSurfaceSunlit` and `ShadeVolume`.
- **Now:** Each cluster reserves indices with an atomic add. The last reservations get a partial
  list or none, which both shading loops take as complete. Invocation order can therefore change
  which surfaces and volumes lose light even with a fixed camera. The CPU check reports overflow
  but skips the membership check (`source/engine/render/src/Clusters.cpp:149-159`).
- **Better:** Keep the agreed average of 32 entries per cluster (`docs/decisions.md:812`). Mark
  any cluster whose whole list did not fit. In both shading loops, use a shared lookup that visits
  all frame lights in index order for marked clusters and lets attenuation reject distant lights.
  Teach the heat view and CPU check the marker. Compare shading with a deliberately small list
  against the same frame with room for every index.
- **Checked:** In `build/reviews/modules/render-materials/grid.cpp`, `ClusterBoundsOf` and
  `LightReachesCluster` counted 1,114,068 indices against 884,736 available. I used an 8 × 8 grid
  of point lights 2 m apart at view z = −5 m, each reaching 50 m, at 1920 × 1080 with a 60° vertical
  field of view and depths 0.1–2000 m. I measured demand on the CPU and traced the loss in GLSL.
  I did not measure frame-to-frame variation on the GPU.
- **Effort:** Medium, across assignment, shading, diagnostics and the cluster tests.

### 33. [bug] [medium] Narrow spotlights lose most of their intensity on axis

**Fixed 2026-12-20.**

- **Where:** `source/engine/render/src/Clusters.cpp:127-132`, `PackLight`, and
  `assets/shaders/include/clusters.glsl:176-180`, `SpotAttenuation`.
- **Now:** Packing floors the difference between the cone cosines at 0.001 before taking its
  reciprocal. For a narrow cone even the centre can fall short of one, then the shader squares
  the reduced value. The scene accepts these angles (`source/engine/scene/src/Scene.cpp:444-452`).
- **Better:** Pack the outer cosine and the reciprocal of the actual gap. Subtract the outer
  cosine before scaling. Use a hard cutoff when the cosines round to the same value and keep
  point lights at full strength. Test the axis, both boundaries and the falloff between them.
- **Checked:** With inner and outer angles of 0.01 and 0.02 radians, the production packing and
  attenuation functions returned 0.03998047 on axis in `grid.cpp`. The existing check uses 0.2
  and 0.5 radians (`source/engine/render/tests/ClusterTests.cpp:281-298`).
- **Effort:** Small, in the CPU and shader light layout, attenuation and cluster tests.

### 34. [bug] [medium] Sheared UVs turn the clearcoat normal away from its baked direction

**Fixed 2026-12-20.**

- **Where:** `assets/shaders/include/gradient_tangent.glsl:13-24`, `GradientTangent`, called by
  `PrincipledLobes` in `assets/shaders/mesh.frag:207-218`.
- **Now:** For a secondary clearcoat UV set the shader follows the surface gradient of U. On a
  sheared chart this differs from increasing U while holding V fixed, the tangent used by the
  cook. A tilted normal then moves the highlight. This breaks the agreement with MikkTSpace
  described in `docs/rendering.md:646-648` even on one flat triangle.
- **Better:** Invert the UV derivative matrix. For the U direction use
  `(dpdx * duvdy.y - dpdy * duvdx.y) * sign(det)`, project off the normal and normalise. Use the
  corresponding V direction for the bitangent sign. Guard singular charts and test a shear with
  both screen orientations.
- **Checked:** In `grid.cpp` I compared `Geometry::GenerateTangents` with the GLSL compiled as C++.
  On the unit XY triangle with +Z normals and UVs (0,0), (1,0), (1,1), the cook gave (1,0,0)
  and the shader (0.707107,0.707107,0), a 45° difference. Both signs were positive. The rotation
  and reflection cases in `source/engine/render/tests/BrdfTests.cpp:955-977` keep the axes orthogonal.
- **Effort:** Small, in the shared shader helper and BRDF tests.

### 35. [bug] [medium] Texture streaming can decode a new cook using the old header

**Fixed 2026-12-20.**

- **Where:** `source/engine/render/src/vulkan/MaterialCache.cpp:101-115,129-130,1180-1186`,
  `LoadTexture` and `StreamTextures`, and `source/engine/render/src/Texture.cpp:365-418`,
  `DecodeKtx2Levels`.
- **Now:** The stream keeps the mount and path. If a recook replaces the file before a finer
  request and reload has yet to run, the range read gets the replacement's bytes. The decoder
  combines them with the original header, format description and level index. Matching layouts
  can silently publish new texels under old colour metadata. Changed offsets can fail the read.
- **Better:** Retain the original `Vfs::FileInfo` in `TextureSource` and use `ReadRangeOf` for
  initial and later reads, as in `source/engine/render/src/vulkan/ModelMeshlets.cpp:172,481`.
  Keep the resident levels on a mismatch until reload replaces the resource.
- **Checked:** Traced both readers. `source/engine/vfs/tests/PackTests.cpp:568-576` covers the
  difference between the two VFS calls. `source/engine/render/tests/MaterialCacheTests.cpp:648`
  removes a file. Add a case replacing it with a same-layout cook between requests and verify
  that only reload makes the new colours visible. I did not reproduce the replacement in render.
- **Effort:** Small, in the cache, its source record and streaming tests.

### 36. [dry] [medium] Three texture budget tests repeat the same loading and accounting setup

**Fixed 2026-12-20.**

- **Where:** `source/engine/render/tests/MaterialCacheTests.cpp:402-486,543-619,678-756`,
  the three budget cases and their local `settled`, `chain` and `stream` helpers.
- **Now:** Each case stages the grid texture, builds a triangle, waits for the initial loads,
  decodes a reference chain and looks up streams. The repeated setup obscures the order of reads
  and budget changes that distinguishes the cases. The masked material repeats the byte sum at
  line 899. Lines 300–310, 427–437, 567–577 and 704–714 repeat the triangle already at lines 125–137.
- **Better:** Use `Triangle()` and a file-local fixture for the staged heads, initial wait and
  stream lookup. Share the reference mip byte sum across all four cases, keeping it independent
  of the production planner. Leave each draw, budget change and completion check in its test.
- **Checked:** Compared the `Model::FromMeshes` calls and the local lambdas above. The three tests
  differ in when room becomes available or is taken, which the fixture need not control.
- **Effort:** Small, confined to the material cache tests.

### 37. [resilience] [high] A failed level upload can stall fixed-step runs indefinitely

**Fixed 2026-12-20.**

- **Where:** `source/engine/render/src/GeometryBudget.cpp:139` (`PlanLevels`),
  `source/engine/render/src/vulkan/ModelCache.cpp:426,475-503` (`Streaming`, `LoadLevels`) and
  `source/engine/app/src/Application.cpp:1707-1740,1894-1896` (`Tick`, `AdvanceBenchmark`).
- **Now:** The cache reports the planned growth as busy even when the upload throws. A visible indexed
  model asks again each frame. Under sustained device memory pressure the same upload and warning
  repeat, fixed-step time stays still, screenshots never get a quiet frame and benchmarks stay in warm-up.
- **Better:** Count successful growth towards the wait. After a failed change, hold that model at its
  actual level count with `LevelUse::fixed` until the resource or available budget changes. Replan before
  spending space a failed reduction was meant to release. Test that streaming settles on the old level.
- **Checked:** In `retry20.cpp` on llvmpipe I injected `VK_ERROR_OUT_OF_DEVICE_MEMORY` on level submissions
  for frames 7–16. All ten kept one of two levels and reported busy. Frame 17 loaded the second and
  frame 18 cleared busy. I traced the waits in the application loop.
- **Effort:** Medium, in the cache, budget planning and injected failure tests.

### 38. [bug] [medium] A waiting model can stay indexed after a page owner goes idle

**Fixed 2026-12-20.**

- **Where:** `source/engine/render/src/vulkan/ModelCache.cpp:134-140,221-223,397-399,454` (`Upload`,
  `BeginFrame`, `Stream`, `LoadLevels`) and `source/engine/render/src/MeshletResidency.cpp:28-29,128,241`
  (pinned placement and page requests).
- **Now:** Upload evicts owners already idle. When a new view replaces the old one, the previous owner
  can still be recent. Later retries only try placement. Within the byte budget, eviction then depends
  on streamed page requests filling the pool. The old model is out of view and the indexed replacement
  cannot issue those requests. Its pinned pages can wait forever.
- **Better:** After resolving the frame's draws, check whether a wanted model still lacks pinned slots.
  Discount slots already retiring and evict an idle owner if needed. Do this outside the placement loop
  since `Retire` also edits the waiting list. Keep the existing wait for frames in flight.
- **Checked:** In `idle20.cpp` a one-slot cache switched from asteroid-small to asteroid-chunk at frame
  20. With no streamed requests the replacement was still waiting and indexed at frames 39 and 650.
  `source/engine/render/tests/ModelUploadTests.cpp:180` covers an owner left idle before the switch.
- **Effort:** Medium, in the cache and the model upload test.

### 39. [speed] [medium] Uploaded models retain storage for discarded morph deltas and images

**Fixed 2026-12-20.**

- **Where:** `source/engine/render/src/vulkan/Model.cpp:385-392,597-606` (`Model::Upload` and morph
  reordering) and `source/engine/render/src/vulkan/ModelCache.cpp:61` (`DecodeBaseColors`).
- **Now:** Assigning `{}` to each vector selects empty initialiser-list assignment. On this build the
  vectors keep their allocations for the model's lifetime. This can leave a large face mesh's entire
  morph allocation on the CPU even when it has only one level, plus encoded images after decoding.
- **Better:** In the single-level branch release both morph vectors by swapping with empty vectors as
  for the vertices. Do the same for the encoded image bytes after decoding. Keep multi-level morph data
  for later uploads.
- **Checked:** With a million real `MorphDelta` entries, `capacity20.cpp` measured size zero but capacity
  for 40,000,000 bytes after the assignments. Replacing the aggregate released that capacity. This
  measures storage reserved by the vector, not process memory returned to the operating system.
- **Effort:** Small, confined to the two release sites.

### 40. [bug] [medium] The first burst after an idle frame loses the emitter's velocity

**Fixed 2026-12-20.**

- **Where:** `source/engine/render/src/Particles.cpp:184-187,243-247,257-260,272` (`ParticlePool::Update`)
  and `assets/shaders/include/particles.glsl:152-169` (`SpawnParticle`).
- **Now:** An idle frame saves the position and marks the GPU slots for clearing. On the next update
  that same flag overwrites the saved position with the current one. The first burst starts at a
  single point with zero inherited velocity even when the emitter has been moving steadily.
- **Better:** Track whether a previous position exists separately from whether the slots need clearing.
  Reset motion on first sight or a change of reference frame. Test a moving emitter pulsed after idle
  and check both the inherited velocity and the clear flag.
- **Checked:** `check20.cpp` moved an inactive emitter through 0, 2 and 4 m in a fixed reference frame
  at 0.1 s intervals. Pulses at 2 and 4 m inherited 0 and 20 m/s respectively. Both had 2 m as their
  previous position.
- **Effort:** Small, in emitter state and particle tests.

## Looked at and sound

**Device.**

- The clang-debug build and render suite passed through `scripts/heavy.sh` with CTest at `-j 24`.
  All 252 cases passed in 38.62 s. The default loader also logged PowerVR enumeration failures.
  The extra probes used lavapipe alone, offscreen.
- Rejected one-off uploads release staging and destination allocations. Model level buffers share
  one submission. Resize checks the size after each event and leaves on close.
- Reset excludes pending warm-up slots and the shell collects the last timed slots before reporting.
  A required test device now fails the fixture on start-up failure. The separate Tracy fallback
  issue is recorded in `docs/reviews/profile.md` finding 3.
- The game UI and dev tools share font validation. Manifest enters through `RunRenderApplication`.
  Vulkan handles stay inside render.

**Frame.** The clang-debug build and the render suite passed through `scripts/heavy.sh` with CTest at `-j 24`
(67.50 seconds). The three failing probes above were separate from that suite.

Mirrored batches set the front face for depth and colour, and the cone test keeps the outward axis.
The light cut uses view depth. The deform test checks stretched normals against the posed face.
Program polling waits for sibling stages to settle. The first opaque copy now changes layout inside
the frame command buffer. An offscreen outlined glass box reached both transparency and outlines.

**Materials.** The debug build and the render suite passed through `scripts/heavy.sh` with 252 cases and no skips.
I checked the earlier fixes for off-axis lights, embedded texture fallback, repaired material
programs, lighting rebakes and grade strength changes. The rotated and reflected UV cases still
agree with the cook. Manifest enters through `RunRenderApplication` in
`../manifest/source/apps/client/main.cpp:133` and needs no separate material implementation.

**Models.** The clang-debug build and the render suite passed with `scripts/heavy.sh` and 24 test jobs (38.55 s).
The probes are under `build/reviews/modules/render-models/`. Device checks used llvmpipe, so hardware
mesh shader execution remains unverified.

I checked upload rollback, retirement across reloads, shared meshlet headers and revision checks on page
reads. The morph scatter preserves target order. Trail bounds retain earlier births and the slot clear
prevents expired particles returning. The earlier fixes in this part of the render review are present.
