# Review: render-device

Reviewed at `c5ac8795`, 2026-12-31, by Astra 6.3 at medium effort.

The earlier fixes for device choice, resize, fences and timing are in place. The priority is to keep
deferred uploads valid when a later load fails. The renderer can lose copies it has promised to make
or keep a copy whose destination has already been freed.

## Findings

### 47. [bug] [high] A refused texture submission discards earlier model uploads

**Fixed 2026-12-31.**

- **Where:** Under `source/engine/render/src/vulkan/`, `DeviceContext.cpp:948-978,1006-1010`
  (`EndSingleTimeCommands`, `TakeAhead`), `TextureUpload.cpp:84-89,179-193` (`CopyToImages`, `Stage`)
  and `MaterialCache.cpp:1250-1276` (`PlaceBaseColors`).
- **Now:** A model gets its buffers before its copies run. A large texture or a full staging area
  takes those copies into its own submission. If the queue refuses it, unwinding frees the entire
  batch. The material cache warns and draws white, leaving the model with uninitialised buffers.
  The next frame has no commands left to fill them.
- **Better:** Keep the batch until submission succeeds. On a refused one-off submission, retain the
  ended commands and staging for the next submission, starting a fresh buffer for further recording.
  If a shared batch cannot be recovered, stop the frame before a loader can treat it as a missing
  texture. Keep the existing local fallback when only the texture failed.
- **Checked:** `build/reviews/modules/render-device/probe.cpp:2-22` queued one buffer, then refused
  the texture submit with the suite's own hook. Only the destination remained live. The next
  `TakeAhead` returned no commands or staging. The existing refusals in
  `source/engine/render/tests/InjectedResultTests.cpp:209,304` start with no model copies pending.
- **Effort:** Medium. Device submission, the frame's handover and a mixed upload regression test.

### 48. [bug] [high] A failed flush at 64 MiB leaves a queued copy to a freed buffer

**Fixed 2026-12-31.**

- **Where:** Under `source/engine/render/src/vulkan/`, `DeviceContext.cpp:983-1003,1025-1059`
  (`Finish`, `KeepAhead`, `CopyBuffers`), `Memory.cpp:199-212` (`CreateDeviceBuffers`) and
  `ModelCache.cpp:624-642` (`LoadLevels`).
- **Now:** The copy is recorded before the size check. Crossing the limit allocates an extra empty
  command buffer to flush the batch. If allocation fails, the batch stays in the context while the
  local destination buffers are destroyed. Level loading catches the exception and keeps drawing.
  The next frame takes that invalid command buffer at `Renderer.cpp:6509`.
- **Better:** Check the space and reserve staging ownership before recording. Flush the previous
  batch directly if needed. Give an oversized upload its own submission with its destinations alive
  throughout. Apply the same ordering to scratch buffers in `AccelerationStructures.cpp:452-460`.
- **Checked:** `build/reviews/modules/render-device/probe.cpp:23-34` queued four bytes, then 64 MiB
  and refused the next command buffer allocation. Three allocations survived, the first pair and
  the second staging buffer. I stopped before submitting the invalid batch.
- **Effort:** Medium. Share the submission changes in 47 and test allocation failure at the limit.

### 49. [bug] [medium] The renderer reports Mega Geometry active before it can draw with it

- **Where:** `source/engine/render/src/vulkan/DeviceCapabilities.cpp:348-354,411` (`ChoosePaths`,
  `DescribeCapabilities`), `DeviceContext.cpp:725-784` (`CreateLogicalDevice`) and
  `Renderer.cpp:672` (`CreateLayouts`).
- **Now:** A card offering cluster acceleration structures with ray tracing enabled gets
  `Path mega geometry: on`. The logical device never enables the extension. The same flag reaches
  `IRenderer::Paths`, which promises the paths drawing now in
  `source/engine/render/include/jettison/render/IRenderer.h:475-476`.
- **Better:** Keep J36's capability query and switch. Report the available hardware separately and
  leave the active path off with a reason until J48 connects the cluster builds. Check both the
  public answer and the log with a simulated capable device.
- **Checked:** `source/engine/render/tests/DeviceCapabilitiesTests.cpp:67-85` expects the flag on.
  Searching both source trees for `VK_NV_CLUSTER_ACCELERATION_STRUCTURE_EXTENSION_NAME` and
  `vkCmdBuildCluster` found only the capability query. J48 is still open. No NVIDIA run.
- **Effort:** Small. Path selection, reporting, the test and `docs/rendering.md:3446-3454`.

## Looked at and sound

The clang-debug build at `-j 5` and 48 selected render cases (331 assertions) passed through
`scripts/heavy.sh`. The two separate scratch cases reproduced 47 and 48 on lavapipe
(`build/reviews/modules/render-device/probes.log:99-115`). No window was opened.

Device choice checks the targets before ranking cards. Resize reuses the queue families and waits
once. The headless swapchain survived format changes with ImGui text and translucent UI intact.
Fence failures stop submission. The last slots drain once, and missing timestamps leave the benchmark's
wall time per frame intact. Manifest enters through `../manifest/source/apps/client/main.cpp:133`.
