---
title: 'Holes after a cut'
description: 'Four frames of the shot before show through'
date: '2026-12-31'
author: Ivan Hawkes
params:
    completionDate: '2026-12-31'
    due: null
    dependencies: null
    references:
        - p6-ft-j49d-temporal-aa-the-default-msaa-gone
        - p0-ft-j204c-cloth-layers-wind-and-two-levels
---

For some four frames after a camera cut, patches of figures and of a plain box show what is behind them.

<!--more-->

## What was wrong

The patches were no holes: every surface was drawn, and [temporal anti-aliasing](../../../rendering-effects.md#temporal-anti-aliasing) laid the shot before over it. The last frame was taken to be of somewhere
else only past a kilometre, so a cut of sixty metres kept its history. A surface that something hid in the last frame is known by what this frame draws, and after a cut the thing that hid it is out of view. What is a
pixel wide holds its history for eight frames, however unlike what is round it: the far floor's specks, each now a patch.

One cut of 62 m, to a figure sat on a box, 960 x 540 on lavapipe: pixels more than 16 of 255 from the same view held still, by frames after the cut.

| | 1st | 2nd | 3rd | 4th | 5th |
| --- | --- | --- | --- | --- | --- |
| As it was | 5,159 | 4,529 | 2,562 | 1,967 | 354 |
| Occlusion culling off, so no last pyramid; meshlets off; fades off | the same to the byte | | | | |
| Rays, soft shadows and glossy reflections on | 5,488 | 4,540 | 2,691 | 2,177 | 372 |
| Those on, and every history dropped at the cut | 708 | 327 | 154 | 105 | 124 |
| Temporal's history dropped at the cut, and no other | 549 | 279 | 134 | 94 | 123 |
| Only what it holds for a thin thing dropped | 1,375 | 855 | 584 | 275 | 253 |

What is left at the first is edges, of one frame's samples. The RTX 5070 Ti had the same patches: 5,716 at the first frame, and 739 now. A cut in the two rooms, from the corridor's far end to its door, had 40,973 and has 7,438.

## What was built

- **A cut has no history** (`Renderer::CutTo`): a sequence's, a camera faster than 500 m/s, or one a metre from where its last step would have taken it (`CameraLeapt`), which finds a teleport of three metres
  that no sequence made. A sequence's cut starts afresh however small its move, and so does a turn on the spot past 50 rad/s, 48 degrees in a frame at sixty: a quarter or a half turn at once. A smaller one keeps its history,
  as nothing in view was hidden by what has left it. [What a cut is](../../../rendering-effects.md#what-a-cut-is)
- **No pass is left out for it.** Soft shadows, glossy reflections and light shafts were off for a frame after a cut past a kilometre or to another camera; now they run and begin again.
- **A recording** draws the picture of a cut again until it has a history, as it was [said to](../../../recording.md).

The frame of a cut at 2560 x 1440 on the RTX 5070 Ti, the middle of three runs that cut every frame: 1.05 ms before and 0.81 now; with rays, soft shadows and glossy reflections 1.98 and 1.65. A frame with no cut
costs what it did.

## What was left

- **A thing that leaps out of view, and not the camera,** was not looked at: what it hid might show it for the same four frames.
- **A camera that leaps less than a metre** beyond its step is taken to have moved.

**Done when** the first frame after a cut or a leap is as the same view held still but for its edges, by a test that fails without the mend. Met: 28,440 to 39,240 pixels of the test's 230,400 were
wrong, and none is.
