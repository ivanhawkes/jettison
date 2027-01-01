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

**J175's dusk sky,** 2000 x 1200 of three pictures at 3840 x 2160, `--best`, eight samples, encoded as a film is (2026-12-30). Off is as [J175](../../03-done/rendering/p4-ft-j175-the-last-rounding-dithered.md) has it, in levels of 255 once blurred as an eye does, by a player that rounds to 8 bits and by one that
dithers, but from the 10 bits the colour is changed by way of; the grid is as above. The size is of one second.

| | Off | Worst | The grid | MB |
| --- | --- | --- | --- | --- |
| Before J175 | 0.389, 0.352 | 1.91, 1.55 | 0.020 | 1.7 |
| Ordered, J175 | 0.186, 0.078 | 0.80, 0.77 | 0.279 | 3.2 |
| **Scattered: now** | 0.197, 0.106 | 1.17, 1.07 | 0.037 | 3.2 |
| The same, `-aq-strength` 1.5 | 0.177, 0.070 | 0.85, 0.68 | 0.036 | 4.4 |
| `--bits 10` | 0.131, 0.067 | 0.79, 0.43 | 0.005 | 1.3 |

It is not quite as smooth as with the grid, and far nearer that than what J175 mended: with the contrast blown up 14 times it has no steps, but a few blocks show faintly. Before the encoder the two are alike (0.166 and 0.171, 0.035 both): x264 smooths off more of what is scattered. More of its rate to what is
flat, 1.5 for 1.3, makes the sky smoother than it ever was at 8 bits, and every film larger: a second of `moves` is 5.0 MB for 3.5. So it is left as it is, unless the user sees the blocks.

**Since 2027-01-02** ([J234](../../03-done/rendering/p0-ft-j234-recordings-kept-as-masters.md)) a recording is 10-bit HEVC, with no way down to 8 and so no dither but the engine's own: what the last row was for H.264. The change that made the grid is gone, and its test with it.

## What remains

- **The user's eye,** on a film's plain walls and on that sky, in a new recording.

**Done when** the user finds a film's plain walls clean and that sky is as smooth as it was.
