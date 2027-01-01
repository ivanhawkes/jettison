---
title: 'No steps in a video''s sky'
description: 'The change of colour is dithered too'
date: '2026-12-28'
author: Ivan Hawkes
params:
    completionDate: '2026-12-29'
    due: null
    dependencies: null
    references:
        - p3-ft-j159-a-run-written-out-as-video
---

A smooth sky shows no steps on the screen, nor in a recorded video.

<!--more-->

Seen in the ten minutes at 3840 x 2160 of [J159](../../01-to-do/rendering/p3-ft-j159-a-run-written-out-as-video.md) (2026-12-28): bands one level of 255 apart in a slow gradient, since the finished
frame was rounded to 8 bits a channel as it was. The output pass [dithers](../../../rendering.md#the-frame) it since, by under half a level either way.

## What it was

The encoder was only the lesser part. The engine's pictures were smooth; ffmpeg's change of colour to 4:2:0, from 8 bits to 8, rounded them again with no dither, which put steps back at any quality.
`record-video.py` now [goes by 10 bits](../../../recording.md#each-films-own-quality), from which ffmpeg dithers down to 8, and gives what is flat more of x264's rate. The engine is as it was, so its raw pictures are the same bytes;
the videos are not, and cannot be.

## Measured

The ground sample with a dusk sky, 3840 x 2160, `--best`, eight samples, x264 `medium` at `-crf` 16 but where said, 2026-12-29. **Off** is what is left between the decoded picture and the light drawn, both blurred as an eye does
(sigma 6 pixels), the root of the mean square in levels of 255, over 2000 x 1200 pixels of sky in three pictures. The first is as shown by a player that rounds to 8 bits, the second by one that dithers. **Runs** is how many pixels
on end down a column have one level of green, as a pixel sees it, by the first player. The size is of 2 s of the dusk, 1 s of the darker one, and 2 s of `moves`.

| | Dusk: off | Runs | MB | A sky a third as bright: off | Runs | MB | `moves`, MB |
| --- | --- | --- | --- | --- | --- | --- | --- |
| The engine's pictures, 8 bits | 0.044 | 7 | | 0.023 | 16 | | |
| Before | 0.383, 0.348 | 15 | 3.5 | 0.458, 0.456 | 42 | 0.8 | 10.0 |
| Before, `-tune grain` | 0.401, 0.369 | 41 | 4.0 | | | | |
| Before, `-crf` 10 | 0.379, 0.345 | 10 | 11.5 | | | | |
| By way of 10 bits | 0.196, 0.105 | 12 | 4.4 | 0.228, 0.155 | 7 | 1.2 | 10.4 |
| The same, `-tune grain` | | | | 0.308, 0.243 | 17 | 1.0 | 15.1 |
| The same, `-crf` 14 | 0.185, 0.085 | 9 | 6.6 | 0.192, 0.108 | 4 | 1.8 | 13.9 |
| **The same, `-aq-strength` 1.3: now** | 0.182, 0.081 | 8 | 6.6 | 0.184, 0.100 | 4 | 2.0 | 11.5 |
| **High 10 from the same pictures: `--bits 10`** | 0.105, 0.085 | 18 | 2.8 | 0.154, 0.089 | 81 | 0.6 | 8.9 |
| From pictures of 10 bits, 8 bits | 0.204, 0.106 | 18 | 3.7 | | | | |
| From pictures of 10 bits, High 10 | 0.160, 0.077 | 65 | 2.2 | | | | |
| The same, x265 Main 10, `fast` | 0.186, 0.117 | 62 | 1.1 | | | | |

- **To look at:** with the contrast blown up 14 times the sky before is a map of contours, and now has none. The sky hardly moves in it.
- **Pictures of 10 bits from the engine were built and taken out again.** Blended in floats and rounded once, on the graphics card, they made neither video smoother to speak of.
- **After a second encoding,** VP9 at `-crf` 32 as a stand-in for YouTube's, steps are back in all, of blocks more than of levels: 0.42 from the video before, 0.34 from one by way of 10 bits (before `-aq-strength`), 0.30 from `--bits 10`. What YouTube
  itself makes of them was not tried.
- **Time:** `moves`, 0 to 12 s in one stretch with a lead of 1 s, on the RTX 5060 Ti, other lanes building, by turns: 68.4 and 68.5 s before, 68.6 and 70.4 now, 70.8 at 10 bits. The card was at work 91, 91, 91, 88 and 88 % of it, and held 4,122 MiB at
  most in each. The video is 66.5 MB for 57.7, and 50.8 at 10 bits. Two runs give the same bytes, before and now.

**Done when** a slow gradient has no step that can be seen on a monitor in a recorded video. Met by the blown-up pictures above; the user has yet to look at the films.
