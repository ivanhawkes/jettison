---
title: 'Smooth edges for the UI'
description: 'Round shapes blend with what is behind them'
date: '2027-01-02'
author: Ivan Hawkes
params:
    completionDate: '2027-01-02'
    due: null
    dependencies: null
    references:
        - p2-ft-j228-hud-displays-that-react
---

A round button, a ring and a border blend with whatever is behind them, and a bar's end moves smoothly. Seen by the user in the first [HUD that reacts](p2-ft-j228-hud-displays-that-react.md): "Beautiful round buttons is a must for a UI" (2027-01-02).

<!--more-->

## What was wrong

- **Shapes in steps.** The overlay drew RmlUi's triangles at one sample a pixel, the clip mask's too, and a gradient's hard edge (an arc's end, a sweep's) was in or out at each pixel.
- **Buttons that were not round.** RmlUi held a corner's radius to the box inside the border, so a round button had four flat sides and its inside was another shape than its ring.
- **A line round a glowing button.** RmlUi drew a shadow, its box and its border as one picture, already blended at its edge with what is behind.
- **The wing's line.** The drill shook its values each frame, and a fill's end and its picture went by whole pixels.

## What was built

- **Four samples a pixel** for the UI, its layers and its clip mask, resolved in linear light (`render.smoothUi`, `--smooth-ui`), for the window and for screens in the world alike. What lies along the pixels is the same to the byte. The shader mixes a gradient's hard edge across its pixel.
- **A border round any element** is a ring that shares its edge with what it holds: no seam, and a picture with no alpha channel never shows past it. Two patches to RmlUi, `rmlui-round-corners` and `rmlui-shadows-apart`.
- **Glides by a stylesheet's `transition`,** of whatever `data-style-…` sets and of a `progress`'s value, the rules reading the true value all along; a fill's end moves by parts of a pixel (`rmlui-glides`).
- **`| ceil`,** so a wait never shows 0 while any is left. The drill plays in hits and heals a second apart, and `drill shake` is the old shaking, for the test that wants it.
- **New wings and two icons,** one with an alpha channel and one without, drawn by `scripts/make-wings-pictures.py`. The cook copies a PNG under `ui/` as it is.

## What was decided

- Samples, and not a soft rim on each shape or a shader for a rounded box: [decisions](../../../decisions.md). Four, and not eight, which cost 0.184 ms and looked the same enlarged six times.
- Off on a CPU unless asked for, where each sample is work. It was first thought that lavapipe draws it wrong, which was [two of them in one process](../../../faults-of-others.md#drivers-and-tools-gone-round): the edges' tests run on lavapipe with the rest.

## What it costs

The output pass at 2560x1440 on the RTX 5070 Ti, Release, three runs of each:

| | No UI | The test mod's wings up |
| --- | --- | --- |
| Before, and with `--no-smooth-ui` | 0.038 ms | 0.082 ms |
| Four samples | 0.038 ms | 0.157 ms |
| Four samples, with the new wings | 0.038 ms | 0.160 ms |
| Eight samples | 0.038 ms | 0.265 ms |

It holds 88 MB of the card's memory there, and each layer 59 MB in place of 15.

**Exit criterion as met:** buttons at 24, 48 and 96 pixels, with both icons and both borders, over light and dark at 1080p and 1440p, were looked at enlarged six times and are round, with no seam. In a film of 14 seconds of the fight at 2560x1440 and 60, the wing's line glides one way after each blow and then stands: from one frame to the next it turned back 10 times, by 55 pixels of the wing's 16,700 at most, which are the film's own noise, where it did 233 times before, by up to 384. `OverlayRenderer: …` (on the RTX 5070 Ti), `Edges: …`, `Shapes: …` and the drill's cases hold each, and the new view `round-buttons` the shapes.

**Reference views moved,** by curves, gradients' hard edges and corners alone: `saves-de`, `clip-masks` with its two copies, and `ui-effects`.

**Not done here:** a button cut and bordered by an SVG is J246.

**Feature docs:** [UI](../../../ui.md), [making a HUD mod](../../../hud-mods.md).
