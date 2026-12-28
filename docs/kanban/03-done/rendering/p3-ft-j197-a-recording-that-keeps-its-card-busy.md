---
title: 'A recording that keeps its card busy'
description: 'The card draws on while a picture is written'
date: '2026-12-28'
author: Ivan Hawkes
params:
    completionDate: '2026-12-29'
    due: null
    dependencies: null
    references:
        - p3-ft-j159-a-run-written-out-as-video
---

A graphics card goes on drawing the next picture of a video while the last is read back and handed to the encoder.

<!--more-->

## What it came to

[Recording](../../../recording.md) `moves`, 0 to 12 s at 3840 x 2160, `--best`, eight samples, in one stretch with a lead of 1 s, through ffmpeg, 2026-12-29. The bytes are the same in every run of a card:

| | Before | Written on a thread, pages asked for ahead | No waits, and the colour on eight threads |
| --- | --- | --- | --- |
| RTX 5060 Ti, other lanes building, one run | 97.3 s, at work 64 % | 83.8 s, 73 % | 65.4 s, 94 % |
| RTX 5070 Ti, quiet, two runs or three | 73.5 and 73.2 s, 48 % | 59.6 and 59.9 s, 60 % | 43.8 (a first start), 42.1 and 42.1 s, 80, 83 and 84 % |
| The same, 0 to 6 s at sixteen samples | 62.1 and 62.2 s, 55 % | | 40.6 and 40.7 s, 85 % |

The shares are of the whole run, by `nvidia-smi` every 200 ms. **From the first frame drawn to the last the RTX 5070 Ti is at work 97.8 % of the time** at eight samples, 36.2 s, and 99.3 % at sixteen, 34.8 s. The rest is the run's two ends: some 4 s
before anything is drawn, in which the sound is mixed and the engine starts and loads, and 2 s after, in which the encoder ends and the stretch is checked and joined. A longer video has them once a stretch.

In stretches of 3 s, one run each, the RTX 5070 Ti took 90.3 s before and 100.9 with the second. That was a program's first start and not a stretch's: the card was idle for some 28 s before the first picture where the one before was for some 4, its
files and its pipelines not yet cached, and it was then at work for less time in each of the four stretches. On the RTX 5060 Ti the first three stretches took 28.9, 30.5 and 35.6 s before and 24.7, 25.0 and 29.6 after. The pipelines waited for at a run's
start, 0.4 s with the second program on the RTX 5070 Ti and 0.03 before, are not a cost of the change either: it makes the same 142, and on the RTX 5060 Ti it waits 0.03 s for them too in most runs, 0.55 in one. Why three runs of
the RTX 5070 Ti each waited is not known.

## Measured before the change

A Release build on the RTX 5060 Ti (not yet on the RTX 5070 Ti), 3840 x 2160, `--best`, eight samples, through ffmpeg, 2026-12-29, other lanes building beside it, so rough. A picture's time on the engine's main thread,
by the frame's own events (`log frames debug`, `slow_frame 0`):

| | Ground, `moves`, 3 to 6 s | 8 km ground, `along`, 60 to 72 s | The dark hall, 2 to 10 s |
| --- | --- | --- | --- |
| A picture | 135 ms | 173 ms | 168 ms |
| Waiting for the card, at every sample | 89 ms, 66 % | 108 ms, 62 % | 137 ms, 82 % |
| The CPU's frames | 21 ms, 16 % | 41 ms, 23 % | 6 ms, 4 % |
| The pipe | 23 ms, 17 % | 22 ms, 12 % | 23 ms, 14 % |
| The copy back | 1.6 ms, 1 % | 1.4 ms, 1 % | 1.2 ms, 1 % |

While the engine waits the card works; it idles in the other three, 18 to 37 % of the time. The pipe is as large a part of that as the CPU's frames, so the writer's thread matters as much as the wait at each sample.

**Samples found wanting,** as the recorder now logs, with a lead of 5 s:

| | Samples after the lead | Found wanting | Pictures touched | In the lead |
| --- | --- | --- | --- | --- |
| `moves`, 5 to 30 s, in two runs | 12,000 | 14 | 13 of 1,500 | 18 |
| `along`, 50 m/s | 5,760 | 109 | 102 of 720 | 40 |
| The hall | 3,840 | 1 | 1 of 480 | 1 |

- **What was wanted** was a page of a mesh in 115 of the 124, by itself in 109. The rest were a mesh's level, 7, a texture, 1, and a file still loading, 1. Most were whole when drawn twice more; none was kept without what it wanted.
- **When:** 70 of the 124 were a picture's first sample, after the half of the picture's time the shutter is shut. Of the ground's 14, four were the first sample after a cut.
- **Why so late:** a page is asked for by the frame that lacks it (`MeshletWants` in `meshlet.task`, at the threshold it is drawn by), never before.

## The writing on a thread of its own

A picture is written while the next is drawn, from two buffers that change places, so the run waits for the reader only when it is a whole picture behind, and memory does not grow. The wait at the pipe went from 4.3 ms a frame to none
in `moves` 3 to 6 s, on the RTX 5060 Ti with builds beside it. An error of the writer is thrown by the next picture, or by the end.

## Pages asked for ahead

A recording's frames ask for the pages of meshes a tenth of their distance nearer, and as much further into the view ([streaming meshlets](../../../rendering.md#streaming-meshlets)). The same runs, the same waits:

| | Samples after the lead | Found wanting | Pictures touched | Wanting a page alone |
| --- | --- | --- | --- | --- |
| `moves`, 5 to 30 s, in two runs | 12,000 | 3 | 3 of 1,500 | 2, each the first sample after a cut |
| `along`, 60 to 72 s | 5,760 | 14 | 14 of 720 | 0 |
| `along`, 100 to 112 s | 5,760 | 28 | 27 of 720 | 0 |
| `cross`, 40 to 52 s | 5,760 | 15 | 14 of 720 | 0 |
| The hall | 3,840 | 0 | 0 of 480 | 0 |

- **What is left is known without waiting for the card:** a mesh's level, a texture or a file still loading, nearly all as a new piece of ground comes in. The run knows of each as soon as it has recorded the frame, before the sample is
  taken into the mean, so it is drawn again as now and undoes nothing. Only a page is learnt of from the card.
- **The same to the byte:** `moves`, `along` 60 to 72 s and the hall, as encoded, are what the program before drew at eight samples. So the cut drawn does not depend on what else is in.
- **With one sample a picture they differ** where one was found wanting: a frame drawn again goes into the temporal history again, so fewer drawn again leaves another history. Each program gives the same bytes twice. In `along`
  60 to 72 s, where 114 pictures were touched before and 25 are now, the least alike picture is 42.9 dB from what it was. With none found wanting after the lead nothing should differ, which was not tried.
- **The pool:** 491 pages were read over `along` 60 to 72 s where 433 were, and at most 816 of its 4,076 slots used where 758 were. A page asked for ahead takes only slots nothing else uses, and gives way to the view's (`MeshletCullTests.cpp`).
- **Two ways were counted** over `along` 60 to 72 s. A tenth of the distance left 14 samples, none for a page alone; how far the camera would be in a picture's time by its speed and its turning left 16, two for a page alone. So the first, which is the
  simpler, stayed. One page alone was still late in `moves`, of a mesh that came into the view whole: draws just outside it are now asked for too.

## No wait for each sample

The run waits only in the lead, for the first sample recorded and the first after a cut, and for one drawn again. The next frame is begun while the card draws the last, and what the card finds missing is learnt two frames later, before the
picture is written. A sample found wanting then ends the run, and `record-video.py` makes the stretch again with `--record-careful`, says so, and says how many there were.

- **Counted again with no waits, none was found late:** 0 of 33,120 samples, in 0 of 4,140 pictures: `moves` 5 to 30 s, `along` 60 to 72 and 100 to 112 s, `cross` 40 to 52 s, the hall 2 to 10 s. What was known at once was as in the table above.
- **The same to the byte at eight samples** as the program before: `moves` 0 to 12 and 5 to 30 s, `along` 60 to 72 s, the hall, and `along` from 60 s with no lead, whose first picture is drawn while its files load.
- **With one sample** the video is the one the pages asked for ahead gave, and the same twice.
- **The way back tried:** a program that asks for nothing ahead found one late in each of two stretches of `along`. Both were made again, and the video was the same to the byte as the right one's.

### With the still things the GPU chooses

The pass that chooses the wood's trees for the view ([J192](../../02-in-progress/rendering/p2-ft-j192-placed-objects-that-cost-nothing-at-rest.md)) keeps those just out of it by the same margin. The textures its things want are the CPU's own answer, no thing of it has indexed levels,
and how many it chose is not read back but for the stats, so all but the pages is known as the sample is recorded, as before.

- **One was found late at first,** in a camera that turned among the trees, 1 in 780 pictures, with the pass or without. A tile of terrain 25 m out of the view was asked for ahead, and a coarse meshlet of it, whose sphere is larger than the tile's, reached into the
  view and wanted its page at once. What is out of the view now only asks ahead, and draws nothing (`kMeshletsAhead`).
- **Counted again, none was found late:** 0 of 31,200 samples, in 0 of 3,900 pictures. The wood at 10 m/s, turning at 50 degrees a second, and from above, with a cut between each, with `gpu_stills` on and off, 1 to 14 s; `wood-edge`; `moves` 5 to 30 s;
  `along` 60 to 72 s. The first sample after a cut was still waited for, and drawn again where it lacked something. `moves` and `along` are the bytes they were.
- **The margin changes no picture:** 30 raw pictures of the wood at 3840 x 2160 are the same to the byte with it and with none, each sample then waited for.
- **`gpu_stills` on and off are alike and not the same,** as [it says](../../../rendering.md#still-things-chosen-by-the-gpu), with the margin or without: over 51 pictures of the wood at eight samples 71 to 96 dB, 0.03 % of the pixels or fewer
  differing, and 8 in a million or fewer by more than 8 levels of 255.

## Going back one picture

What a frame moves on, and whether it can be put back. From reading the code, not tried:

| What | Back? |
| --- | --- |
| The simulation, physics with it | Yes: `SimWorld::Save` and a load, as `Sim::Predictor` does, with the stepper's two snapshots and what it has accumulated |
| The recorder's and the shell's clocks, the sequences, clips, blends, control rigs, camera rigs, light levels | Yes: values in components and members, to be copied before each picture |
| The exposure and its metering | Yes: one small buffer on the card, copied |
| The mean, and the histories | The mean starts again with the picture. From eight samples no history is used; below that they are images to be copied, or the picture before drawn again |
| Films on screens | Likely: `Film::Seek`, at the cost of decoding again |
| Particles | No, and need not (the user's, 2026-12-28) |
| Cues already sent, the UI's documents and their transitions, subtitles | Not without work in each |
| What a game holds in `Game` and its frame systems, and scripts' own state | Not by the engine: each game would have to give and take it |

A general "go back one picture" is therefore a copy of the presentation registry, a save of the world, a copy of the exposure, and a pair of calls every game answers. **Not recommended for this card:** the last row makes it a contract on
every game, and asking for pages ahead takes away most of the need.

**Done when** the RTX 5070 Ti is at work nine tenths of the time of such a recording, or what stops it is written here, and the video is the same to the byte. Met: 97.8 and 99.3 % between the first frame drawn and the last, and the same bytes from eight samples.
