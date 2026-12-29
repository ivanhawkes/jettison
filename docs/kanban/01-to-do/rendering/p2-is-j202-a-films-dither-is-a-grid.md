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
        - p2-is-j203-blotches-crawl-on-shiny-metal
---

Dots fixed to the screen on plain surfaces.

<!--more-->

## What was wrong

Since [J175](../../03-done/rendering/p4-ft-j175-the-last-rounding-dithered.md) a recording's change of colour goes by 10 bits and was brought down to 8 by swscale's ordered dither: a grid of 8 by 8 fixed to the screen, which x264 keeps in some blocks and smooths off in others. It was a small part of the noise the user saw in the corridor's film (2026-12-29), and all of it that was on the painted walls; the rest is on metal, by glossy reflections ([J203](../../03-done/rendering/p2-is-j203-blotches-crawl-on-shiny-metal.md)).

## What is built

`scripts/record-video.py` scatters what it rounds off (`zscale=dither=error_diffusion`). On two pieces of the corridor's walls, 512 x 512 of 16 pictures at one sample, encoded as a film is, against the 10 bits each came from (2026-12-29):

| | The grid, in levels of 255 | Blocks of 8 by 8 off by | kB |
| --- | --- | --- | --- |
| Before J175 | 0.005, 0.009 | 0.102, 0.114 | 14, 15 |
| Ordered, J175 | 0.115, 0.083 | 0.082, 0.075 | 23, 25 |
| **Scattered: now** | 0.004, 0.006 | 0.077, 0.077 | 20, 22 |

It takes 52 ms a picture at 3840 x 2160 for 27, beside x264's 165. A flat grey, of no grain at all, still gets a pattern two pixels wide, which x264 takes off. A test holds the grid under 0.05 on a wall's grain, where the ordered dither has 0.28, and J175's test that a slow gradient has no steps passes.

## What remains

- **J175's dusk sky** measured again, at full size: only the test's gradient has been.

**Done when** the user finds a film's plain walls clean and that sky is as smooth as it was.
