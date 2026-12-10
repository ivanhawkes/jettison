---
title: 'GPU objects owned by RAII types'
description: 'Vulkan handles freed by their types, not Destroy()'
date: '2026-12-10'
author: Ivan Hawkes
params:
    completionDate: '2026-12-11'
    due: null
    dependencies: null
    references: null
---

Vulkan handles freed by their types, not Destroy().

<!--more-->

## What was built

`Owned<Handle>` (`source/engine/render/src/vulkan/Owned.h`) holds one Vulkan handle and its parent (the
device; a pool's device and pool for a command buffer or descriptor set; the instance for a surface; the
instance and its entry point for the debug messenger; nothing for the device, the instance and VMA's
allocator). It is move-only, frees the handle in its destructor through one overload per handle type, and
converts to the raw handle from an lvalue only, so `VkImageView view = context.CreateImageView(...)`
does not compile where it would free the view at once. `Buffer` and `Image` own their VMA allocation the
same way. `DeviceContext::CreateImageView`, `CreateShaderModule` and `BeginSingleTimeCommands` hand back
owners, and `EndSingleTimeCommands` takes the command buffer. Every `Destroy()` on a GPU type is gone
(`DeviceContext`, `Swapchain`, `Window`, `Renderer`, `PipelineCache`, `MaterialCache`, `ModelCache`,
`MeshletStreamer`, `MeshletPagePool`, `Environment`, `OverlayRenderer`, `GpuProfiler`, `ImGuiRenderer`,
`DeviceContext::DestroyBuffer` and `DestroyImage`), with the tests that called them.

## What was decided

- One generic template over hand-written classes; `Buffer` and `Image` stay the two VMA owners they were.
- A handle is wrapped only after its create call returns success, since a failed create leaves its output
  undefined (no `Put()` out-parameter on the owner).
- The fence rule stays with the owner: `~Renderer` and `~VulkanRenderer` wait for the device before any
  member goes, and the material, model and overlay retire queues are unchanged, each entry's comment naming
  the frame whose fence frees it.
- `IRenderer::Destroy` became `Finish`, which frees nothing: it waits for the device and writes the last
  frames' screenshots, so the shell still counts a failed one before the renderer goes.
- `Application::Shutdown` stays for the order of the threads and the session that step the world, which
  the members' order alone does not give; it is no longer the GPU objects' backstop, and the renderer is
  freed by `m_pRenderer.reset()`.

## Exit criterion, met

- No `Destroy()` on a GPU type; `vkDestroy*`, `vkFree*` and `vmaDestroy*` only in `Owned.h`'s overloads and
  `Buffer`'s, `Image`'s and the allocator's frees (`Memory.cpp`), and one test fixture's destructor
  (`MaterialCacheTests.cpp`'s `ProbeLayouts`).
- The render and app suites pass; the offscreen smoke test passes with validation on; every reference view
  is 0 pixels different, with no validation message (2026-12-11).
- Under ASan the render cases that run on a device pass with no finding, and the app suite passes. The
  clang-asan tree's test-content cook stops on a UBSan finding in ktx (`texture2.c:502`, a call through a
  mistyped function pointer), outside this change, so the cases that read the cooked content fail there.
- The coding standards' ownership rule is rewritten, and the architecture, rendering and app-shell
  documents describe the teardown as the destructors'.

## What it was

Each Vulkan handle and VMA allocation is owned by a move-only type that frees it in its destructor,
so declaration order is destruction order. The explicit `Destroy()` chains (fifteen classes, from
`DeviceContext` to `MaterialCache`, about ninety `vkDestroy`/`vkFree` calls) and
`Application::Shutdown`'s backstop go. The handles stay Vulkan's own: an owning type frees one, it
is not a facade over the API ([dependencies](../../../coding-standards.md#dependencies)). The fence
rule stays: what a submitted command buffer can still use is freed only after its frame's fence,
and the owning type names which fence.

Exit criterion: no `Destroy()` on a GPU type and no `vkDestroy`/`vkFree` outside an owning type's
destructor; the smoke tests and reference frames unchanged, with no validation message; the ASan
stages clean; the coding standards' ownership rule rewritten.

## Why

A handle created before its owner holds it leaks when an exception lands between the two, and the
order of teardown lives in code rather than in the types. Tech debt, to be paid soon (the user's,
2026-12-10).
