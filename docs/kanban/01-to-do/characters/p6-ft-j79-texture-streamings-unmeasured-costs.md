---
title: 'Texture streaming''s unmeasured costs'
description: 'Queue waits and the density''s load time'
date: '2026-12-03'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies: null
    references:
        - p6-ep-j79-texture-streaming
---

What [J79](../../00-epics/characters/p6-ep-j79-texture-streaming.md), texture streaming, left: two
of J79a's costs unmeasured.

<!--more-->

The texture-coordinate density's load time on a MetaHuman-sized mesh, unmeasured.

The other cost, a level placed by waiting on the queue, went with
[J174](../../03-done/rendering/p2-ft-j174-textures-placed-a-few-a-frame.md) on 2026-12-28: the copies are in the
frame's own commands, and nothing waits for the queue.

**Done when** that time is measured on Betty, in a release build, and written in [characters](../../../characters.md#j79-texture-streaming).
