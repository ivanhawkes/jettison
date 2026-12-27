---
title: 'Grass and ground cover'
description: 'Low plants painted on, placed by the GPU'
date: '2026-12-28'
author: Ivan Hawkes
params:
    completionDate: '2026-12-28'
    due: null
    dependencies:
        - p6-ft-j136f-ground-painted-and-blended
        - p6-ft-j136h-ground-seen-from-far-off
    references:
        - p6-ep-j136-ground-plants-and-water
        - p6-ft-j136b-plants-by-the-thousand
---

Grass, and then what grows low among it, painted on in Blender with a brush (asked for by the user, 2026-12-28).

<!--more-->

Split from [plants by the thousand](../../01-to-do/rendering/p6-ft-j136b-plants-by-the-thousand.md), which keeps what is solid.

[What a kind is made from](../../../terrain.md#plants), [how it is drawn](../../../rendering.md#plants), and [how it is painted](../../../painting-ground.md#painting-plants).

- **Grass** on the sample's hills, wherever they are of grass, in patches of taller, lighter and drier.
- **Long grass** (the user's: "there should be some groupings of long grass"), a kind of its own: 0.4 to 0.9 m high, its blades arching, some with heads of seeds and
  some of straw, swaying more than the short. It stands in groups with short grass or bare ground between, here and there by itself and more where grass meets dirt, and by its own paint.
- **Ground cover:** clover, daisies and poppies in groups among the grass, low shrubs on dirt, and ferns where they are painted.
- **The models** are made by `scripts/make-plant-models.py`, the same bytes each run, as real triangles in four levels of detail.
- **The add-on** paints a kind as it does a material: a tint where it is more or less than grows by itself, a brush that takes it back to that, a mask saved, and Blender's own undo.
- **Off, everyday and costly** by `--plants` or the display settings.

**Decided** ([rendering](../../../decisions.md#rendering)): real triangles and no cards; nothing kept for a plant; the ground darkened beneath them in place of a shadow, and no ray that hits them;
long grass a kind of its own; and paint that goes both ways from a middle grey.

**Met:**

- A kind's paint made white while a debug game ran showed there some 2 s after it was saved: a bed of poppies over the grass.
- Placement is the same in every run, and by the same source on the CPU in the render suite; no pinned hash moved.
- The cost at 1440p on the RTX 5060 Ti, all seven kinds, the machine not quiet: 0.34 to 0.40 ms everyday of the 1 allowed, and 0.67 to 0.88 of the 2.5 at the costly level
  ([the table](../../../rendering.md#plants)).
- A plant is drawn by its file's levels of detail (`render`). Until then each was drawn at its finest at any distance, which the first timings on a quiet machine had in them.
- No band, ring or pop between 20 and 150 m at either level, through ten seconds' slow drive recorded frame by frame, and from nine metres up.
- Turned off, the frame is the same to the byte as with none planted.
- None stands on a road or its shoulder, whatever is painted (`cook`).
- Strokes with a real brush, more, none and back as it grows, and their undoing, in Blender on a display of its own.

**Known limits:** a mirror shows the ground without its plants; turned off, a tile's two or three small images of what grows there are loaded all the same; and one breeze blows everywhere.
