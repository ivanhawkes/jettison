---
title: 'No steps in a video''s sky'
description: 'The dither is lost in the encoder'
date: '2026-12-28'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies: null
    references:
        - p3-ft-j159-a-run-written-out-as-video
---

A smooth sky shows no steps on the screen since, and still does in a recorded video.

<!--more-->

Seen in the ten minutes at 3840 x 2160 of [J159](p3-ft-j159-a-run-written-out-as-video.md) (2026-12-28): bands one level of 255 apart in a slow gradient, since the finished
frame was rounded to 8 bits a channel as it was. The output pass [dithers](../../../rendering.md#the-frame) it since, by under half a level either way.

## What remains

- **The video.** At x264's `-crf` 16 the encoder smooths the dither away and the bands are back: tried on a second of the sample at 1280 x 720. What there is to try in
  `scripts/record-video.py`: 10 bits a channel, if YouTube takes them, for which the pictures must be written with more than 8; or `-tune grain` or a lower
  `aq-mode`, at a larger file.

**Done when** a slow gradient has no step that can be seen on a monitor in a recorded video.
