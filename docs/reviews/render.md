# Review: render

Reviewed at `8f4b41d4` (frame) and `b1859184` (device, materials and models), 2026-12-09, by Sol at
high effort.

The render module was reviewed in four parts and joined here: frame, device, materials and models. Each
part's high finding comes first. Of those, a GPU upload that fails but is still published as ready (finding
2) reaches models, textures and bakes alike, and is the one most worth doing.

## Findings

### 1. [bug] [high] Mirrored instances cull their front faces

**Fixed 2026-12-10.**

- **Where:** `source/engine/render/src/vulkan/SceneDraws.cpp:99` (`MakeDraw`),
  `source/engine/render/include/jettison/render/DrawBatches.h:32` (`BatchKey`),
  `source/engine/render/src/vulkan/PipelineCache.cpp:225` (`PipelineCache::Create`), and
  `assets/shaders/include/meshlet_cull.glsl:154` (`MeshletFacesAway`).
- **Now:** An instance can inherit a negative scale from a scene entity or model node. Its transform
  reverses the triangle winding, but it shares the same front-face state as an ordinary instance.
  A single-sided panel can disappear, and a closed mesh shows the inside of its far side. The
  meshlet cone test follows the reversed winding, so the meshlet path needs the same correction.
- **Better:** Record the sign of the composed transform when making the draw and use it to split
  batches by front face. Set that face in the colour and depth pipelines, including the
  double-sided variants whose shaders use `gl_FrontFacing`. Make the meshlet cone test follow the
  corrected winding and retain its existing exemptions for double-sided and non-uniform draws.
- **Checked:** Offscreen on lavapipe with indexed draws, the centre of a front-lit box read
  RGB (254, 254, 254), then (109, 109, 109) when only its X scale was negated. The paired
  `mirror-*.yaml` scenes and captures are under `build/reviews/modules/render-frame/`. The
  meshlet case was traced through the task and mesh shaders.
- **Effort:** Medium. Draw keys, pipeline state, cone classification and reference views with a
  one-sided mesh instanced both ways.

### 2. [resilience] [high] Rejected GPU uploads are published as ready

**Fixed 2026-12-10.**

- **Where:** `source/engine/render/src/vulkan/DeviceContext.cpp:1047` (`BeginSingleTimeCommands`)
  and `:1068` (`EndSingleTimeCommands`), `source/engine/render/src/vulkan/Memory.cpp:132`
  (`CreateDeviceBuffer`) and `source/engine/render/src/vulkan/TextureUpload.cpp:70` (`UploadTexture`).
- **Now:** Command buffer allocation, begin, end, submit and wait all discard their results. A submit
  refused under memory pressure still returns a buffer or image to its caller. A model can discard
  its CPU copy, and a texture can be bound before its texels or sampled layout ever reached the GPU.
  A failed allocation can also send an unset handle to Vulkan. Device loss here bypasses the fault
  report added in J106.
- **Better:** Give the one-off submission an owner that checks each Vulkan result and knows whether
  work reached the queue. Report the operation and asset on failure. Return cleanly to the load
  caller on pre-submit errors, and stop on device loss with the fault report. Keep submitted staging
  and command buffers live until completion or device-loss handling makes cleanup safe.
- **Checked:** `DeviceProbe.cpp` used the real allocator on lavapipe and returned
  `VK_ERROR_OUT_OF_DEVICE_MEMORY` from only the copy's submit. `CreateDeviceBuffer` returned a live
  destination handle. Vulkan specifies that this failure leaves the referenced resources untouched.
  [Vulkan spec](https://docs.vulkan.org/refpages/latest/refpages/source/vkQueueSubmit.html)
- **Effort:** Medium. The one-off command helper, its callers' cleanup and a test for each failure stage.

### 3. [resilience] [high] An embedded texture that cannot load ends the run

**Fixed 2026-12-10.**

- **Where:** `source/engine/render/src/vulkan/MaterialCache.cpp:739` (`EnsureModel`),
  `source/engine/render/src/Texture.cpp:489` (`DecodeImage`) and
  `source/engine/app/src/RenderApplication.cpp:32` (`RunRenderApplication`).
- **Now:** An uncooked model becomes ready with its embedded base colour still encoded. The first
  frame that needs the model's own material decodes and uploads it on the render thread. If the image
  exceeds the decoder's 4096-pixel limit, or the texture table has no slot, the exception escapes
  the frame and closes the app. The decoder's message names an address-derived label such as
  `model-138359955660880-p0`.
- **Better:** Decode the embedded image as part of the model's asset load, and make its GPU upload
  part of loading too. For a recoverable image failure, log the model path and primitive and use the
  white base-colour fallback. Once a model is ready, assembling its material block should only read
  the texture slot already assigned to it.
- **Checked:** In `build/reviews/modules/render-materials/embedded-probe/`, the same uncooked crate
  with a valid 4096 × 4096 embedded PNG drew offscreen. The 8192 × 8192 version reached the draw
  and exited with status 1 and the texture-size error on lavapipe.
- **Effort:** Medium. Model loading, GPU texture ownership and a regression case that keeps drawing
  after an embedded image is refused.

### 4. [bug] [high] Reloading a model into a full pool permanently drops its meshlets

**Fixed 2026-12-10.**

- **Where:** `source/engine/render/src/vulkan/ModelCache.cpp:96` (`Upload`),
  `source/engine/resource/src/ResourceManager.cpp:351` and `:369` (`Finish`),
  `source/engine/render/src/vulkan/Model.cpp:397` and `:429` (`Upload`).
- **Now:** The resource manager uploads the replacement before retiring the previous model. The
  cache tries to reclaim its retired slots during the upload, when the previous model still owns
  its pinned slots. A full pool refuses the new meshlets and the indexed fallback discards their
  prepared data. Once the old slots are freed, the new model stays indexed until another reload or
  eviction. This breaks the replacement order agreed in `docs/decisions.md:576`.
- **Better:** Split indexed upload from meshlet placement. If the old revision's pinned slots are
  needed, keep the replacement's packed meshlets until the indexed upload succeeds and publication
  retires the old model. Attach the meshlets before drawing once those slots can be reused safely.
  Run a regression with capacity for one revision and a second case where the replacement fails to
  upload and the original keeps drawing.
- **Checked:** `probe.cpp` loaded the cooked small asteroid on lavapipe with a one-slot pool, then
  reloaded the same asset through `ResourceManager::ReloadAll`. Revision 2 had only indexed buffers
  while the slot was occupied and after retirement freed it. The suite's idle-model eviction case
  loads a different file and therefore never exercises this ordering.
- **Effort:** Medium. Model upload, cache retirement and a device test.

### 5. [bug] [medium] Local lights disappear towards the edge of the view

**Fixed 2026-12-10.**

- **Where:** `source/engine/render/src/vulkan/Renderer.cpp:2727` (`WriteLights`),
  `assets/shaders/include/lighting.glsl:150` (`ViewDepth`) and
  `assets/shaders/include/clusters.glsl:63` (`ClusterSlice`).
- **Now:** The CPU cuts lights at a sphere 2 km from the camera. The cluster grid ends at a plane
  2 km deep in view space. Off-axis lights can be cut even where their whole reach is in front
  of that plane and inside the view. The cluster check compares assignments after this cut,
  so both sides agree that a missing light was never listed.
- **Better:** Project the light's camera-relative centre onto the camera's forward axis in double
  precision and subtract its radius before comparing with the cluster range. The frustum already
  has that axis in its near plane. Test a light at the edge of the view and another whose sphere
  just reaches across the far plane of the grid.
- **Checked:** The offscreen `light-edge.yaml` fixture puts the light at view depth 1770 m and
  about 2138 m from the camera. At 50 m range its receiver read RGB (0, 0, 0). At 190 m, with
  the light and receiver kept in place, it read (254, 254, 254). The on-axis 50 m light also lit
  its receiver.
- **Effort:** Small. Light collection and a test that covers the CPU cut before assignment.

### 6. [bug] [medium] Skinning tilts normals incorrectly when a joint stretches a surface

**Fixed 2026-12-10.**

- **Where:** `assets/shaders/deform.comp:216` (skinning in `main`) and
  `source/engine/render/tests/DeformTests.cpp:147` (`Reference`).
- **Now:** Skinning transforms the normal with the same linear matrix as the positions and tangent.
  Even for a triangle wholly weighted to one joint, a non-uniform scale then leaves the normal
  pointing away from the deformed face's normal. The depth prepass and material shaders consume
  that same result, so highlights and occlusion follow the wrong direction. The suite applies
  non-uniform scales and uses the same formula as its expected result.
- **Better:** Transform the normal by the inverse transpose of the blended linear transform,
  with a defined fallback for a collapsed basis. Keep transforming the tangent as a direction.
  Add a single-joint, oblique triangle test deriving the expected normal from the posed edges.
- **Checked:** With a joint doubling X, a plane with tangent (1, 1, 0) and normal (1, -1, 0)
  gives a dot product of 3 between the shader's two transformed vectors. With only the CPU
  normal calculation changed to inverse transpose in `DeformNormalsProbe.cpp`, the existing
  lavapipe dispatch differed at all 370 compared vertices.
- **Effort:** Small. The deform shader and its GPU test. Measure the extra work in the deform pass.

### 7. [resilience] [medium] Shader reload reads sibling stages before they settle

**Fixed 2026-12-10.**

- **Where:** `source/engine/render/src/vulkan/ProgramFiles.cpp:197` (`Record`) and
  `:218` (`TakeChanged`), and `source/engine/render/src/vulkan/PipelineCache.cpp:47`
  (`ReloadChanged`) and `:121` (`Create`).
- **Now:** A stage that settles schedules the program even if another stage was first seen
  changing in that poll. Rebuilding reads every stage from disk and resets each file's poll
  state. An ordinary multi-stage rebuild can therefore read a sibling while it is still being
  written, or try a mixture of builds and log a failure. This breaks the two-poll rule in
  `docs/decisions.md:502`.
- **Better:** Delay the affected pipelines until all their changed inputs have settled, including
  the common task stage. Build the affected variants from the same set of staged bytes and keep
  the previous pipelines if any creation fails. Keep poll observations separate from reads so
  a build cannot silently consume a change.
- **Checked:** `reload.cpp` gives the vertex stage two polls and the fragment stage one. The second
  poll schedules the program and a read of both stages, as the cache does, takes the new fragment
  bytes immediately. The third poll reports no change. The probe uses compiled stages and stops
  at the file reader.
- **Effort:** Medium. File tracking and pipeline rebuild, with a test that staggers two stage edits
  and one that changes the shared task stage.

### 8. [simplify] [medium] The first refractive frame waits twice for layouts the pass plan sets

**Fixed 2026-12-10.** The immediate transitions are gone, but not the layout: the opaque pass's draws
sample the copy through the frame set before the copy pass writes it, and with no transition the
validation layer reported VUID-vkCmdDraw-None-09600 in the smoke test's transmission run. The new
image goes from undefined to the sampled layout by a barrier at the start of its first frame's
commands instead, with no submission or wait of its own.

- **Where:** `source/engine/render/src/vulkan/Renderer.cpp:945` (`EnsureOpaqueCopy`) and
  `:756` (`CreatePassList`), `source/engine/render/src/vulkan/PassBarriers.cpp:124`
  (`Translate`), and `source/engine/render/src/vulkan/DeviceContext.cpp:1068`
  (`EndSingleTimeCommands`).
- **Now:** The first refractive frame after start-up or resize submits two layout transitions and
  waits for the graphics queue after each. No command reads the copy before the pass plan's
  first use, which discards the previous contents and transitions all mips from undefined to
  transfer destination anyway.
- **Better:** Allocate the image and view and write the frame slot's descriptor. Let the copy
  pass perform the initial transition through its existing barrier and the transparent pass
  make the populated mips available for sampling. Keep the two plans from the refraction decision
  in `docs/decisions.md:835`.
- **Checked:** Traced the discard flag through `PassList::Compile` and `Translate`. An offscreen run
  toggled the transmission bench's effects on, off and on and made the copy once without a
  validation error. The run used the current transitions.
- **Effort:** Small. Remove the two immediate submissions and run the delayed-refraction smoke
  case with synchronisation validation.

### 9. [bug] [medium] Swapchain recreation can wait past restore or close

**Fixed 2026-12-10.**

- **Where:** `source/engine/render/src/vulkan/DeviceContext.cpp:799` (`WaitOnWindowResized`),
  `source/engine/render/src/vulkan/Swapchain.cpp:160` (`Recreate`) and
  `source/engine/app/src/Application.cpp:1676` (`RunFrameLoop`).
- **Now:** Once the framebuffer is reported as zero-sized, the loop reads its dimensions and waits
  unconditionally. When a restore event made the size usable, the next read sees it and still waits
  for another event. A close request while the size is zero sets GLFW's close flag, which the shell
  can only act on after the resize loop returns.
- **Better:** Let the window wait only while its framebuffer is zero-sized and it is open. Report a
  close to the render loop so it can leave recreation and return to the shell. Keep the existing
  retry rules for an out-of-date swapchain once the framebuffer has a size.
- **Checked:** `DeviceProbe.cpp` wrapped GLFW's size and wait calls. A zero-sized framebuffer restored
  by the first wait reached a second wait with a usable size. A close set during the first wait also
  reached a second wait. These were controlled events on GLFW's null platform.
- **Effort:** Small. The resize wait, recreation callers and scripted restore and close cases.

### 10. [bug] [medium] GPU benchmarks count warm-up frames and miss the final timed frames

**Fixed 2026-12-10.**

- **Where:** `source/engine/render/src/vulkan/GpuProfiler.cpp:104` (`Collect`) and `:173`
  (`ResetMeans`), and `source/engine/app/src/Application.cpp:1884` (`AdvanceBenchmark`) and
  `:1681` (`RunFrameLoop`).
- **Now:** The reset clears sums and leaves unread queries from both frame slots eligible for the
  next mean. The shell then copies the result before draining the final slots. In a two-frame
  offscreen benchmark with both slots in use, the report can say two GPU frames measured while
  both samples are from warm-up. The Renderer panel's reset also takes old samples.
- **Better:** At reset, mark the current slots' samples as belonging to the previous measurement.
  At the end of a benchmark, wait for the outstanding timed slots, collect their queries, then
  take the report. Sample selection should follow the submission that wrote the queries.
- **Checked:** `DeviceProbe.cpp` recorded and finished one lavapipe frame, reset the mean and
  collected the old slot. The count was one with zero new submissions. `queue-trace.log` shows
  query reads two submissions behind and no final drain in the two-frame `kit.yaml` benchmark.
- **Effort:** Small. Profiler slot state, benchmark shutdown and a test of a two-frame run.

### 11. [bug] [medium] The environment keeps old light when a stationary body's appearance changes

**Fixed 2026-12-10.**

- **Where:** `source/engine/render/src/vulkan/Environment.cpp:139` (`CaptureMoved`),
  `source/engine/render/src/vulkan/Renderer.cpp:1711` (`UpdateEnvironment`) and
  `assets/shaders/sky.frag:55` (the capture draw).
- **Now:** When the sky and scene stay in place, the bake checks the sun's direction and the
  bodies' positions and apparent sizes. The capture shader also reads the sun's irradiance and
  the bodies' colour, air and rings. Changing those in place can update the scene and leave
  its reflections and ambient lighting stale indefinitely.
- **Better:** Build the capture's list of at most eight bodies once and compare the inputs the
  bake will use. Keep the movement thresholds and rate limit, and invalidate when light or
  appearance changes. With no sky, reuse the black bake through changes to the sun or bodies.
- **Checked:** `DeviceProbe.cpp` doubled the sun's irradiance and, separately, changed a body's
  albedo at fixed geometry. `CaptureMoved` returned false both times. The shader uses both
  values in the surface lighting term in `assets/shaders/include/body.glsl:62`.
- **Effort:** Small. Capture comparison and tests for changing light and appearance at a fixed view.

### 12. [tests] [medium] Device creation failure can pass the GPU tests with zero assertions

**Fixed 2026-12-10.**

- **Where:** `source/engine/render/tests/DeviceFixture.cpp:16` (`TestDevice::TestDevice`) and
  `source/engine/render/tests/MaterialSampleTests.cpp:265` (material sampling case).
- **Now:** The fixture catches any start-up exception and retries. If both attempts fail, the GPU
  tests return from their bodies. A regression in device feature enabling therefore has the same
  outcome as an absent Vulkan driver, even when a runner explicitly provides lavapipe.
- **Better:** Allow the runner to require a device, and in that mode fail the fixture with the
  start-up reason. Keep device-free runs possible and report their GPU cases as skipped.
- **Checked:** With lavapipe available, `DeviceUnavailable.cpp` made `vkCreateDevice` return
  `VK_ERROR_FEATURE_NOT_PRESENT`. The filtered material sampling test reported one pass and
  zero assertions. The same early return is used by deform, model uploads and overlay rendering.
- **Effort:** Small. The shared fixture and the test runner's lavapipe configuration.

### 13. [simplify] [medium] One model stops the graphics queue for each of its level buffers

**Fixed 2026-12-10.** One staging buffer and one submission for the three; the submission still waits on the queue, whose checking is finding 2's.

- **Where:** `source/engine/render/src/vulkan/Model.cpp:309` (`MakeLevelBuffers`),
  `source/engine/render/src/vulkan/Memory.cpp:132` (`CreateDeviceBuffer`) and
  `source/engine/render/src/vulkan/DeviceContext.cpp:1068` (`EndSingleTimeCommands`).
- **Now:** The vertex, index and stream buffers each allocate staging, record a command buffer,
  submit and wait for the entire graphics queue. The model needs the three results together.
  The same series repeats when the geometry budget changes which levels it keeps.
- **Better:** Record the three copies in one submission with a shared staging allocation and
  a completion fence. Publish the level's buffers together after completion. Keep the pinned-page
  eviction ordering in `docs/decisions.md:576`.
- **Checked:** The three calls all reach the same immediate submission. The offscreen
  `kit.yaml` trace counted 25 immediate submissions and 25 queue waits between the first two
  frame submissions. Those waits took 2.86 ms in total on lavapipe, including the copies themselves.
- **Effort:** Medium. The upload helper and indexed level creation, with a rollback test and a
  before-and-after frame trace on hardware.

### 14. [bug] [medium] Clearcoat normal maps use the wrong tangent basis on rotated UV sets

**Fixed 2026-12-10.** No reference view was added: the probe below, a coat on a turned set beside the same coordinates with a baked frame, was the before-and-after check.

- **Where:** `assets/shaders/mesh.frag:193` (`PrincipledLobes`),
  `source/engine/geometry/src/Cook.cpp:467` (`TangentSet`) and
  `source/engine/render/tests/MaterialTests.cpp:434` (glTF material extensions).
- **Now:** The clearcoat slot samples the UV set it names, but turns that sample into a shaded
  normal using the one mesh tangent, baked for the base normal map or UV set zero. When those UV
  axes differ from the coat's, the highlight points the wrong way. The material test assigns the
  coat a different UV role and checks the binding alone. The cook accepts that arrangement.
- **Better:** Make the coat's tangent frame follow its own UVs. Keep the baked frame where its UV
  set is the coat's, and derive a frame from position and the coat's UV gradients elsewhere.
  Test a rotated coat UV set with the matching rotation of the normal-map vectors.
- **Checked:** The offscreen panels in `coat-probe/` encode the same physical coat normal in two
  UV orientations. The centre read RGB (254, 254, 254) with matching axes and (0, 0, 0) with
  the rotated coat UVs. Giving the rotated panel the corresponding tangent restored (254, 254, 254).
- **Effort:** Medium. Tangent-basis selection in the mesh shader and an offscreen reference case.

### 15. [bug] [medium] A repaired shader can leave its material stuck on fallback

**Fixed 2026-12-10.**

- **Where:** `source/engine/render/src/vulkan/MaterialCache.cpp:495` (`ReloadChangedPrograms`) and
  `:650` (`Refresh`), and `source/engine/render/src/vulkan/PipelineCache.cpp:47` (`ReloadChanged`).
- **Now:** Resolving a material while its program is missing a stage marks the material failed.
  Restoring that stage registers as a shader change, but the pipeline cache has no built variant to
  replace and the material cache's program revision stays put. A corrected descriptor can also be
  skipped if the first failure left no program entry. The material keeps falling back until a
  material or another program revision causes it to resolve again.
- **Better:** Track the input revision for each program that has been requested, including failed
  first loads. Advance it on a settled change to a stage or descriptor and let affected failed
  resolutions retry. Keep any usable pipeline in place while its replacement is being built.
- **Checked:** `MaterialProbe.cpp` used the real caches on lavapipe. Installing the missing fragment
  stage logged a successful reload of zero pipelines, and the binding stayed null. Changing only
  a comment in the material file then produced a binding.
- **Effort:** Medium. Program change tracking and a regression case that repairs only the shader.

### 16. [bug] [medium] Reloading a bake shader leaves its lighting textures stale

**Fixed 2026-12-10.**

- **Where:** `source/engine/render/src/vulkan/Renderer.cpp:3061` (`ReloadChangedPrograms`) and
  `:1711` (`UpdateEnvironment`), and `source/engine/render/src/vulkan/Environment.cpp:190` (`Init`).
- **Now:** Reload switches the pipelines, but the sky and prefilter changes leave the old
  environment cubes in use until a scene or sky change, or enough movement, requests a bake.
  The BRDF and skin lookup tables are built only in `Init`, so a shader rebuild can change the
  shading code while it continues to sample the previous shader's tables for the rest of the run.
- **Better:** Report which programs changed successfully and mark the corresponding cubes or lookup
  table for rebaking. Publish the replacement views after the bake completes. A steady scene should
  pick up a successful bake-shader edit on the next frame as an ordinary shading edit does.
- **Checked:** The offscreen `bake-probe/` run logged a successful red `sky_capture` shader reload.
  The frame stayed pixel-identical. Starting with the new shader changed a sample on the box from
  RGB (31, 31, 31) to (241, 34, 34). The lookup tables' lifetime was checked by tracing their callers.
- **Effort:** Medium. Reload reporting, bake scheduling and frame descriptor updates.

### 17. [simplify] [medium] A grade strength change uploads the same table again

**Fixed 2026-12-10.**

- **Where:** `source/engine/render/src/GradeBlend.cpp:50` (`Update`),
  `source/engine/render/src/vulkan/Renderer.cpp:1647` (`Replace`) and
  `source/engine/render/src/vulkan/TextureUpload.cpp:117` (`UploadGrade`).
- **Now:** Changing only the strength of a grade with a blend allocates a new 3D image, packs and
  stages the table already on the device, and waits for the graphics queue. A strength control
  that updates every frame repeats all of this. A size-65 table copies about 2.1 MiB each time.
- **Better:** For a transition between two strengths of the same table, interpolate the strength
  and sample that image once. Mixing the two graded colours is equivalent to mixing their
  strengths. Keep two table lookups for a transition between different tables.
- **Checked:** `MaterialProbe.cpp` counted 30 calls to replace the table for 30 strength updates
  with its path and revision held fixed. The production call reaches `CopyToImage` and its queue wait.
- **Effort:** Small. Grade blend state and push constants, with a test that a strength fade uploads
  no table and still gives the same colours.

### 18. [speed] [medium] Sorting morph deltas nearly doubles Betty's model decode time

**Fixed 2026-12-10.** The order is unchanged, so no test fails first; the face shape case (`DeformTests.cpp`), sparse and dense targets against the file's deltas on a device, holds it.

- **Where:** `source/engine/render/src/vulkan/ModelGltf.cpp:161` and `:202` (`ReadTargets`), called
  at `:491` by `ReadGltf` on the I/O worker (`source/engine/render/src/vulkan/ModelCache.cpp:65`).
- **Now:** Deltas are gathered in target order and then stable-sorted by vertex to build one run per
  vertex. A large face spends much of its decode sorting records by a dense integer key whose range
  is already known. Other loads wait on the same worker.
- **Better:** Count the gathered records per vertex, prefix-sum the counts into `MorphTargets::first`
  and scatter directly into `deltas` in gathering order. Each vertex retains target order. Reuse the
  vertex scratch array for write positions.
- **Checked:** `morph_bench.cpp` and `build_morph_bucket.py` timed `ModelSet::FromGltf` on Betty's
  cooked GLB, with the parse outside the timer. The medians were 800–801 ms before and 421–422 ms
  with the scatter, in two rounds of seven runs each. Both loader variants used `-O3` and linked
  against the debug libraries. All 27 filtered model and deform cases passed with the prototype,
  including the GPU comparison of the generated face's sparse and dense targets.
- **Effort:** Small. One function and a case with sparse and dense targets across two primitives.

### 19. [bug] [medium] A model can stream pages from the next cook

**Fixed 2026-12-10.**

- **Where:** `source/engine/render/src/vulkan/ModelMeshlets.cpp:129` and `:457`
  (`DecodePinnedPagesByRange`, `ReadModelMeshlets`),
  `source/engine/render/src/vulkan/MeshletStreamer.cpp:33` (`ReadPageSlot`), and
  `source/tools/cook/CookTree.cpp:1338` (the page file is published before the GLB).
- **Now:** The initial load compares cook keys, but every ranged read opens the page file again by
  mount and path. During an ordinary recook, a live model can read a replacement page using the old
  header. When the encoded layouts match, the read can succeed and combine new vertex data with old
  draw and cull tables. This breaks the pair guarantee in `docs/rendering.md:1426`.
- **Better:** Keep the `Vfs::FileInfo` of the page file in the source and use `ReadRangeOf` for the
  header, pinned pages and later requests. Let the old revision draw its resident cut while the GLB
  reload brings a new source. Test an atomic replacement of the page file between the initial load
  and a request for an unpinned page.
- **Checked:** `meshlet_probe.cpp` cooked two colours of the same asteroid and replaced the page file
  before the GLB, as the cook does. The initial loader rejected the mismatched pair. The streamer's
  actual page reader returned the new colour's bytes using the old source.
- **Effort:** Small. The two page readers, their shared source and a recook test.

### 20. [bug] [medium] Moving an emitter out of view can erase a trail still on screen

**Fixed 2026-12-10.**

- **Where:** `source/engine/render/src/Particles.cpp:158` and `:249` (`ParticlePool::Update`),
  `source/engine/render/src/vulkan/Renderer.cpp:2588` (`WriteInstances`), and
  `assets/shaders/particle.vert:52` (particle placement).
- **Now:** A trail left in another entity's frame uses the emitter's current position and current
  speed for its bounds. As the emitter slows or stops, the culling sphere shrinks even while earlier
  particles are still where they were left. Frustum or horizon culling then drops the entire draw.
  This breaks the trail behaviour described in `docs/rendering-effects.md:218`.
- **Better:** Keep conservative bounds in the particle frame for batches of births until they expire.
  Bound the swept spawn positions and their travel using their birth speeds and lifetimes. Include
  the current sprite and streak extents when projecting the surviving bounds into render space.
- **Checked:** In `probe.cpp` a burst was left 5 m straight ahead. Its emitter moved 10 m to the side
  and stopped. The production frustum test then rejected the emitter's 0.5 m sphere and kept the
  live particle's sphere. The probe used the CPU build of the shader's spawn and step functions.
- **Effort:** Medium. Emitter bookkeeping and a moving-trail culling test.

### 21. [bug] [medium] A later burst can bring expired particles back

**Fixed 2026-12-10.**

- **Where:** `source/engine/render/src/Particles.cpp:219` and `:244` (`ParticlePool::Update`),
  `assets/shaders/particles.comp:41` (slot clear and step), and
  `source/engine/render/tests/ParticleTests.cpp:144` (the stop and restart case).
- **Now:** The CPU stops dispatching on the frame that reaches the last birth's expiry. GPU slots
  still hold ages from the previous step. An emitter retains its slots across the pause, and the
  next pulse replaces only the slots it reaches. Stale particles in the other slots draw again.
- **Better:** Mark the range for a clear on wake when dispatch stops at expiry. Track the latest
  expiry across births too, so changing the lifetime for new births respects earlier particles.
  Test that a second burst smaller than the ring leaves every untouched slot dead after a pause.
- **Checked:** `probe.cpp` used two slots, one birth and a one-second lifetime. The CPU stopped
  dispatching at age 0.75 s in the slot. A later pulse wrote the other slot and sent no clear. The
  shared shader code stepped the old slot to age 0.85 s, with its lifetime still set. The current
  test checks the new birth count and expects the clear flag to be off.
- **Effort:** Small. Emitter state and a stop-and-restart regression.

### 22. [structure] [medium] Every mesh holds a copy of its file's whole meshlet header

**Fixed 2026-12-10.**

- **Where:** `source/engine/render/src/vulkan/ModelCache.cpp:73` (packing loop),
  `source/engine/render/src/vulkan/ModelMeshlets.cpp:221` and `:271` (`PackMeshlets`), and
  `source/engine/render/src/vulkan/MeshletStreamer.h:132` (the source retained by the streamer).
- **Now:** For each mesh in a GLB, packing builds cull tables for every mesh in the page file and
  copies the entire decoded header into the new stream source. All copies stay in memory while the
  meshes are loaded. Splitting a model into more meshes multiplies both the conversion work and the
  CPU storage for the same triangles.
- **Better:** Share one immutable page-file header across the model's stream sources. Keep only the
  page mapping and slot prefixes local to each mesh, and build the GPU cull entries directly from
  that mesh's part ranges.
- **Checked:** `meshlet_probe.cpp` cooked one GLB with 32 distinct rock meshes and packed each one.
  The retained header vectors held 23.18 MiB of elements, with 0.72 MiB in one copy. The count excludes
  allocation and string overhead. The existing pack test checks a rock with one mesh.
- **Effort:** Medium. Source ownership, table packing and a multi-mesh test.

## Looked at and sound

- The `clang-debug` build and the `render` suite passed through `scripts/heavy.sh` (19.85 s for the
  suite). The additional frame probes ran offscreen on lavapipe.
- Batch ties have a fixed order and transparent batches only merge neighbouring compatible draws.
  The suite checks that reversing a level fade preserves each level's dither coverage.
- The pass list carries the last write and intervening reads into the first-use barriers. The frame
  waits for the slot's fence before rewriting its descriptors or reading back GPU results.
- Overlay mask clears work even with empty geometry on a fresh slot. The UI consumes the overlay
  through the shell. Manifest's client uses that shell and has no direct consumer of these frame headers.
- The `clang-debug` build and `render` suite passed through `scripts/heavy.sh`, including a second
  suite run with lavapipe as the only Vulkan driver (18.13 s). The probes and
  traces are under `build/reviews/modules/render-device/`. The resize probe used controlled events
  and the GPU runs used lavapipe offscreen.
- Device-choice tests hold the display-GPU preference, name override, version refusal and stable
  ties. The feature tests cover forced UI stencil fallbacks. Offscreen makes its own images and
  bypasses the acquire and present calls.
- Mapped uploads flush their writes and readbacks invalidate before copying to the CPU. The normal
  shutdown path releases the UI, frame resources, swapchain and device in dependency order.
- Vulkan types stay private to the backend. The app shell uses `IRenderer`, the game UI uses the
  overlay, and Manifest's client enters through `RunRenderApplication`.
- The `clang-debug` build and all 223 render cases passed through `scripts/heavy.sh`. The suite
  took 19.48 s. The extra GPU probes ran offscreen on lavapipe.
- Range-decoded KTX 2 levels match whole-file decodes. The suite covers growth overtaken by
  another load, a failed coarsening read, and the fade's LOD clamp in the shader on a device.
- The procedural tests check winding, closure and error bounds. The shadow tests exercise the
  close map and cascade overlap in render space, and the atmosphere tests compare scattering to
  independent integration. Grade blending continues under a sequence grade.
- Manifest uses the app shell and supplies cooked models and scene lights. Its local source has no
  direct consumer of the materials review's public headers. Jettison's UI uses `DecodeImage`.
- The `clang-debug` build and `render` suite passed through `scripts/heavy.sh` (19.50 s for the suite).
  Deform and model upload cases ran on lavapipe without a window. The probes and logs are under
  `build/reviews/modules/render-models/`.
- The suite matches meshlet triangles to the indexed source, and checks whole cuts across partial
  residency, eviction and fades. Indexed prefixes keep vertex streams and morph deltas aligned.
- The deform readback covers eight influences, morphing before skinning, partial workgroups and
  untouched space beyond a dispatch's assigned range.
- The cluster tests cover the projection and conservative light reach. The CPU cut before assignment
  and the skinning normal issue are findings 5 and 6.
- Engine callers use the renderer interface through the shell, including authored levels for control
  rigs. The local Manifest client enters via `RunRenderApplication` and has no direct model-header use.
