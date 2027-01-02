---
title: 'What goes over a cut'
description: 'Every history looked at and held to a bound'
date: '2026-12-31'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies: null
    references:
        - p2-is-j219-holes-after-a-cut
        - p2-ft-j133b-exposure-and-light-units
---

A cut changes the whole picture at once, and whatever keeps something from the frame before can be wrong after it. The user's rule (2026-12-31): cuts are to be instrumented, inspected and reasoned about.

<!--more-->

## In this order

1. **Inspect** (done): [the table of what is kept](../../../rendering-effects.md#what-goes-over-a-cut), and what each does at a cut.
2. **Instrument** (done): the same in the render suite, on lavapipe, by `Stage::AfterCut` (first numbers below, by a script).
3. **Hold it** (done): `render.cuts`, [a bound for each of the frames](#held), and [the rule](../../../coding-standards.md#testing) that a feature with a history says what it does at a cut and is in that test.
4. **Mend what it finds,** worst first, each its own commit. What costs much or changes a look goes to the user first, with a film.

## The first numbers

How far a frame is from the same view settled, in levels of 255 over the whole picture, at the 1st, 2nd, 4th, 8th, 30th and 120th frame after the cut; 960 x 540, RTX 5070 Ti, rays with soft shadows and glossy reflections, 60 frames a
second. "Settled" is the mean of 24 frames six seconds on, and the last column is how far one frame is from that then.

By a recording, which draws the first frame again until nothing is being read, and so shows the histories and not the streaming:

| Cut | 1st | 2nd | 4th | 8th | 30th | 120th | Settled |
| --- | --- | --- | --- | --- | --- | --- | --- |
| Ground: a tunnel to the day | 113.62 | 108.89 | 99.49 | 81.58 | 24.19 | 0.18 | 0.02 |
| the same, the exposure held | 0.38 | 0.33 | 0.27 | 0.21 | 0.11 | 0.02 | 0.01 |
| Ground: the day to a tunnel | 27.74 | 27.53 | 27.08 | 26.19 | 21.11 | 6.14 | 0.07 |
| the same, the exposure held | 0.77 | 0.64 | 0.51 | 0.37 | 0.17 | 0.05 | 0.03 |
| Ground: a lake to a wood | 2.40 | 1.98 | 1.51 | 1.09 | 0.67 | 0.58 | 0.43 |
| the same, the exposure held | 1.37 | 1.12 | 0.84 | 0.61 | 0.40 | 0.33 | 0.25 |
| Two rooms: the corridor to its door | 1.67 | 1.31 | 1.02 | 0.77 | 0.45 | 0.23 | 0.17 |
| the same, no glossy reflections | 1.12 | 0.84 | 0.62 | 0.45 | 0.24 | 0.12 | 0.07 |
| the same, no soft shadows | 1.59 | 1.21 | 0.92 | 0.67 | 0.42 | 0.24 | 0.17 |
| Two rooms: the lounge to its window | 1.60 | 1.24 | 0.96 | 0.68 | 0.36 | 0.19 | 0.14 |
| Two rooms: back to where one was a second ago | 1.65 | 1.25 | 0.97 | 0.73 | 0.44 | 0.23 | 0.17 |
| Rocks: 600 m off to 100 m | 0.46 | 0.36 | 0.26 | 0.16 | 0.07 | 0.03 | 0.02 |

Occlusion culling off is the same to the last digit in all seven; so are the probes at rest, light shafts off (no scene of these has a haze) and fades off.

As in play, by screenshots, the exposure held on the ground, against four frames about the 300th:

| Cut | 1st | 2nd | 4th | 8th | 22nd |
| --- | --- | --- | --- | --- | --- |
| Rocks: 600 m off to 100 m | 2.58 | 2.54 | 2.59 | 2.20 | 1.11 |
| the same, no fades | 2.61 | 2.57 | 1.09 | 0.12 | 0.07 |
| Two rooms: the corridor to its door | 2.21 | 1.78 | 3.40 | 1.37 | 0.64 |
| the same, no fades | 2.21 | 1.78 | 2.89 | 0.86 | 0.52 |
| Ground: a tunnel to the day | 0.52 | 0.41 | 0.48 | 0.32 | 0.22 |
| the same, no fades | 0.52 | 0.42 | 0.41 | 0.24 | 0.15 |

- **The rise at the fourth frame** in the rooms is a measure's own: a run of fixed steps holds its clock while it reads, and a frame with the clock held has no history. Play does not hold it.
- **Not measured well:** a cut back to grass on the ground, which the wind moves by 2.6 levels however long it has stood.

## Held

Mean levels of 255 off, and the pixels of 129,600 more than 24 off, at the 1st, 2nd, 4th and 8th frame of `render.cuts` (lavapipe, 480 x 270):

| Cut | 1st | 2nd | 4th | 8th |
| --- | --- | --- | --- | --- |
| **Bound** | 2.1, 4100 | 1.75, 2800 | 0.95, 520 | 0.58, 190 |
| To the other room | 1.57, 3270 | 1.24, 2188 | 0.72, 396 | 0.41, 129 |
| Back to where it was a second ago | 1.68, 2210 | 1.38, 1821 | 0.76, 138 | 0.44, 101 |
| A step and a half aside | 1.51, 1742 | 1.05, 1105 | 0.67, 186 | 0.38, 32 |
| A turn on the spot, 65 degrees | 1.49, 1841 | 0.89, 789 | 0.56, 184 | 0.37, 20 |
| A turn of 35 degrees, no cut | 1.10, 964 | 0.82, 526 | 0.66, 395 | 0.41, 30 |
| The first three in a haze, the worst | 1.17, 1487 | 0.97, 1313 | 0.55, 47 | 0.35, 34 |

Each history was broken on purpose, to be read where it was on the screen whatever stood there:

| Broken | Seen by |
| --- | --- |
| Temporal anti-aliasing's, kept over a cut (as before J219) | 7 of 64 checks; 1,276 pixels at the 4th frame of the step aside |
| Glossy reflections' | 19 of 64 |
| Light shafts' | 18 of 64; 23.5 levels at the 1st frame |
| Soft shadows' | none, and rightly: the picture is the same, for what each tile's rays say of a change drops the history too. With that broken as well, 60 of 64 |

## Worst first

1. **The exposure** (mended): it settles at once at a cut, the user's choice (2027-01-01) over a film of three ways; a shot that says `exposure: eye` adapts as an eye does. [How](../../../rendering.md#exposure), [why](../../../decisions.md#rendering). The mean level of 255 of the
   whole picture, 2560 x 1440 on the RTX 5070 Ti:

   | Cut | Way | 1st frame | 0.25 s | 0.5 s | 2 s | 6 s |
   | --- | --- | --- | --- | --- | --- | --- |
   | A tunnel to the day | An eye's pace | 200 | 139 | 109 | 87 | 86 |
   | | At once | 87 | 87 | 87 | 86 | 86 |
   | The day to a tunnel | An eye's pace | 9 | 12 | 16 | 31 | 37 |
   | | At once | 36 | 36 | 36 | 37 | 37 |

   `render.exposure` holds the first frame to a level of the settled one both ways, and the flag to the slow way; `render.cuts` holds the two rooms with an exposure that adapts to the same bounds as with a fixed one. A drive through the tunnel with no cut is
   the same to the byte.
2. **Fades after a cut** (mended in part): what was fading as the cut came, or changes level by it, is whole at once. What is still read after the cut comes some three frames late and then fades over 0.3 s, as was agreed, and that is what the rocks and
   the rooms show: they measure the same as before, to the last digit. On lavapipe at 480 x 270, the eighth frame of the rocks is 4.69 levels off, and 0.20 with no fades; of the corridor to its door 1.05, and 0.55. To have it whole too is a look, a step in
   detail at the third frame in place of a third of a second of dither: to be decided.
3. **The environment's cube** by a planet (mended): a cut bakes it at once, where it waited up to 16 frames from the last bake. That wait was met only where the sky had been baked in the quarter of a second before the cut, as on
   a flight or after a short shot. A ball of rough metal, 400 km over a planet on the one side and then on the other, then showed the planet on the wrong side of it for up to 14 frames. Lavapipe, 640 x 360, levels of 255 off and pixels more than 24 off:

   | | 1st | 2nd | 4th | 8th |
   | --- | --- | --- | --- | --- |
   | As it was | 6.12, 22930 | 6.07, 22673 | 6.02, 22464 | 5.99, 22379 |
   | Baked at the cut | 0.21, 522 | 0.14, 278 | 0.10, 60 | 0.05, 9 |

   The bake takes 1.1 to 1.9 ms of the cut's frame, over the station in low orbit at 2560 x 1440 on the RTX 5070 Ti, which was paid some frames later before. A frame with no cut has none.
4. **Clothes** (mended). A cut by a leap of 1 to 8 m was not known, so a coat came from the skin's shape to the cloth's over half a second of the new shot; they now cut by the history's own rule (`ViewCut`). And cloth flew after whoever was set down elsewhere. How far a
   coat's furthest vertex is from how it hangs settled, in metres, the wearer stood still after a leap of 10 m, the worst over the first 1.5 s:

   | Before the leap | As it was | Now, in the leap's frame | After it |
   | --- | --- | --- | --- |
   | Standing | 0.03 | 0.01 | 0.03 |
   | Running at 3.5 m/s | 0.50 | 0.32 | 0.29, as the clip fades to standing |
   | Carried at 8 m/s | 0.67 | 0.25 | 0.08 |
   | Carried at 14 m/s | 0.67 | 0.47 | 0.08 |
   | Falling at 14 m/s | 0.66 | 0.66 | 0.08 |
   | Standing far off, stepped every 20 frames, 1.5 m aside | 0.27 | under 0.05 | under 0.05 |

   Left: the leap's own frame, as how they go after it is known by the next; and a hop of under 8 cm in a frame, which cannot be told from a start and swings a coat 0.26 m.
5. **Far echoes** (mended) did not know a cut of under 30 m, and were slow over a longer one. Cut 25 m through a wall, from between it and a cliff to where another cliff answers, a clap came back from the two behind the wall for three quarters of a second, as loud as
   it should have from the one before the listener; then from nowhere, and from where it should only after 1.1 to 1.3 s. It now comes back to the sample as it does to one who was always there, from the cut's own frame, and a note held over the cut has no step. Nothing of it is
   on the audio thread. What sounded before the cut still comes back after it, for up to 1.7 s: the shot before's, and left.

## The user's to decide

Item 2's other half: what is read after a cut, as a step in detail or as a third of a second of dither. Filmed both ways (2027-01-02), the same shots in step, 2560 x 1440 at 60 on the RTX 5070 Ti, in the primary checkout's `build/show/2027-01-02-what-loads-after-a-cut/`, by `fade_in 0.3`,
as it is, and `fade_in 0`. A recording waits for what is not in and so hides it: these were drawn once a picture, at the pace of play, by a build with the patch that lies beside them, which is not in the engine. With each pair is a sheet of the 1st, 2nd, 3rd, 4th, 8th and 22nd frames side by side.

The rocks, 600 m off to 100 m, in levels of 255 off the same view settled:

| | 1st to 3rd | 4th | 8th | 16th | 22nd |
| --- | --- | --- | --- | --- | --- |
| Fades in over 0.3 s, as it is | 3.6 | 3.6 | 3.4 | 2.8 | 1.3 |
| Whole as it comes | 3.6 | 1.3 | 0.5 | 0.1 | 0.0 |

- **As it is,** the coarse rock with its dark blotches is seen for some 20 frames, and no frame is more than 0.6 levels from the one before.
- **Whole as it comes,** it is so for three frames, and then steps: by 2.6 levels at the 4th, 0.8 at the 7th and 0.3 at the 10th.
- **The corridor to its door** is now the same both ways, to 0.03 levels in every frame, and by fixed-step screenshots too: 0.02 at 960 x 540 and 2560 x 1440, 0.1 at 480 x 270. The half level between them in the tables above was not found again, and why was not looked into. The rocks are the shot to judge by.
- `fade_in 0` is without fades everywhere. If it is to be whole after a cut, what a cut's first frames asked for is to be told from what comes in as one walks, which fades still; that is not built.

**Done when** the test of step 3 is in the render suite with a bound for each history, and each fault above is mended, or decided on by the user.
