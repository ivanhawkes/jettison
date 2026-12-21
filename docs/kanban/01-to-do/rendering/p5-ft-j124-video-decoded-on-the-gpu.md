---
title: 'Video decoded on the GPU'
description: 'Vulkan Video, with the CPU as fallback'
date: '2026-12-13'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies: null
    references:
        - p3-ft-j123-video-on-a-screen
---

AV1 decoded by the graphics card's own decoder through Vulkan Video, so many screens, or a 4K film, cost the CPU next to
nothing.

<!--more-->

Approved by the user on 2026-12-13 as the last of the three steps, and the riskiest. It is worth building only when a scene
asks for more films at once than [J123](../../03-done/rendering/p3-ft-j123-video-on-a-screen.md) can decode.

**Done when** the same files play with the same calls on a device that decodes AV1, matching J123's picture but for
rounding; a device that does not, or that fails as it decodes, goes on with dav1d with no gap a viewer would
notice; and a scene with eight 1080p screens is measured both ways.

## What was found

- **This machine, `vulkaninfo`, 2026-12-13:** both GPUs (driver 620.85.02) offer `VK_KHR_video_queue`,
  `VK_KHR_video_decode_queue` and `VK_KHR_video_decode_av1`, on a queue family of its own. lavapipe offers none.
- **Speed:** FFmpeg's Vulkan decoder ran J123's test clip at about 1,500 frames a second, against dav1d's 182 on a thread.
- **Elsewhere, from search results and not checked:** Mesa's RADV and ANV drivers have it on Linux; AMD's and Intel's
  Windows drivers are unclear. Check both before building.

## Plan

- **Must complete first:** [J123](../../03-done/rendering/p3-ft-j123-video-on-a-screen.md).
- The device takes a video decode queue where there is one; the renderer takes none today.
- The decoder is told each picture's headers and reference pictures by the application, which dav1d does not expose. Khronos's
  [Vulkan-Video-Samples](https://github.com/KhronosGroup/Vulkan-Video-Samples) decodes AV1 so, and its licence and whether
  its parser can be used alone are to be read first. Writing our own parser is the fallback, and the larger part of the work.
- Decoded pictures pass between queue families with their ownership and layouts given over, and through J123's colour pass,
  so a material sees no difference.
- `VK_KHR_video_decode_h264` and `h265` are not used, for J123's reason.
