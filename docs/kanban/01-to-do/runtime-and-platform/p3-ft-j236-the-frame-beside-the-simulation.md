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

## What remains

In this order, each by what the one before it measured. **The first two come sooner than the rest** (the user's, 2027-01-01):

1. **Measure.** From input to the picture shown, and a frame's CPU time by phase, recording apart, in the ground sample, Lexagon and Manifest, on a card that holds the frame back and on one that does not.
2. **Wait for the GPU, then read the input.** A frame reads the input, steps, and only then waits for the GPU's last frame of its slot and for an image (`Renderer::Render`), so where the card holds the frame back the input is old by that wait. The frame limit already sleeps before the
   input is read. No thread is needed.
3. **The mouse's look taken at the last,** just before the frame is sent, with culling a little wider than the view. What remembers a frame (motion vectors, temporal anti-aliasing) must be told of the same camera.
4. **Recording over several threads,** if the first step shows that it is worth it.
5. **The steps beside what does not need them,** in the same frame: uploads, finished loads, the GPU's wait.
6. **The world beside the frame with scripts loaded.** Mods are to be had in every game, so until then no game with mods has it. The script host runs where it was made, and reads the input: it would be made on the stepping thread, and given the frame's input as a copy.
7. **The navigation drawing,** which waits for the step even when it is off ([app, 15](../../../reviews/app.md)), is mended with the other findings and not here.

**Not proposed:** the player's own craft shown ahead of the world by a guess. The world is shown a step behind, some 17 ms at 60 a second, and the user finds that fine.

**Costs to bear:** faults that show only at times, so ThreadSanitizer's run for each step; copies between threads; and every cut of the camera, which must still be whole on its first frame.

**Done when** the first step's figures are in [rendering](../../../rendering.md), the input is read after the GPU's wait with the figure before and after, and each later step is built or left by its number, the world's hashes unmoved.
