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
- **The RTX 5070 Ti is to be measured as the RTX 5060 Ti was,** below.
- **Samples drawn with no wait for each,** as the counts below allow, and the writing on a thread of its own, the pictures in their order.
- **The change of colour** on eight threads takes 35 ms with the encoder and not 45, to the same bytes (`threads=8` in `scale`): worth having once the encoder is what is waited for.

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

**Done when** the RTX 5070 Ti is at work nine tenths of the time of such a recording, or what stops it is written here, and the video is the same to the byte.
