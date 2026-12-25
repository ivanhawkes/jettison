---
title: 'A setting asks no CPU for rays'
description: 'Rays kept on, on a CPU device; and the reason'
date: '2026-12-25'
author: Ivan Hawkes
params:
    completionDate: '2026-12-25'
    due: null
    dependencies:
        - p0-ft-j127-display-settings-a-game-can-offer
    references: null
---

A settings file from a graphics card started its game tracing on a CPU device, at seconds a frame.

<!--more-->

Found by Manifest's video settings screen (its L123), which kept no part of ray tracing as on, and guessed that it ran on a
CPU device, to do without what is here.

## What was built

- **Only the command line asks a CPU device for rays.** `render.rayShadows`, `render.rayOcclusion` and `render.rayReflections` kept
  `true` are given to the renderer as nothing said (`DisplayControl::Paths`): on a graphics card they are on by that, on a CPU
  device off. `--ray-shadows` and its like trace there as before. `false` is off everywhere.
- **The reason is its own**: `PathOff::Cpu`, where it was `Switched`, and `kWhyCpu` (`display.why.cpu`) in the four languages. It is the
  choice's before ray tracing being off is, so a screen knows a CPU device by it however the settings stand. Setting one on there is
  refused.

**Settled:** the shell tells a flag from a setting, not `ChoosePaths`, whose rule stays "off on a CPU unless asked". A `true` kept is
shown as chosen and lacking, and stays in the file for the graphics card. `render.rayTracing` itself is on on a CPU device, as before:
nothing is drawn by it there until a part is asked for.

**What Manifest sees:** `App::kWhyCpu`; its own guess, its own words for it and the taking of `true` out of the file can go.

## Exit criterion, met

The `app` suite starts a CPU device with all three kept on, finds them off for `kWhyCpu` and refused, and on on a graphics card and by
the flag; the `render` suite holds the reason of each, and that a device without ray queries is said to lack them.

**Feature doc:** [display settings](../../../app-shell.md#display-settings).
