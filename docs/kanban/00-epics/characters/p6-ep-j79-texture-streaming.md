---
title: 'Texture streaming'
description: 'In three steps, J79a to J79c'
date: '2026-12-01'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies: null
    references: null
---

Texture streaming, done 2026-12-03 in three steps, with two costs unmeasured.

<!--more-->

## The plan

Done 2026-12-03 in three steps
([J79a](../../03-done/characters/p2-ft-j79a-a-textures-coarsest-levels-first.md),
[J79b](../../03-done/characters/p2-ft-j79b-the-texture-budget.md),
[J79c](../../03-done/characters/p2-ft-j79c-a-textures-finer-levels-faded-in.md)): the coarsest
levels loaded first, the finer read by range as draws near, within a texture budget, and faded in as
they arrive. **Left:** two of J79a's costs unmeasured, a level placed by waiting on the queue (a
hitch when many land at once) and the texture-coordinate density's load time on a MetaHuman-sized
mesh.

**Needs:** [J43](../geometry-and-ray-tracing/p6-ep-j43-geometry-streaming.md)

**Touches:** [J71](../rendering/p6-ep-j71-fades-for-what-loads-late.md)'s texture fade

## Cards

- [ ] [Texture streaming's unmeasured costs](../../01-to-do/characters/p6-ft-j79-texture-streamings-unmeasured-costs.md)
- [x] [The texture fade's clamp at the sample](../../03-done/characters/p2-ft-j79-the-texture-fades-clamp-at-the-sample.md)
- [x] [A texture's coarsest levels first](../../03-done/characters/p2-ft-j79a-a-textures-coarsest-levels-first.md)
- [x] [The texture budget](../../03-done/characters/p2-ft-j79b-the-texture-budget.md)
- [x] [A texture's finer levels faded in](../../03-done/characters/p2-ft-j79c-a-textures-finer-levels-faded-in.md)
