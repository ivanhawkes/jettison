---
title: 'Display settings a game can offer'
description: 'Vsync, frame limit, fullscreen and ray tracing'
date: '2026-12-24'
author: Ivan Hawkes
params:
    completionDate: '2026-12-25'
    due: null
    dependencies:
        - p6-ft-j47-sharp-ray-traced-reflections
    references:
        - p4-ft-j26-the-palette-as-a-player-setting
---

What a player sets of the picture, readable and settable by a game's own screen and kept in `settings.yaml`.

<!--more-->

Placed by the user on 2026-12-24, after [J47](../geometry-and-ray-tracing/p6-ft-j47-sharp-ray-traced-reflections.md), which
adds a path of its own to switch. Manifest's screen over it is its L123.

## What was built

- **For a game** (`app/DisplaySettings.h`, `app/Game.h`): `Shell::DisplaySettings()` lists the ten settings, each
  with its value, what the run has and why that differs, its choices with why this run cannot have one, whether a
  change takes a restart, and a number's bounds; `Shell::SetDisplaySetting(key, value)` sets one and keeps it.
  Names, values and reasons are keys of `strings/<language>/display.yaml`, in English, German, French and Japanese.
  The rules are the shell's (`src/DisplayControl.h`). The console's `setting` does the same.
- **Vsync** (`render.vsync`): on, mailbox or off, by making the swapchain again after the frame being drawn.
- **A frame limit** (`render.frameLimit`, `src/FramePacer.h`), none by default.
- **Fullscreen** (`render.fullscreen`), at the start or while running, and the window as it was again.
- **The ray-traced paths** off and on between frames (`IRenderer::SetPaths`), and the texture budget
  (`SetTextureBudget`). `PathOff` says why a path is off, for more than the log.
- **The ground sample's settings screen** lists them all, and `base.rcss` has `button.chosen`, the one in use of a row.
- **The meshlet page pool** stops at the most the device gives one buffer: a large geometry budget asked for more, which
  failed the start, and a player could now have kept one.

How each works is in [display settings](../../../app-shell.md#display-settings) and
[presenting](../../../rendering.md#presenting).

## Decisions

- **The default stays mailbox where the surface has it,** and FIFO otherwise. A mode kept that the surface lacks is FIFO
  for the run and said to be lacking; the setting is left as it was.
- **What takes a restart:** a path the run did not start with, meshlets, and the geometry budget, which sizes the page
  pool. A path the run started with changes at once.
- **The frame limit** is one sleep before the frame reads its clocks, from 30 to 1000 a second; the slower of it and vsync
  sets the pace.
- **Fullscreen fills the monitor in the mode it is in,** and is made so at the start, so no resize follows the first frame.
  On Wayland it is the primary monitor, since a program is not told where its window is.
- **A run held to a reference reads none of the player's settings:** the smoke test, a benchmark, a capture, a fixed frame
  step and `--offscreen`. A flag holds its setting for the run, and `--window` starts in a window.
- **A budget in the settings is 64 MiB at least;** the flags still take less, for a test.
- **`render.megaGeometry` is not offered:** nothing draws by it, so its switch would do nothing. Nor is double or triple
  buffering, since the driver decides how many images there are.

## Exit criterion, met

- The `sample-ground` suite clicks the settings screen: one setting changes at once, one says it takes a restart, and ray
  tracing on a device without it is refused with its reason, in English and then German. The `app` suite sets each
  setting, starts again with them, and holds the refusals, a file's bad values, the command line, the held runs and every
  word in every language; the limit is paced by times given to it. The `render` suite turns each path off and on, to the
  byte the frame of a run started so, and GLFW's null platform's window fills its monitor and is given back.
- Under Xvfb on lavapipe the ground sample went between a window of 1280 by 720 and 1920 by 1080, took each present mode in
  turn, and a second start had what the first kept, with nothing from the validation layer.
- Ten reference views, the ground's, the budgets' and the traced ones' among them, differ by no pixel; every view is the
  gate's to hold.

Not seen: a Wayland compositor, or a card's own present modes. The Japanese screen draws boxes in the ground sample, which
ships no face for it.

**Feature doc:** [rendering](../../../rendering.md) and [the app shell](../../../app-shell.md).
