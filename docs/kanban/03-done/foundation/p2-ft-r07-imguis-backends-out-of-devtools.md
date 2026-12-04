---
title: 'ImGui''s backends out of Devtools'
description: 'A terminal consumer needs no Vulkan'
date: '2026-11-24'
author: Ivan Hawkes
params:
    completionDate: '2026-11-24'
    due: null
    dependencies: null
    references:
        - p2-ep-j97-neutral-sdk-and-manifest-integration
---

ImGui's backends out of `Devtools`, for Manifest's R07 (5).

<!--more-->

ImGui's backends out of `Devtools`, provisioned for Manifest's R07 (2026-11-24), the gap its R06
named.

**Exit criterion:** Manifest's bundle ships its TUI, which never draws, and a consumer of `Devtools`
should need no window system or Vulkan ([its
contract](../../../../../manifest/docs/history/stage-5-recovery-plan.md#the-runtime-distribution-contract-r06-2026-11-24));
`imgui` compiled ImGui's GLFW and Vulkan backends into itself and linked `glfw` and `Vulkan::Vulkan`
publicly, so the TUI had `libvulkan.so.1` among its `NEEDED`. **Done** 2026-11-24: `imgui` is
ImGui's core and its FreeType rasteriser, and `imgui_backends` the GLFW and Vulkan backends on it,
linked by `render` alone, the one caller of `ImGui_ImplGlfw_*` and `ImGui_ImplVulkan_*`
(`ImGuiRenderer.cpp`).

**Met:** `devtools_alone` (`source/test`), linking `Devtools` alone and drawing a console in one
ImGui frame with no renderer, needs only `libstdc++`, `libm`, `libgcc_s` and `libc`, and runs with
no Vulkan loader or GLFW among its mappings; the `devtools` suite's binary needed `libvulkan.so.1`
before. Manifest's `manifest_tui` on the local engine needs neither, where on the pin `02c61a0` it
needed `libvulkan.so.1`, and ran on a terminal with neither mapped.
