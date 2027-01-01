---
title: 'Views that show what things cost'
description: 'Texels, triangles, and what is too much'
date: '2027-01-01'
author: Ivan Hawkes
params:
    completionDate: '2027-01-02'
    due: null
    dependencies: null
    references:
        - p6-ep-j79-texture-streaming
        - p4-ft-j237-a-town-of-hundreds
---

Debug views by which an artist sees at a glance what has more than it needs, and where a scene's budget goes.

<!--more-->

The user's (2027-01-01): a view of texel density, to spot an object with more texels than it needs, and the same for triangles, to keep an eye on budgets. The [views there are](../../../rendering.md#the-debug-views) are for finding faults of light and motion, and none says what a thing costs.

## For all of them

- A **key on the screen** of what the colours mean, and the number and the name of the thing under the mouse.
- By the console's `view` and F3 as the others, and by a run's option, so that a picture or a film of one can be taken.
- Blue is less than is wanted, green right, red more, and the marks are the game's to set.
- Nothing is paid while none is shown.

## The panel, first

The user's (2027-01-01): with so many views, a box of the dev tools to turn them on and off, and a list to choose from where one shuts out another. A **Views** panel, opened by F1 with the rest:

| | What | How it is chosen |
| --- | --- | --- |
| **One at a time:** what the surfaces are painted with | Shaded, and every view of `Render::kDebugViews`, in groups: light, cost, surface, motion | A drop-down, with what the one chosen shows, and next and back |
| **Any together:** what is laid over the picture | Physics' shapes, walkers' ground, rooms, the octree, the picked thing's bounds | A box to tick each, with its own settings under it while it is on: the octree's distance and colours, say |
| **Ways of drawing** | The culling held still | A box to tick, with a line on the screen while it is on, since the picture is then wrong on purpose |

- **One list for all of it.** A view says its name, its group, its key's colours, its marks and its settings once, and the panel, F3, the console and a run's options all read that, so that a new view is in all four without a line more, and they never differ.
- A view that this run cannot have is there and greyed, with why: `rays` on a card that traces none.
- **All off** in one press, and sets kept by name (a level's artist wants texels, levels and bounds), with the last one back at the next start only if it is asked for.
- The key of colours stays on the picture with the panel shut. What is laid over it today by `bodies` and `navigation`, and the Scene panel's box for bodies, move here; the commands stay.
- A game's own overlays are added as the engine's are.

## Asked for

1. **Texels** (`view texels`), three questions, which one picture cannot answer:
   - **From here:** texels a pixel. Blue is blurred, and red is finer than the screen can show from where the camera is. Alone it misleads, as all that is far off is red.
   - **In the world:** texels a metre, against the game's mark, so that a crate and the wall behind it match.
   - **Ever:** the finest level that the run has wanted of each texture, which streaming's feedback knows already. One whose finest was never wanted, after an artist has walked all over the place, is too large. It is the surest of the three, and is a list as well as a colour, with the memory that would be saved.
2. **Triangles** (`view triangles`): pixels a triangle, of the level that is drawn. Under about four pixels they cost more than they show. And a metre's triangles of the finest level, as for texels.

3. **The worst first:** a list in the dev tools of what is in the scene by texture memory, triangles, draws and the size of its acceleration structure, with the scene's totals against its marks; a line chosen lights the thing up. A picture says where; this says what to mend first.

The third was suggested with the two, and the user took it (2027-01-01). **It comes after [J234](p0-ft-j234-recordings-kept-as-masters.md)** (their word).

## The rest, on cards of their own

To be done after, and of high priority (the user's): [overdraw and shadows](../../01-to-do/rendering/p0-ft-j239-views-of-overdraw-and-of-shadows-cost.md), [levels of detail and culling](../../01-to-do/rendering/p0-ft-j240-views-of-detail-levels-and-of-culling.md), [a surface's own values](../../01-to-do/rendering/p0-ft-j241-views-of-a-surfaces-own-values.md). What is [for all of them](#for-all-of-them) holds there too.

The octree's view is [J237](../../01-to-do/network-and-scripts/p4-ft-j237-a-town-of-hundreds.md)'s, and walkers' ground and physics' shapes have theirs.

## Built (2027-01-02)

- **The one list** (`App::ViewList`) and the Views panel over it: a view is a row of `Render::kDebugViews` and is then in the panel, F3, the console and `--view`, as J239 to J241 will add theirs. The Scene panel's box for bodies is gone. The octree's overlay and the culling held still come with [J237](../../01-to-do/network-and-scripts/p4-ft-j237-a-town-of-hundreds.md) and [J240](../../01-to-do/rendering/p0-ft-j240-views-of-detail-levels-and-of-culling.md).
- **Five [views of cost](../../../rendering.md#the-views-of-cost):** `texels`, `texels-metre`, `texels-ever`, `triangles` and `triangles-metre`, with their key, what is at the pointer and its name.
- **[The worst first](../../../rendering.md#the-worst-first):** the panel What costs most, and `costs`. A thing is listed by its largest share of any of the scene's totals, and not of the marks, by which ten times the triangles came third.
- `scene/costs.yaml` has the two planted faults. Each is red in its view and named at the pointer, and the list begins with the two of them.
- On the walk through the ground sample, `costs unwanted` names `pool-sludge-color.ktx2`: 2048 wide, 1024 would do, 4 MiB of 5.3 less.

**A frame with no view on costs what it did.** Before and after, in Release on the RTX 5070 Ti, the lanes frozen, the middle of three runs of 300 frames taken by turns (2027-01-02), in milliseconds:

| | The GPU's frame | The CPU's render |
| --- | --- | --- |
| The station among 10,000 rocks, 480 x 270 | 0.378, 0.380 | 3.60, 3.59 |
| Two rooms, 2560 x 1440 | 6.995, 6.980 | 0.51, 0.50 |
| The ground sample's grass, 2560 x 1440 | 3.103, 3.103 | 1.02, 1.00 |

While the panels are shown, the key is at their left, or at 1920 wide it lay over the list of the worst.

**Done when** every view and overlay there is can be had from the panel, the console, F3 and a run's option by one list, a test holding them to it; two that shut each other out cannot both be on; an object made with four times the texels, and one with ten times the triangles, that its neighbours have are each plain to see in their view and named by it; the list names both first; a texture never wanted whole is found by a walk through the ground sample; and a frame with no view on costs what it did.
