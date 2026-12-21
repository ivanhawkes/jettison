---
title: 'Video on a screen'
description: 'AV1 and Opus from WebM, decoded on the CPU'
date: '2026-12-13'
author: Ivan Hawkes
params:
    completionDate: null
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
  no video decoding, and so does a player whose driver has none. [J124](p5-ft-j124-video-decoded-on-the-gpu.md) adds the
  GPU.

| Part | Library | Licence, read in its own file 2026-12-13 |
| --- | --- | --- |
| AV1 | dav1d, 1.5.5 the latest | BSD 2-clause |
| Opus | libopus, directly ([decisions](../../../decisions.md#audio)) | BSD 3-clause |
| WebM | nestegg (C, reads only), chosen over libwebm 2026-12-21 ([decisions](../../../decisions.md#rendering)) | ISC |

**Measured 2026-12-13** with FFmpeg 9.0.2's dav1d on the 3900X, a synthetic 1080p clip at 10 Mbit/s, with other builds
running, so rough: 182 frames a second on one thread and 273 on four. One film at 30 a second is about a sixth of a core.

## Plan

- **Must complete first:** [J122](../../03-done/rendering/p3-ft-j122-a-screen-in-the-world.md), whose pixel source this fills.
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

## Waiting on the user

Started 2026-12-21 and stopped at its tools: three the build needs are not in `devenv.nix`.

- **`meson` and `nasm`:** dav1d builds only with Meson, and its x86 assembly, which the measured speed above is
  with, needs NASM.
- **`ffmpeg-headless`:** the content build's conversion and the test clips. nixpkgs' headless build has libaom,
  SVT-AV1 and libopus; the `ffmpeg` on the PATH today is the system's, not the shell's.

Once they are in the shell the work resumes at the Plan, the two libraries above chosen.
