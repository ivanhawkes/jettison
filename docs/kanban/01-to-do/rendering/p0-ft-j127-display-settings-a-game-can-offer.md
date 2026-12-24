---
title: 'Display settings a game can offer'
description: 'Vsync, frame limit, fullscreen and ray tracing'
date: '2026-12-24'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies:
        - p6-ft-j47-sharp-ray-traced-reflections
    references:
        - p4-ft-j26-the-palette-as-a-player-setting
---

What a player sets of the picture, readable and settable by a game's own screen and kept in `settings.yaml`.

<!--more-->

Placed by the user on 2026-12-24, after [J47](../../03-done/geometry-and-ray-tracing/p6-ft-j47-sharp-ray-traced-reflections.md), which
adds a path of its own to switch. Manifest's screen over it is its L123.

## What exists

- The paths' switches (`render.rayTracing`, `render.rayShadows`, `render.rayOcclusion`, `render.meshlets`,
  `render.megaGeometry`) and the two memory budgets, read as the program starts, from the settings or the command line.
- The reason each path is off, logged by `ChoosePaths`, which no game can read.
- The swapchain takes mailbox where the driver has it and FIFO otherwise, with one image more than the least: no choice.
- The window's size from the command line alone. No fullscreen and no limit on the frame rate.

## What remains

- **Vsync:** on (FIFO), mailbox, or off (immediate), changed while running by making the swapchain again. A mode the
  surface lacks is said to be lacking, never silently another.
- **A frame limit,** none by default, that waits without spinning a core and leaves the fixed step alone.
- **Fullscreen or windowed,** on the monitor the window is on, and the window's size kept.
- **For a game:** what can be set, its value, whether this device can have it and why not, and whether it takes a restart;
  setting one keeps it. The ray-traced paths change without a restart where that is small, and say so where it is not.

Not double or triple buffering: the driver decides how many images there are, so the switch could do nothing.
A capture, a benchmark and an offscreen run keep what they have now, whatever the player's settings.

**Done when** the ground sample's settings screen changes each of these live or says it takes a restart, a second run starts
with them, a device without ray tracing shows why, and every reference view is unchanged.

**Feature doc:** [rendering](../../../rendering.md) and [the app shell](../../../app-shell.md).
