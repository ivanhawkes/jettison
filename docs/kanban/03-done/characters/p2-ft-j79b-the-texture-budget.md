---
title: 'The texture budget'
description: 'One budget over the material textures'
date: '2026-12-03'
author: Ivan Hawkes
params:
    completionDate: '2026-12-03'
    due: null
    dependencies: null
    references:
        - p6-ep-j79-texture-streaming
---

The texture budget, J79b, J79's second step.

<!--more-->

One budget over what the material textures hold on the device (`--texture-budget <MiB>`, the setting
`render.textureBudget`, `RendererOptions::textureBudget`; 2 GiB, `kDefaultTextureBudget`, a best
guess), in `FrameStats::textureBudget`, the Renderer panel and `--benchmark`. A streamed texture's
want is now its draws' finest in the last frame that drew it, and once the frame's materials are
resolved `MaterialCache::PlanTextures` plans every streamed texture, in the order of their paths,
through the geometry budget's planner (`PlanLevels`) with a new order (`LevelOrder::MostShort`): the
texture furthest short of its want gains a level first, planned again until nothing gains, and the
levels of textures not wanted, or wanted coarser, are given up for it, the least recently wanted
first; over the budget the least short give way first. Its bytes for each count of levels come from
their sizes in the format given (`TextureLevelBytes`). `BeginFrame` reads what the plan gives,
coarser reads first.

**Decided:** one planner for both budgets, the order the only difference; a texture given fewer
levels reads its coarser ones again from its file rather than copying them on the device, as J79a
reads the finer. Exit criterion as met: four copies of the MetaHuman Betty at 0.6 to 10 m on the RTX
5060 Ti hold 141.9 MiB of the 219.8 MiB their textures take whole, the same frame to the pixel in a
budget of 142 MiB as unbounded, the nearest head's finest levels resident, and in 100 MiB 7 pixels
of the second figure differ; the render suite holds four copies of the 2048 floor grid on lavapipe
within a budget of their wants, the four near given level 1 each, then spread out the nearest given
level 0 and the others give way to their wants, and plans the new order's serving, giving way and
evening out; the app suite parses the flag; all 50 reference frames unchanged to the pixel on
lavapipe in the default budget ([the texture budget](../../../rendering.md#the-texture-budget))
