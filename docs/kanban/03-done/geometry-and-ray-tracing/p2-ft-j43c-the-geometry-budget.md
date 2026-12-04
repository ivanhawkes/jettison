---
title: 'The geometry budget'
description: 'J43''s third step'
date: '2026-11-30'
author: Ivan Hawkes
params:
    completionDate: '2026-11-30'
    due: null
    dependencies: null
    references:
        - p6-ep-j43-geometry-streaming
---

The geometry budget, J43's third step of five: one budget over what geometry holds on the device
(`--geometry-budget <MiB>`, the setting `render.geometryBudget`, 1 GiB by default until J43e
measures it), the page pool taking an eighth; its shares (the pool and its slots in use, meshlet
buffers, indexed levels, deformed vertices) in `FrameStats`, the dev tools' Renderer panel and
`--benchmark`, and the most they came to logged. A model's levels are laid out coarsest first, so
any count of them is a run from the start of its buffers
([decided](../../../decisions.md#rendering)); it is uploaded with its coarsest, and an indexed draw
wants the level `SelectLod` gives and draws the finest loaded; each frame every model wanted finer
loads a level more, the fewest loaded first, while the budget holds, giving up levels the last frame
did not want (`PlanLevels`); a draw by meshlets loads no finer level. Exit criterion as met: the
asteroid field with meshlets off in 0.5 MiB of the 0.9 MiB its levels take stays within it and draws
every rock, the same within the fuzz on lavapipe (the new reference view `field-budget`) and
offscreen on the RTX 5060 Ti; the other reference views unchanged but `dock-sequence`, whose shot
comes later in its sequence now that levels stream in as its camera moves; the smoke test passes on
both; the render suite plans levels under every case of the budget and checks the layout ([the
geometry budget](../../../rendering.md#the-geometry-budget))

<!--more-->
