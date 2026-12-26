---
title: 'Motion blur and lens flares'
description: 'Two lens effects for shots and for play'
date: '2026-12-27'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies: null
    references: null
---

A shutter's blur along what moves, and the flare of a bright light in a lens.

<!--more-->

## What remains

- **Motion blur** by the motion the prepass lays down, for a shot's lens first, where [depth of
  field](../../../rendering-effects.md#depth-of-field) is, and in play only if the player asks. Transparent draws and
  particles have no motion of their own, so they blur with what is behind them.
- **Lens flares:** ghosts and streaks from the brightest of the frame, faded as the light goes behind something. Kept
  off by default: a lens belongs to a camera, not to a pilot's eye.
- Neither is drawn where the mask says unprocessed, so a cockpit's screens stay sharp.

**Done when** a shot past a spinning truss blurs along its turn with no smear over what stands still before it, and
both cost nothing when off.
