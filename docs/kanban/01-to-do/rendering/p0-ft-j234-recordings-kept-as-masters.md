---
title: 'Recordings kept as masters'
description: 'Each as small as its own pictures allow'
date: '2027-01-01'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies: null
    references:
        - p3-ft-j159-a-run-written-out-as-video
---

A recording is made once, from perfect pictures, at the smallest size that keeps it a master: to be cut into films, used again in others, and kept. The user's (2027-01-01): "We want good, mastering quality, originals that we can cut together into films, reuse segments later, and store for archival purposes", with an eye always on the disk.

<!--more-->

## What remains

`scripts/record-video.py` writes H.264 at one quality for all, and `film/shrink` in the devlog's repository then makes it HEVC: compressed twice. In its place, as [it records](../../../recording.md):

1. **A lossless copy for the time being,** compressed by the graphics card, from the engine's own pictures, in as many bits as they come in. That it takes disk for a while is accepted (the user's). What is free is looked at first, and the recorder says what it will need.
2. **Each film's own quality,** found by trying: the smallest first, then better, each compared with the lossless copy over all and at its worst picture. What does not pass at the last goes on lower, and is never written under the floor. What `film/shrink` does already is used again, in one place for both.
3. **10-bit HEVC by the graphics card,** and no other kind: programs that cannot play it are not worried about, and YouTube makes its own (the user's).
4. **The lossless copy goes** once the film is read back and compared. One that is stopped goes on from its stretches, as now.

5. **Cutting without compressing again** (the user's): `film/cut`, in the devlog's repository, copies a scene that shows its clip as it is, its start moved to the nearest whole picture. It draws, and compresses by the same settings, any that changes the picture: a zoom, another speed, words or captions on it, a wipe, another size or rate. A
   cut that must be exact draws only the pictures up to the next whole one. Tried on 2027-01-01 by ffmpeg's `concat`: three pieces of two films, each from one whole picture to another, 330 pictures, all the same to the bit as in the films that they came from. A piece that ends elsewhere, and a copied one beside a drawn one, are still to be tried.

`--quality` by hand stays, and the lossless copy can be kept by asking.

## To settle first, by measuring

- **The floor of a master.** `film/shrink` has 42 dB over all and 40 at the worst picture (XPSNR of the brightness), chosen so that a film *looks* the same as it is played. A master is cut, perhaps graded, and compressed again by a film's own making and then by YouTube, so it wants something over. Take a forest, water, a fog, a dark hall and
  a screen of small text; make each at floors of 42, 45 and 48; then cut and compress them again as a film is; and compare that with the lossless one, beside the sizes. The user picks from pictures.
- **Whole colour (4:4:4) or a quarter of it (4:2:0),** which blurs small coloured text and red edges. Whether the cutting tool and the card's decoder take it, and what it adds.
- **A whole picture every half second,** not every two as now, so that a clip can be cut there and copied as it is. Measured at quality 22, ten seconds at 1440p: forest from the air 11.9 MB with one every two seconds, 16.0 every half, 43.7 every tenth; water 48.7, 50.9 and 62.4. So a half, which is never more than a quarter of a second from the
  cut that was wanted.

**Done when** a recording of a forest and one of a fog come out at qualities of their own, over the floor the user picked, from one compression; a run that is stopped and begun again gives the same film; a film cut from plain clips has their pictures to the bit; and the lossless copy is gone after it.

**Feature doc:** [recording](../../../recording.md).
