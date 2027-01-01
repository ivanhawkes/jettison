---
title: 'Views of detail levels and of culling'
description: 'What is drawn, and what for nothing'
date: '2027-01-01'
author: Ivan Hawkes
params:
    completionDate: '2027-01-02'
    due: null
    dependencies: null
    references:
        - p0-ft-j238-views-that-show-what-things-cost
---

What the engine chose to draw, and what it left out.

<!--more-->

The user's, from what was suggested with [J238](p0-ft-j238-views-that-show-what-things-cost.md) (2027-01-01), whose [rules for all such views](p0-ft-j238-views-that-show-what-things-cost.md#for-all-of-them) hold here.

- **Levels of detail** (`view levels`): each thing in its level's colour, and white where it has none to change to, so that what has no levels is plain to see.
- **The culling held still:** the camera flies on while what is drawn stays as chosen from where it was, so that what is drawn for nothing is seen. Both the processor's choice and the GPU's are held, by view and by what hides what, and the place it was chosen from is drawn.

## Built (2027-01-02)

- **[`view levels`](../../../rendering.md#the-views-of-cost),** red for the finest level to blue for the fifth and any coarser, and white for what has one alone, with the level and how many there are at the pointer. What is drawn by meshlets is coloured meshlet by meshlet. In the ground sample the boxes, the ramps and the rover's body are white; its posts and wheels have levels.
- **[The culling held still](../../../rendering.md#the-culling-held-still),** `view held-culling` or its box under "Ways of drawing" in the Views panel. By view, size, horizon, level of detail and what hides what, for the CPU's draws, still things, meshlets and plants. The view it was chosen for is drawn, and a line along the top of the screen says the picture is wrong on purpose.
- **Not held:** shadow maps, lamps, decals, haze, and all that rays meet, which the line says; streaming; and other views than the window's first.
- From the corridor of `scene/two-rooms.yaml`, held, and then from the lounge: the table and both armchairs are left out behind the corridor's wall, their shadows still on the carpet.

**What each part of "done" stands on.** The tests: behind a wall and beside the view, by entities and by still things, chosen by the GPU and by the CPU; the picture to the bit while held and not moved from, and after it is let go (`HeldCullingTests.cpp`). For a frame with neither on, every program there was is the same to the byte but the views of cost's own, and the frame has no pass, binding or buffer more. The CPU takes an offset, then nought, from each place it tests, which cannot be told from nothing: in Release on the RTX 5070 Ti, the lanes frozen, the middle of three runs of 300 frames before and after (2027-01-02), the GPU's frame and the CPU's render in milliseconds were 0.380 and 3.60, then 0.380 and 3.60, among 10,000 rocks at 480 x 270; 7.045 and 0.50, then 7.043 and 0.51, in the two rooms at 2560 x 1440; and 3.113 and 1.00, then 3.114 and 0.98, in the ground sample's grass.

**Done when** a thing with no levels is found by its colour in the ground sample; with the culling held, a thing behind a wall is seen to be left out and one beside the view too; letting go leaves the picture as it was to the bit; and a frame with neither on costs what it did.
