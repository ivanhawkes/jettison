---
title: 'Upscaling'
description: 'Drawn small, shown at the monitor''s size'
date: '2026-12-27'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies: null
    references:
        - p6-ep-j49-temporal-foundation-glossy-reflections
---

The scene drawn at a share of the monitor's size and brought up to it from several frames.

<!--more-->

## Why

It buys more than any one effect saves, and most of all from those that cost by the pixel: reflections, soft shadows,
fog and probes. At 1440p from 1080p it is a little over half the pixels.

## What exists

[Temporal anti-aliasing](../../../rendering-effects.md#temporal-anti-aliasing) at one sample a pixel, with the jitter,
the motion and the history an upscaler needs, at full size.

## What remains

- **The resolve** writes at the monitor's size from a smaller frame. Our own, grown from the one we have, or a
  library's; to settle.
- **Textures** a level finer by the share, and the UI, the outlines and the grade at full size.
- **A setting** of a few shares, and perhaps one that follows the frame's time.

**Done when** small lettering and thin struts at two thirds are judged good at 1080p and 1440p on the user's monitor,
still and moving, and what it saves is measured.
