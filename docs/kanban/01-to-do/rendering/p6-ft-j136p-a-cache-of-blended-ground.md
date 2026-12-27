---
title: 'A cache of blended ground'
description: 'For a game with many layers and decals'
date: '2026-12-27'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies:
        - p6-ft-j136h-ground-seen-from-far-off
    references:
        - p6-ep-j136-ground-plants-and-water
        - p4-ft-j133d-decals
---

The blended ground kept in pages of a large texture and used again while the camera sees it. An option for a game
whose ground has more decals and layers than a pixel can blend anew each frame. [Why it is
last](../../../terrain.md#options).

<!--more-->

## What remains

- **First, a measure:** the frame that needs it, with its decals, blended each frame. If that is within the budget,
  stop here.
- **Pages** filled by the blend's own function, chosen by what the last frame asked for, so many a frame at most.
- **Decals** on the ground drawn into it.

**Done when** the frame measured first is cheaper with it, at rest and at 50 m/s, and no page shows late.
