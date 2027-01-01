---
title: 'Fog and light shafts'
description: 'Haze, lit fog and fog placed by hand'
date: '2026-12-27'
author: Ivan Hawkes
params:
    completionDate: '2027-01-01'
    due: null
    dependencies: null
    references:
        - p4-ep-j133-decorated-station-interiors
---

Haze over distance, fog that shows the light passing through it, and fog an artist places.

<!--more-->

## What it is

There is a scene's [haze](../../../rendering.md#haze) and a planet's air, and the haze shows [light shafts](../../../rendering.md#light-shafts). In three steps, each of use alone. Everything seen through the fog reads the same
fog by one function: surfaces, glass, particles and rays' hits, or it shows a seam ([the
rules](../../../rendering.md#what-a-new-effect-keeps-to)).

Two levels where it is costly, a cheap one for every day and a full one, as the glossy reflections have.

## Cards

- [x] [Haze over everything](../../03-done/rendering/p4-ft-j134a-haze-over-everything.md)
- [x] [Light shafts in fog](../../03-done/rendering/p4-ft-j134b-light-shafts-in-fog.md)
- [x] [Fog placed by artists](../../03-done/rendering/p4-ft-j134c-fog-placed-by-artists.md)
