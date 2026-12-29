---
title: 'Ribbons and debris'
description: 'Trails in one piece, and particles with shapes'
date: '2026-12-27'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies: null
    references:
        - p4-ep-j145-richer-particles
---

A trail drawn as one strip, and particles that are small models.

<!--more-->

## What remains

- **A ribbon** is built ([ribbons](../../../rendering-effects.md#ribbons), `scene/ribbons.yaml`) and is to be timed.
- **Debris:** a model for a particle, tumbling, lit as any opaque surface is, in the depth and the shadows, and with
  its motion told as [the rules](../../../rendering.md#what-a-new-effect-keeps-to) ask.
- **In rays:** debris is left out of the ray structures unless its cost there is shown to be small.

**The marks,** set before either was built, on an RTX 5060 Ti at 2560 x 1440: 0.2 ms for a ribbon of the usual length,
and 0.5 ms for a thousand chips with their shadows.

**Done when** a turning ship leaves a whole trail, a burst of a thousand chips casts shadows with no trails behind
them, and both are measured.
