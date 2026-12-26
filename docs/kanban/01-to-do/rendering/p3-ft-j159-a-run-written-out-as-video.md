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
- **Better than real time can be** (the user's, 2026-12-27: nothing here need be real time). One switch turns every
  costly setting to its best. Then each frame written may be the mean of many drawn, 16 say, at times spread over the
  part of the frame a camera's shutter is open. That gives true motion blur and smooth edges, and takes the noise out
  of soft shadows and reflections, by the renderer there is. What works by the frames before, as temporal
  anti-aliasing and the reflections' clean-up do, is checked for a softness that the mean makes needless, and is
  turned off where it shows. The levels of detail go to their finest.
- **The cost is said first**: ten minutes at 60 a second is 36,000 frames, or 576,000 drawn at 16 each, near five
  hours if each takes 30 ms. So a preview is one drawn for each written.
- **Every graphics card in the machine** (the user's, 2026-12-27). The script cuts the video into short stretches, at
  the shots' cuts where it can, and runs one engine a card (`--gpu`), each taking the next stretch as it finishes one,
  so a faster card does more. The stretches are joined at the end. No frame is shared between cards. A stretch starts
  a little early, unwritten, so that what is built up over frames has settled. The sound is mixed once, for the whole
  run. A run that was stopped goes on with the stretches it lacks.
- **4K, checked**: that 3840 x 2160 draws with every costly setting on the 16 GB cards, whatever the monitor.
- **A larger screen in the world.** [A screen](../../../rendering.md#a-screen-in-the-world) and the film on it are
  2048 pixels wide at most, too soft where one fills a 4K frame. 3840 is wanted: some 44 MB with its levels, so it is
  asked for and never the default.

**Done when** a spinning truss written at 16 a frame has an even blur and a soft shadow with no grain in it; ten
minutes at 3840 x 2160 and 60 frames a second comes out with every frame there and its sound within a frame of the
picture at the end; the same run twice on one card gives the same frames to the byte; two cards take less time than
the faster one alone, with no join to be seen; and a film of 3840 x 2160 plays on a screen in it.
