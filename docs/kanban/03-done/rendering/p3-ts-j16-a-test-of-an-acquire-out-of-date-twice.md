---
title: 'A test of an acquire out of date twice'
description: 'The recreate loop and its failure after 8'
date: '2026-11-25'
author: Ivan Hawkes
params:
    completionDate: '2026-12-30'
    due: null
    dependencies: null
    references: null
---

A test of the renderer's recreate loop when the swapchain is out of date, and of its failure.

<!--more-->

## What was built

- **The cases** (`render/tests/SwapchainTests.cpp`, the suite `render.swapchain`, some 15 s): out of date twice and eight times, the frame is drawn; nine times, it
  fails after 8 recreates, and the next frame is drawn; where a frame may be skipped, twice skips one; suboptimal, acquired or presented, makes nothing again; out of
  date at the present makes it again behind the frame; no memory for its images ends the frame, naming the image, with nothing left; a device lost at the acquire or
  the present says what its driver knows and aborts.
- **The seam** is the one `InjectedResultTests.cpp` had: the suite's own function of a Vulkan call's name, which the linker takes before the loader's. The engine has nothing for
  it. The swapchain is real, lavapipe's on a surface with no display, for which every platform the suite asks of GLFW is its null one: it opens no window anywhere.
- **A swapchain whose format changes is survived** (from [J27](../../01-to-do/rendering/p4-ft-j27-rendering-not-yet-placed.md)): the output's and the game UI's pipelines are asked for in
  the new format and ImGui's backend is made again, in the frame that met it. With the surface's sRGB formats hidden and shown again, each frame is to the byte
  the one of a renderer made with that format.

## Found by it

- A device lost at an acquire or a present threw as any other error did, and its driver's account of the fault was never asked for. Both, and the making of a swapchain,
  now go by `RequireSuccess` as the rest do.

## Not done

- A layer the game UI saved as a texture keeps the old format's bytes when the format changes ([presenting](../../../rendering.md#presenting)).

**Done when** the recreate loop and its failure after `kMaxRecreates` are tested. Met on 2026-12-30 on lavapipe; the format's change and the lost device were seen to fail with the code as it was.

**Feature doc:** [rendering](../../../rendering.md).
