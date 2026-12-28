---
title: 'Textures placed a few a frame'
description: 'No frame that places hundreds at once'
date: '2026-12-28'
author: Ivan Hawkes
params:
    completionDate: '2026-12-28'
    due: null
    dependencies: null
    references:
        - p2-ft-j170-slow-frames-say-why
        - p1-ft-j171-pipelines-made-off-the-frame
---

The frame that takes in the textures of many clusters at once does the work of all of them.

<!--more-->

Found by [J170](../runtime-and-platform/p2-ft-j170-slow-frames-say-why.md)'s report while [J171](p1-ft-j171-pipelines-made-off-the-frame.md)
was flown: at the end of the flight over the 8 km ground the camera jumps 4 km, and one frame of 448 to 550 ms placed some 340 textures, on an
RTX 5060 Ti.

[As built](../../../rendering.md#placing-textures).

**The cause.** Each texture was submitted by itself and the queue waited for, and a frame placed all that had been read. The worker reads on while a frame places, so where placing a texture costs
more than reading one, some 0.4 ms, each frame places more than the one before, until none are left. A texture cost 0.13 ms on a quiet machine, 0.08 of it the wait, and 0.28 ms on a busy one.
With 1.5 ms added to each, as J171 had, one frame placed 777 textures, 166 MiB, in 1,300 ms. Neither a cold cache nor a budget of 64 MiB did it. Why J171's cost 1.5 ms
is not known.

- **`TextureStaging`**: a material's textures are staged between frames, and the frame's own commands begin with the copies. Nothing waits for the queue.
- **One staging buffer, kept,** 24 MiB for each frame in flight and the next. What does not fit waits (`Resource::Loader::fits`).
- **`ResourceManager::Update` takes a limit,** which the shell gives as 4 ms a frame, and none behind a scene's fade.
- **A copy goes with its image** where that is let go, reloaded or replaced before the copy is recorded.

**Decided** ([rendering](../../../decisions.md#rendering)): the copies in the frame's commands and a limit in time, both needed; 4 ms and 24 MiB, best guesses.

**Met.** A release build on an RTX 5060 Ti at 1280 x 720, offscreen, 2026-12-28, the ground of `scripts/make-wide-ground.py` with five jumps a flight, the old way and the new in turn:

| | Before | After |
| --- | --- | --- |
| A texture placed, the CPU's time, by the load | 0.11 to 0.37 ms | 0.03 to 0.13 ms |
| 99% of the textures' bytes in after a jump, four quiet flights each | 2.65 and 1.63 s | 2.60 and 1.68 s |
| The slowest frame after the first 10 s of those | 26 ms | 29 ms |
| With 1.5 ms added to each texture, the most a frame places after a jump | 777 | 7 |

- **No frame over 50 ms** in eight of the nine flights of the new way, at loads of 2 to 61. The ninth, while other builds had the machine (55), had 34, of up to 190 ms, their time in the renderer, the ground's streaming and models, and at most 14 ms of a
  frame in textures. At ordinary load no model took a frame past 50 ms either.
- **The GPU's time** for a frame's copies was at most 1.70 ms, for 23 MiB, so the staging's 24 MiB is the only cap in bytes.
- **What is read and waits** stayed under 28 MiB by the files' sizes. With the 1.5 ms added it came to 124 MiB, 64 of them textures, so the worker reads on without a limit.
- **The driver's allocations** were some 40 for all the ground's textures, before and after: VMA pools them.
- **Every reference view** is the same to the byte as feature-base's own capture.
- **Synchronisation validation** found nothing in three flights. It does not see what is read by the texture table: a flight with the barrier made too weak on purpose passed too. The material sample test does show
  that, with the layer's heuristic on.

**Costs.** 72 MiB of memory for staging, whatever is loaded.

**Not checked:** a window on a desktop, and any other card. With 1.5 ms added, a scene held behind its fade still had a frame of 775 ms, as nothing is limited there.
