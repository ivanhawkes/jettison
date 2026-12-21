---
title: 'Video on a screen'
description: 'AV1 and Opus from WebM, decoded on the CPU'
date: '2026-12-13'
author: Ivan Hawkes
params:
    completionDate: '2026-12-21'
    due: null
    dependencies: null
    references:
        - p3-ft-j122-a-screen-in-the-world
        - p5-ft-j124-video-decoded-on-the-gpu
---

A film plays on a screen in the world, with its sound coming from the screen: a briefing in a cabin, an advertisement
on a station.

<!--more-->

Approved by the user on 2026-12-13, who asked for MP4s and MKVs on screens. Video was out of [scope](../../../scope.md)
until then.

**Done when** a scene plays a 1080p film at 30 frames a second on a screen, looped, paused, stopped and started from a
place by the game, its sound placed in the world and within 40 ms of its picture after ten minutes; the same frame is shown
by the same fixed time in every capture; and a broken, cut-off or hostile file is refused or stops with a reason, and never
crashes.

## What was settled

- **The format is AV1 and Opus in WebM** (a Matroska file). The Alliance for Open Media licenses AV1's patents royalty-free;
  H.264 and HEVC, which most MP4s hold, are in patent pools.
- **An author's MP4 or MKV is converted** to it by the content build, with the `ffmpeg` tool. The game neither holds nor
  links FFmpeg: it is LGPL 2.1 or later, and far larger than what is needed.
- **The CPU decodes first,** with [dav1d](https://code.videolan.org/videolan/dav1d). Tests need it, since lavapipe offers
  no video decoding, and so does a player whose driver has none. [J124](../../01-to-do/rendering/p5-ft-j124-video-decoded-on-the-gpu.md) adds the
  GPU.

| Part | Library | Licence, read in its own file 2026-12-13 |
| --- | --- | --- |
| AV1 | dav1d, 1.5.5 the latest | BSD 2-clause |
| Opus | libopus, directly ([decisions](../../../decisions.md#audio)) | BSD 3-clause |
| WebM | nestegg (C, reads only), chosen over libwebm 2026-12-21 ([decisions](../../../decisions.md#rendering)) | ISC |

**Measured 2026-12-13** with FFmpeg 9.0.2's dav1d on the 3900X, a synthetic 1080p clip at 10 Mbit/s, with other builds
running, so rough: 182 frames a second on one thread and 273 on four. One film at 30 a second is about a sixth of a core.

## Plan

- **Must complete first:** [J122](p3-ft-j122-a-screen-in-the-world.md), whose pixel source this fills.
- Decoding runs on worker threads a few frames ahead, and drops pictures, not sound, when it falls behind. A screen no one
  can see decodes no picture, and catches up from a key frame.
- The picture is uploaded as its three planes and turned to RGB by a pass of ours into the screen's image. Vulkan's own
  YCbCr samplers are not used: they must be fixed in a descriptor set's layout, which the texture table's is not.
- The sound's clock leads. With no sound, or in a capture, the presentation's clock does.
- Sound goes through the audio module as a streamed, placed sound, its packets decoded by libopus and fed to
  miniaudio as PCM ([decisions](../../../decisions.md#audio)).
- Video is presentation: nothing of it is saved, hashed or read by the simulation.
- Files are untrusted, since a mod may hold one: sizes, rates, durations and track counts are bounded before anything is
  allocated, and the three libraries are kept to current releases.
- Colour: BT.709 and BT.601, full and limited range, 8 bits. HDR and 10 bits are out until asked for.
- Films are large: say in the documents how they are kept out of git, as the other cooked assets are.

- Manifest's first use is a feed on any of the three screens of the starter's dash, in place of the document on it
  ([L106](../../../../../manifest/docs/kanban/01-to-do/graphical-client/p9-ft-l106-instruments-in-the-cabin.md)). They are
  4:3 (the user's call, 2026-12-21, so old video formats fit them): a 4:3 film fills one, and a 16:9 film is fitted
  with bars or cropped.

**Not in it:** video over the network, subtitles, a film over the whole screen, and cameras in the world shown on a screen.

## Built

How it works and is used is in [video](../../../video.md).

- The `video` module: `Video::Film`, a film read through the VFS a 256 KiB window at a time by nestegg, decoded on a
  thread of its own by dav1d and libopus a little ahead of its clock, its file checked against `FilmLimits` before
  anything is allocated; and `Video::Films`, the films on the scene's screens, which the shell holds
  (`App::Shell::Films`, null in a shell with none, so Manifest's test shell needs no change).
- dav1d 1.5.5 (Meson and NASM through `ExternalProject`), libopus 1.6.1 and nestegg at a pinned commit, fetched by
  CMake; `dependency_probe` opens each.
- `Render::Picture` on a `ScreenSource`, under its overlay: three planes uploaded and turned to colour by
  `screen_picture.frag`, BT.709 and BT.601, full and limited range, fitted with bars; a screen may now have no overlay.
  `IRenderer::SeenScreens` says which screens the last frame saw.
- `Audio::AudioSystem::PlayStream` and `Audio::StreamFeed`: a placed sound fed as it plays.
- The console's `film`, the test films (`scripts/make-test-films.sh`, two of under 14 KB), `.webm` stored uncompressed
  in packs and routed to Git LFS.

## Decided

- **nestegg over libwebm, libopus over miniaudio's Opus,** recorded in [decisions](../../../decisions.md).
- **A thread a film, not the engine's workers,** which serve a loop the caller waits on
  ([decisions](../../../decisions.md#rendering)).
- **The sound's clock moves as the mixer reads,** gaps in the sound played as silence, so the clock never stalls; a
  fixed-step run's films keep the presentation's clock and wait for each picture due.
- **A picture is shown half a millisecond early,** WebM's times being rounded to the millisecond.
- **A film failing is not an exception after it opens:** it stops, holds its last picture, and `Films` logs why once.

## Met

- **1080p at 30 a second:** a 1080p SVT-AV1 clip at 13 Mbit/s decodes at 303 pictures a second when waited for, and played
  in real time for 10 s showed 301 pictures and dropped none (the 3900X, a debug build, dav1d's release build). The
  `screens` bench played it on a 1920 x 1080 screen, offscreen on the RTX 5070 Ti, its bars in their colours.
- **Looped, paused, stopped and started from a place by the game:** the `video` suite plays each, seeks before and past a
  key picture, and stops a film through `Films`, its sound gone with it.
- **Sound placed and within 40 ms of the picture after ten minutes:** the suite mixes ten minutes of a looping film through
  `AudioSystem` with no device, the picture shown always the one due by the sound mixed, at most 41.7 ms behind it, the
  clock within 40 ms of what was mixed.
- **The same frame at the same fixed time:** two runs of the `screens` bench with two films, offscreen on lavapipe at a
  fixed step, wrote the same file to the byte. `scripts/capture.sh` itself was not run: its `clang-headless` preset
  was not built in the lane, and `clang-debug`'s GLFW has only Wayland, which a sandboxed Xvfb cannot give it.
- **Broken, cut-off and hostile files:** the suite refuses a missing file, one not WebM, one cut to its head, one of VP9,
  and one past each limit, each with why; plays one cut part-way to where it stops; stops one of a packet past its limit
  with why; and plays 64 randomly damaged copies, refused or stopped, with no crash.
