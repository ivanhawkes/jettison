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

5. **Cutting without compressing again** (the user's): `film/cut`, in the devlog's repository, copies a scene that shows its clip as it is, from one whole picture to another, and draws again only the few pictures between those and the cut, at either end: less than half a second each. So every cut is where it was wanted. A scene whose
   pictures change (a zoom, another speed, words or captions on it, a wipe, another size or rate) is drawn whole, by the same settings.
   Tried on 2027-01-01 by ffmpeg's `concat`: three pieces of two films, each cut inside a group at both ends, 290 pictures with none lost and even times. The 180 copied were the same to the bit; the 110 drawn, at quality 16, were 51 to 55 dB from the film. A piece merely copied to inside a group lost three pictures at its end, so the
   end is drawn too. Players other than ffmpeg are still to be tried.
6. **Made again from what is written** (the user's): a film's `film.yaml` and `script.md`, in git, are its edit list; no EDL files are written (the user's, 2027-01-01). `film/cut` learns the size and the kind of file to write, which are fixed in it now, at 1920x1080 and H.264, and in the two films' own graphics.
   **The engine's footage is at 2560x1440 and a finished film at 3840x2160** (the user's, 2027-01-01): clips are enlarged, and words, captions, graphics and the terminal are drawn at the full size; drafts stay at 1920x1080. **The rate is an option too, and 60 pictures a second for all,** clips and finished films alike: it is what players take for the least that a game should run at (the user's). Drafts stay at 30, to be quick. **Gameplay films and the shots that show the engine off,** which the user will ask for by name, are recorded and finished at 3840x2160
   (the user's). So a devlog copies no clip, and what 5 saves is for gameplay films and for joining clips to keep. And each recording carries in itself the command and the commit it was made by, so that a clip, too, can be made again, larger or
   otherwise.

`--quality` by hand stays, and the lossless copy can be kept by asking.

## The floor of a master

**45 dB over all and 43 at the worst picture** (XPSNR of the brightness), for all new recordings; the films there are stay at `film/shrink`'s 42 and 40, and their originals are kept (the user's, 2027-01-01). Measured on ten seconds or less of each of eight films, from their H.264 originals, by the card's HEVC. What is lost is after a film's own compression and one like YouTube's
(x264 at 9 to 40 Mbit a second by size, a guess at it), against the same from the lossless copy, by the nearest quality tried:

| Floor | MB a minute, the mean | The least and the most | Lost, dB | 3 TB holds |
| --- | --- | --- | --- | --- |
| 42 | 121 | 20 (small text), 292 (water at noon) | about 1.5 | 413 hours |
| **45** | 311 | 35, 638 | about 0.7 | 161 hours |
| 48 | 674 | 99, 1254 | about 0.4 | 74 hours |

The films of H.264 that there are would often grow at 45, and gain nothing. Of the qualities, 45 took 16 for water, 19 for forest and a tunnel, 22 for mist, rooms and a dark hall, and 25 for small text: none alone would do.

## To settle first, by measuring

- **Whole colour (4:4:4) or a quarter of it (4:2:0),** which blurs small coloured text and red edges. Whether the cutting tool and the card's decoder take it, and what it adds.
- **A whole picture every half second,** not every two as now, so that little is drawn again at a cut. Measured at quality 22, ten seconds at 1440p: forest from the air 11.9 MB with one every two seconds, 16.0 every half, 43.7 every tenth; water 48.7, 50.9 and 62.4. So a half.

**Done when** a recording of a forest and one of a fog come out at qualities of their own, over the floor, from one compression; a run that is stopped and begun again gives the same film; `the-coat` is made at 4K with its words drawn at that size, and looked at beside itself at 1440p; a film cut from plain clips at their own size has their pictures to the bit; and the lossless copy is gone after it.

**Feature doc:** [recording](../../../recording.md).
