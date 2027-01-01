---
title: 'The frame beside the simulation'
description: 'Less lag first, then more threads'
date: '2027-01-01'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies: null
    references:
        - p2-ft-j72-the-cpu-frame
        - p3-ft-j31-a-parallel-scheduler
        - p4-ft-j237-a-town-of-hundreds
---

More of a frame's work side by side, and the player's hand on the screen sooner.

<!--more-->

The user asked (2027-01-01) what may run beside the drawing, what it costs, and what can be done better than others do. Their word: **a frame of lag is fine,** above all at 90 or 144 frames a second. No shooter is
planned; dogfights in space and Lexagon's dodgems are.

## What exists

- **Shared out within the frame,** so with no lag: transforms, poses, culling, draw lists and instances over the workers, Jolt's step on a pool of its own where a game asks ([threading](../../../architecture.md#threading)).
- **The world beside the frame** (`Game::StepsBesideFrame`, [J72](../../03-done/runtime-and-platform/p2-ft-j72-the-cpu-frame.md)), off by default: 2.51 ms a frame to 1.54 to 1.61 with 2,000 rocks, and the world shown a frame later. Refused while a script is loaded.
- **The GPU's commands** are recorded on one thread.

## Three kinds of side by side

| | Lag | For |
| --- | --- | --- |
| One job shared out, and waited for | None | Physics, poses, culling, recording |
| This frame's steps beside the last one's drawing | A frame at most | Heavy worlds |
| Done when it is done | Some, unnoticed | Ways, streaming, what is drawn to debug |

What a debug drawing may not do is read the world while a step writes it: that is a race, and not lateness. The step leaves a copy of its lines, and the frame draws that, a frame late.

## What was built

The first two steps, which came sooner than the rest (the user's, 2027-01-01), on 2027-01-02. The figures are in [rendering](../../../rendering.md#the-wait-before-the-input).

- **Measured.** `--benchmark` prints the CPU's time by phase, its waits for the GPU and the recording of commands apart, and how old the input was as each frame was sent.
- **The GPU is waited for, then the input is read** (`IRenderer::WaitForFrame`): the slot's fence and the swapchain's image, before the clocks, the lines that are due and the input. In the two rooms on the 5060 Ti at 2560 x 1440 the input went from 18.6 ms old to 1.1, and the
  ground sample's from 4.1 to 1.2, the frame as long as before; with vsync at 60 Hz from 16.5 to 3.4. With mailbox the frame is 0.2 ms longer, of 5.0.
- **What it showed of the rest.** Recording is 0.23 to 0.49 ms of a frame in these scenes, so step 4 has that and no more to share out there.
- **Found beside it, and left:** with mailbox the swapchain gives back the image of the frame just before, and the frame waits for the GPU to be done with it (`m_imagesInFlight`), though the acquire's semaphore orders the two on the GPU already. So one frame is in
  flight and not two. Without that wait frames would come faster and each be later: a choice, to be measured first.

## What remains

In this order, each by what the one before it measured:

1. **Measure the rest.** The same figures in Lexagon and Manifest; and when the picture is shown, which needs an extension that tells it (`VK_KHR_present_wait`, say) and a window.
2. Done, above.
3. **The mouse's look taken at the last,** just before the frame is sent, with culling a little wider than the view. What remembers a frame (motion vectors, temporal anti-aliasing) must be told of the same camera.
4. **Recording over several threads,** if the first step shows that it is worth it.
5. **The steps beside what does not need them,** in the same frame: uploads, finished loads, the GPU's wait.
6. **The world beside the frame with scripts loaded.** Mods are to be had in every game, so until then no game with mods has it. The script host runs where it was made, and reads the input: it would be made on the stepping thread, and given the frame's input as a copy.
7. **The navigation drawing,** which waits for the step even when it is off ([app, 15](../../../reviews/app.md)), is mended with the other findings and not here.

**Not proposed:** the player's own craft shown ahead of the world by a guess. The world is shown a step behind, some 17 ms at 60 a second, and the user finds that fine.

**Costs to bear:** faults that show only at times, so ThreadSanitizer's run for each step; copies between threads; and every cut of the camera, which must still be whole on its first frame.

**Done when** the first step's figures are in [rendering](../../../rendering.md), the input is read after the GPU's wait with the figure before and after, and each later step is built or left by its number, the world's hashes unmoved.
