---
title: 'Bridges, kerbs and rings'
description: 'What a road cannot do yet'
date: '2026-12-27'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies:
        - p6-ft-j136m-roads-along-a-curve
    references:
        - p6-ep-j136-ground-plants-and-water
        - p4-ft-j133d-decals
---

What was left of [roads](../../03-done/rendering/p6-ft-j136m-roads-along-a-curve.md) when they were first built, since it would have doubled the work.

<!--more-->

The [design](../../../terrain.md#roads) is there.

## What remains

- **Bridges and tunnels:** a stretch between two nodes marked so that the ground is left alone, with a tick in Blender's panel. A model with its own collision goes
  there, its deck meeting the road's height, width and bank at both ends.
- **Rings:** a road that closes on itself, its strip's repeat fitted to whole ones round it. The add-on and the cook have two ends today, and the add-on refuses a closed curve.
- **Kerbs, posts and barriers:** models along the curve, at a distance from its edge.
- **A crossing's own lines:** decals ([J133d](p4-ft-j133d-decals.md)). Two roads that meet are mixed in height and have no strip there already.
- **In the sample,** a junction and a bridge.

**Done when** the rover drives a junction and a bridge across the sample's hills.
