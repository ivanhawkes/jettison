---
title: 'A recording that keeps its card busy'
description: 'The card draws on while a picture is written'
date: '2026-12-28'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies: null
    references:
        - p3-ft-j159-a-run-written-out-as-video
---

A graphics card goes on drawing the next picture of a video while the last is read back and handed to the encoder.

<!--more-->

## What remains

[Recording](../../../recording.md) twelve seconds at 3840 x 2160, `--best` and eight samples a picture, took the RTX 5070 Ti 112 s and the RTX 5060 Ti 115 (2026-12-28, the machine quiet), though the first is much the faster card. It
was at work 46 to 59 % of the time and the second 63 to 79.

- **It is not the encoder.** x264's `medium` with the change of colour before it takes 45 ms a picture by itself, where a whole recording takes some 110, and `ultrafast` in its place saved 1 s of 39.
- **Where the time goes is to be measured first,** by the recorder's own events: waiting for the card at each picture's end, the copy back of 33 MB, and the write down the pipe, which the run waits for, are what is suspected.
- **Then what it shows:** most likely two or three pictures in flight, and the writing on a thread of its own, the pictures in their order.
- **The change of colour** on eight threads takes 35 ms with the encoder and not 45, to the same bytes (`threads=8` in `scale`): worth having once the encoder is what is waited for.

**Done when** the RTX 5070 Ti is at work nine tenths of the time of such a recording, or what stops it is written here, and the video is the same to the byte.
