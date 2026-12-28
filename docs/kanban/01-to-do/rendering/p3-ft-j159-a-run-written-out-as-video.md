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

## What was built

On 2026-12-27, in [recording a run as video](../../../recording.md):

- **`--record <from> <to>`**, with `--record-pictures` and `--record-sound`: a stretch of a fixed-step run, each picture raw to a file or a
  pipe and the mix to a WAV file. A picture is drawn again at the same time until it has all its view wants. What cannot be written
  ends the run in failure.
- **`--record-samples` and `--record-shutter`**: each picture the mean of many frames' light, before the tonemap, on the
  graphics card.
- **`--best`**: every costly setting on, with the finest levels of detail.
- **`scripts/record-video.py`**: ffmpeg on the two, by YouTube's settings; stretches on every card named, ended at the camera's cuts where
  near, kept until the video is whole and gone on with after a stop; the sound mixed once; the cost said first.
- **A screen of 3840 pixels a side**, and a film of that size on it.

## What was decided

Best guesses, open to change, are in [decisions](../../../decisions.md#the-app-shell-and-tools). From eight samples a picture, temporal
anti-aliasing and the histories of soft shadows and reflections are left out, by [measurement](../../../recording.md#many-drawn-for-each-written).

## What was seen

- A truss turning once a second over a deck, at sixteen samples: an even blur, and a shadow with no grain, a quarter as far from 1,024 samples as one
  frame is. In a wide soft edge likewise.
- The same run twice gave the same bytes on lavapipe and on the RTX 5070 Ti, at one sample and at eight; and the RTX 5060 Ti gave the 5070 Ti's.
- A picture on either side of a join is within 2 levels of 255 of a run in one piece at sixteen samples, 4 at one.
- Ten minutes of the ground sample at 320 x 180 and 60 a second, in five stretches, came out with its 36,000 pictures and
  28,800,000 frames of sound, 600.000 s of each.
- 3840 x 2160 with `--best` and sixteen samples holds 2.4 GiB on the RTX 5070 Ti, over the station kit, the polished interior and the
  ground sample.
- **Two cards against one** (2026-12-28, the machine quiet, one run of each): twelve seconds of the ground sample at 3840 x 2160 with `--best` and eight samples, in stretches of three seconds. Both took 72 s, the RTX 5070 Ti alone 112 and
  the RTX 5060 Ti alone 115, and the three files are the same to the byte. That the two cards are level alone is the recorder's doing ([J197](../../02-in-progress/rendering/p3-ft-j197-a-recording-that-keeps-its-card-busy.md)).
- A film of 3840 x 2160 on a screen that fills a frame of that size shows each of its columns, a pixel wide.

## What remains

On a machine with nothing else running, in a release build:

- Ten minutes at 3840 x 2160 and 60 a second, seen and heard through to the end. Made on 2026-12-28 on the RTX 5060 Ti alone, of the 8 km ground, one frame a picture: 36,000 pictures and 600.000 s of
  sound, 2.2 GB, in 47 minutes beside other work, and it decodes to its end with no error. Nobody has watched it through yet.

**Done when** a spinning truss written at 16 a frame has an even blur and a soft shadow with no grain in it; ten
minutes at 3840 x 2160 and 60 frames a second comes out with every frame there and its sound within a frame of the
picture at the end; the same run twice on one card gives the same frames to the byte; two cards take less time than
the faster one alone, with no join to be seen; and a film of 3840 x 2160 plays on a screen in it.
