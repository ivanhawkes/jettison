---
title: 'A film shows its dither as a grid'
description: 'Dots fixed to the screen on plain surfaces'
date: '2026-12-29'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies: null
    references:
        - p4-ft-j175-the-last-rounding-dithered
        - p3-ft-j159-a-run-written-out-as-video
---

Dots fixed to the screen on plain surfaces.

<!--more-->

## What is wrong

Since [J175](../../03-done/rendering/p4-ft-j175-the-last-rounding-dithered.md) a recording's change of colour goes by 10 bits and is brought down to 8 by ffmpeg's ordered dither: a grid of 8 by 8 fixed to the screen. x264 keeps it in some blocks and smooths it off in others. The user saw a noisy texture in the corridor's film, which is most likely this (2026-12-29).

On a plain wall of the two rooms at 4K the part of the grain that is locked to the screen is 0.20 of a level so, 0.015 in the films before, and 0.01 with the error scattered (`zscale=dither=error_diffusion`) from the same frames. The engine's own frames have 0.01.

## What remains

- **`scripts/record-video.py`** scatters the error, and the smooth sky of J175 still has no steps. Its time beside the present one.
- **What a video's encoder is given to keep** of it: the rate, and how it looks once YouTube has encoded it again.

**Done when** the user finds the corridor's film clean, J175's sky is still smooth, and a test holds the grid's part under 0.05.
