---
title: 'A run written out as video'
description: 'Any size, any length, picture and sound in step'
date: '2026-12-27'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies: null
    references:
        - p5-ft-j124-video-decoded-on-the-gpu
---

A run writes every frame it draws and the sound with it, at any size, for a trailer, a developer's video or a bug
report.

<!--more-->

The user's (2026-12-27), for Manifest's developer videos (its L134), which go to YouTube at 4K.

## What exists

[Drawing with no display](../../../app-shell.md#the-command-line) at the size asked for, a fixed step a frame that
waits for loads and for [films](../../../video.md#the-clock), sound mixed by the frame with no device, and one
screenshot a run or a console line.

## What remains

- **A flag that records** from one time to another. The frames go out raw, down a pipe, as they are drawn, and the mix
  goes to a WAV file. A frame drawn while something loads is not written, as the clocks stand still for it.
- **The encoder is outside**: a script runs `ffmpeg` on the two and joins them. The engine neither holds nor links it,
  as with films.
- **It may be slow, never wrong.** The run waits for the encoder; no frame is dropped or written twice, and memory
  does not grow with the length.
- **4K, checked**: that 3840 x 2160 draws with every costly setting on the 16 GB cards, whatever the monitor.
- **A larger screen in the world.** [A screen](../../../rendering.md#a-screen-in-the-world) and the film on it are
  2048 pixels wide at most, too soft where one fills a 4K frame. 3840 is wanted: some 44 MB with its levels, so it is
  asked for and never the default.

**Done when** ten minutes at 3840 x 2160 and 60 frames a second comes out with every frame there and its sound within
a frame of the picture at the end; the same run twice gives the same frames to the byte; and a film of 3840 x 2160
plays on a screen in it.
