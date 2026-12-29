---
title: 'Ribbons and debris'
description: 'Trails in one piece, and particles with shapes'
date: '2026-12-27'
author: Ivan Hawkes
params:
    completionDate: '2026-12-29'
    due: null
    dependencies: null
    references:
        - p4-ep-j145-richer-particles
---

A trail drawn as one strip, and particles that are small models.

<!--more-->

## Done

On 2026-12-29:

- **[Ribbons](../../../rendering-effects.md#ribbons):** `ribbon` on an emitter draws one strip through the places it has been, with a picture along it or none. A turn does not fold it, and where it turns back on itself it ends square and begins again.
- **[Debris](../../../rendering-effects.md#debris):** `debris` on an emitter throws small models, tumbling, that land and lie flat. They are draws as any model's are, so their light, shadows, motion and levels of detail are the ones every model has.
- **In rays:** every piece is in the ray structures, for 0.08 ms of a thousand; with the sun's shadows by rays, one left out would cast none.
- **`scene/ribbons.yaml` and `scene/debris.yaml`,** and the reference views `ribbons`, `debris`, `debris-rays` and `debris-lying`.

The user judged the film and the stills on 2026-12-29: "ribbons and debris are looking good".

## Left out

- **Pieces that land on one another.** A heap is as flat as what it lies on.
- **The processor's part under 0.3 ms.** A thousand pieces take about 0.6 ms of its time a frame, down by a quarter from the first build. The rest is what any thousand draws take; to have it back the GPU would choose the pieces, as it does still things
  ([what that needs](../../../rendering-effects.md#what-ribbons-and-debris-cost)).

## Exit criterion, met

A craft going round leaves a whole trail (`ribbons`), and a burst of a thousand pieces casts shadows with no trails behind them (`debris`, `debris-rays`). The marks, set before either was built, on an RTX 5060 Ti at 2560 x 1440:

| What | Mark | [Measured](../../../rendering-effects.md#what-ribbons-and-debris-cost) |
|---|---:|---:|
| A ribbon of the usual length | 0.2 ms | 0.05 ms |
| A thousand chips with their shadows | 0.5 ms | 0.29 ms by rays, 0.22 ms by maps |
