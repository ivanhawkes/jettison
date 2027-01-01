---
title: 'Recordings kept as masters'
description: 'Each as small as its own pictures allow'
date: '2027-01-01'
author: Ivan Hawkes
params:
    completionDate: '2027-01-02'
    due: null
    dependencies: null
    references:
        - p3-ft-j159-a-run-written-out-as-video
---

A recording is made once, from perfect pictures, at the smallest size that keeps it a master: to be cut into films, used again in others, and kept. The user's (2027-01-01): "We want good, mastering quality, originals that we can cut together into films, reuse segments later, and store for archival purposes", with an eye always on the disk.

<!--more-->

## What was asked for

`scripts/record-video.py` wrote H.264 at one quality for all, and `film/shrink` in the devlog's repository then made it HEVC: compressed twice. In its place, as [it records](../../../recording.md):

1. **A lossless copy for the time being,** compressed by the graphics card, from the engine's own pictures, in as many bits as they come in. That it takes disk for a while is accepted (the user's). What is free is looked at first, and the recorder says what it will need.
2. **Each film's own quality,** found by trying: the smallest first, then better, each compared with the lossless copy over all and at its worst picture. What does not pass at the last goes on lower, and is never written under the floor. What `film/shrink` does already is used again, in one place for both.
3. **10-bit HEVC by the graphics card,** and no other kind: programs that cannot play it are not worried about, and YouTube makes its own (the user's).
4. **The lossless copy goes** once the film is read back and compared. One that is stopped goes on from its stretches, as now.

5. **Cutting without compressing again** (the user's): `film/cut`, in the devlog's repository, copies a scene that shows its clip as it is, from one whole picture to another, and draws again only the few pictures between those and the cut, at either end: less than half a second each. So every cut is where it was wanted. A scene whose
   pictures change (a zoom, another speed, words or captions on it, a wipe, another size or rate) is drawn whole, by the same settings.
   Tried on 2027-01-01 by ffmpeg's `concat`: three pieces of two films, each cut inside a group at both ends, 290 pictures with none lost and even times. The 180 copied were the same to the bit; the 110 drawn, at quality 16, were 51 to 55 dB from the film. A piece merely copied to inside a group lost three pictures at its end, so the
   end is drawn too.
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

## Settled by measuring

**A quarter of the colour (4:2:0),** on 2027-01-02. XPSNR in dB against whole colour from the lossless copy, by the card's 10-bit HEVC at 2560 x 1440, 300 to 360 pictures each. The card's encoder and decoder and ffmpeg take both.

| | Quality | MB, 4:2:0 and 4:4:4 | Blue (U) | Red (V) |
| --- | --- | --- | --- | --- |
| A forest | 19 | 26.7, 28.8 | 43.7, 45.7 | 47.4, 47.4 |
| A room with fog | 25 | 1.08, 1.16 | 49.3, 50.1 | 49.9, 47.9 |
| A lake | 25 | 7.6, 7.9 | 45.9, 46.1 | 47.5, 47.1 |
| A terminal's letters | 22 | 6.2, 6.3 | 50.6, 57.5 | 46.2, 59.8 |
| Thin red lines | 19 | 17.5, 19.1 | 56.7, 59.3 | 44.5, 57.0 |
| Typed notes | 22 | 0.63, 0.64 | 61.0, 69.4 | 61.0, 49.4 |

The gain is in small coloured letters and lines, and there the two were not to be told apart enlarged three times. The engine's own pictures gain little. So nothing speaks clearly against 4:2:0. Whole colour came out lower in brightness, by up to 2 dB
in the recordings and far more in the notes (49 for 70), which was not looked into.

**A whole picture every half second,** not every two as before, so that little is drawn again at a cut. Measured at quality 22, ten seconds at 1440p: forest from the air 11.9 MB with one every two seconds, 16.0 every half, 43.7 every tenth; water 48.7, 50.9 and 62.4. So a half.

## Built

**The recorder** (2027-01-02): 1 to 4 above, in `scripts/record-video.py` and `scripts/masters.py`, as [it records](../../../recording.md#each-films-own-quality). Five seconds each at 2560 x 1440:

| | The lossless copy | The film | Quality | Over all, worst |
| --- | --- | --- | --- | --- |
| A forest from 30 m up (`sequence wood-edge`) | 437 MB | 26.8 MB | 19 | 47.9, 43.2 |
| A room with fog (`scene/fog.yaml`) | 42 MB | 0.8 MB | 28 | 46.6, 45.7 |
| A lake (`scene/lake.yaml`) | 494 MB | 7.6 MB | 25 | 45.0, 44.1 |

Six seconds of the forest in three stretches, stopped by a signal after the first and begun again, are the same film to the byte as made at one go.

**The films** (2027-01-02): 5 and 6, in the devlog's repository, with what it shares with the recorder taken from `scripts/masters.py`.

- **`film/cut`** takes a size, a rate and a quality, and draws words, graphics and the terminal at the full size; at 1920 x 1080 every scene of the two films is as it was. Each scene of a final has a quality of its own, as a recording has. One with film grain put on it is at 25 whatever comes of it:
  at 3840 x 2160 eighteen seconds of it were 141 MB at 25 and still at 37.6 dB, as each grain counts against it.
- **`the-coat`,** 146 s, from the H.264 clips there are at 2560 x 1440 and 1080: 351 MB at 3840 x 2160, made in 14 minutes, with every scene but the grain's at 28; 193 MB at 2560 x 1440, in 8, at 25 and 28. Side by side at twelve moments the two are laid out alike; letters and lines are finer in the larger, and the grain is whole there and partly smoothed off in the smaller.
- **A film cut from plain clips,** two of the recordings above at their own size in three scenes that begin and end inside a group: 408 pictures with none lost and even times, 360 of them the clips' own to the bit, and the 48 by the cuts drawn again.

## What was not tried

Players other than ffmpeg, on the joined films; and the loss after YouTube itself.

**Done when,** and so it is: a recording of a forest and one of a fog come out at qualities of their own, over the floor, from one compression; a run that is stopped and begun again gives the same film; `the-coat` is made at 4K with its words drawn at that size, and looked at beside itself at 1440p; a film cut from plain clips at their own size has their pictures to the bit; and the lossless copy is gone after it.

**Feature doc:** [recording](../../../recording.md).
