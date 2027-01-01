---
title: 'Texture streaming'
description: 'In three steps, J79a to J79c'
date: '2026-12-01'
author: Ivan Hawkes
params:
    completionDate: '2027-01-01'
    due: null
    dependencies: null
    references: null
---

Texture streaming, done 2026-12-03 in three steps, its last cost measured 2027-01-01.

<!--more-->

## The plan

Done 2026-12-03 in three steps
([J79a](../../03-done/characters/p2-ft-j79a-a-textures-coarsest-levels-first.md),
[J79b](../../03-done/characters/p2-ft-j79b-the-texture-budget.md),
[J79c](../../03-done/characters/p2-ft-j79c-a-textures-finer-levels-faded-in.md)): the coarsest
levels loaded first, the finer read by range as draws near, within a texture budget, and faded in as
they arrive. **Left:** nothing; J79a's two unmeasured costs are settled, one by J174 and one measured.

**Needs:** [J43](../geometry-and-ray-tracing/p6-ep-j43-geometry-streaming.md)

**Touches:** [J71](../rendering/p6-ep-j71-fades-for-what-loads-late.md)'s texture fade

## Cards

- [x] [Texture streaming's unmeasured costs](../../03-done/characters/p6-ft-j79-texture-streamings-unmeasured-costs.md)
- [x] [The texture fade's clamp at the sample](../../03-done/characters/p2-ft-j79-the-texture-fades-clamp-at-the-sample.md)
- [x] [A texture's coarsest levels first](../../03-done/characters/p2-ft-j79a-a-textures-coarsest-levels-first.md)
- [x] [The texture budget](../../03-done/characters/p2-ft-j79b-the-texture-budget.md)
- [x] [A texture's finer levels faded in](../../03-done/characters/p2-ft-j79c-a-textures-finer-levels-faded-in.md)
