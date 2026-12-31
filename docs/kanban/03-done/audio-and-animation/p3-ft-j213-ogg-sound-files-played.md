---
title: 'Ogg sound files played'
description: 'Vorbis first, then Opus, as players have them'
date: '2026-12-30'
author: Ivan Hawkes
params:
    completionDate: '2026-12-31'
    due: null
    dependencies: null
    references: null
---

Sound files that end in `.ogg` are played as WAV, FLAC and MP3 are.

<!--more-->

For Oddkind, whose players keep their own music in folders (its K34; the user's, 2026-12-30): MP3, FLAC and Ogg files among them. An `.ogg` was refused until this.

**Done when** an Ogg Vorbis file is played as music and as a source, from a loose file and from a pack, goes back to a mark, and ends where it should; its length is known before it has been played; a damaged one and a hostile one are refused by name; and Oddkind plays one slowed.

## What was built

- **The decoder**, by a patch (`source/external/patches/miniaudio-vorbis.patch`): `stb_vorbis` 1.22 as miniaudio carries it, compiled into the engine's miniaudio, so that a game that decodes by it has Vorbis too. No new dependency.
- **Its length and its seeking.** A file is read whole as it opens and decoded from memory, so both are right for a streamed file as for any other ([files and formats](../../../audio.md#files-and-formats)).
- **The check before it**, `OggProblem` beside the other kinds' ([what a loader checks](../../../files-and-mods.md#what-a-loader-checks)). An Ogg of Opus is refused by that name.
- **The fuzz target**, `vorbis` ([fuzzing](../../../build-and-gates.md#fuzzing)), and six files that broke the decoder as it comes, kept for its replay.
- A pack stores an `.ogg` as it is.

## What was found

- **The decoder as it comes is not safe with a hostile file.** Two and a half minutes of fuzzing broke it in seven ways: null lists, a bad free, a header that ran on past ten seconds, two leaks and two assertions as it was sought. All are mended, and so by reading are the sizes that wrap ([the faults of others](../../../faults-of-others.md)). Mended, it was fuzzed for four minutes by the project's target, on six processes, and nothing was found.
- **Its seeking hid behind a checksum.** A changed page never passed it, so the fuzzer reached none of that code until the tree let the checksum pass.
- **miniaudio asked the MP3 decoder first**, which looks through any file for a frame. Vorbis is asked before it now.

## The exit criterion

Met, but for the last part, which is Oddkind's:

- Played as music and as a source, looped and not, from a loose file and from a pack, and as a piece by a clock slowed and quickened: each beside the WAV of the same sound, near it (within 15 % of its loudness, Vorbis being lossy) and, played through, over in the same millisecond.
- Back to a mark: from eight places, forwards and back, the samples are those of the whole decode, to the bit. Tried once by hand too, 3,000 places in each of two files, one of ten minutes: none wrong.
- Its length is known as it opens, to the frame. One cut short has the length of its whole pages.
- Damaged and hostile: ten made files refused by name, and the sound cut at many lengths and changed at many bytes, refused or played.
- **Oddkind has not been tried.** The call it makes, `ma_decode_memory`, gives the whole sound in the engine's suite; that it plays one slowed is to be seen there once it takes this version.

## Not built

- **Opus in Ogg**, and `.opus`, till somebody has such files. libopus is here for films; the Ogg pages would have to be read as well.
- Ogg files of several streams, end to end or beside each other: refused.
