---
title: 'Textures placed a few a frame'
description: 'No frame that places hundreds at once'
date: '2026-12-28'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies: null
    references:
        - p2-ft-j170-slow-frames-say-why
        - p1-ft-j171-pipelines-made-off-the-frame
---

The frame that takes in the textures of many clusters at once does the work of all of them.

<!--more-->

Found by [J170](../../03-done/runtime-and-platform/p2-ft-j170-slow-frames-say-why.md)'s report while [J171](../../03-done/rendering/p1-ft-j171-pipelines-made-off-the-frame.md)
was flown: at the end of the flight over the 8 km ground the camera jumps 4 km, and one frame of 448 to 550 ms placed some 340 textures, on an
RTX 5060 Ti. The same came once at a start, behind the fade. It is seen where the view jumps, as when a game cuts or carries the player elsewhere.

## What remains

- Whether it was there before J171, on a quiet machine.
- What of it is the cost: the images made, the memory taken, or the copies.
- **A share a frame**, by time or by bytes, the nearest first, as [the meshlets' pages](../../../rendering.md#streaming-meshlets) have.
  A screenshot and a fixed-step run still wait for all.

**Done when** that jump has no frame over 50 ms, and what is near is whole no later than before.
