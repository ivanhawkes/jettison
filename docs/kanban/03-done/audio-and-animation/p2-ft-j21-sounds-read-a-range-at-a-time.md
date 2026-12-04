---
title: 'Sounds read a range at a time'
description: 'miniaudio reads sound files through the VFS'
date: '2026-12-02'
author: Ivan Hawkes
params:
    completionDate: '2026-12-02'
    due: null
    dependencies: null
    references: null
---

A sound file read from its mount a range at a time, J21's row. miniaudio's VFS callbacks no longer
read a sound whole as it opens.

<!--more-->

`OpenFile` (`AudioSystem.cpp`) takes the file's size from `FileSystem::Find` and reads through a 64
KiB read-ahead refilled by `ReadRange`, so streamed music is read as it is decoded, on miniaudio's
job thread, which the file system's const calls allow. The checks (`SoundProblem` and the WAV, FLAC
and MP3 checks) read through it, the same bytes and messages as before, the WAV walk asking for
chunk headers alone; a file changed or gone since it was opened fails to read with a warning, ending
the music, and no exception reaches miniaudio. `PackOptions::storedSuffixes` stores `.wav`, `.flac`
and `.mp3` as they are by default, so a sound's ranges are read in place rather than each
decompressing the whole file. Exit criterion as met: the audio suite decodes the 103 KiB effect and
34 s of the 1.2 MB music, across its loop, to the same bits as when read whole, plays the sounds
from a pack as from a directory, refuses each of fifteen malformed files with its message and a WAV
with a megabyte of samples and no format chunk reading less than the samples, and ends music whose
file is cut short as it streams; the vfs suite packs the sound files stored
([audio](../../../audio.md#files-and-formats)). **Corrected by the J21–J23 cross-review**,
2026-12-03: a pack's file is opened without blocking and refused unless a regular file, so a refresh
that finds a FIFO in its place keeps the old pack rather than waiting on it; every read of a pack
written over in place fails, `Read` and `ReadRange` as well as `ReadRangeOf`, while one renamed over
is still read as it was (`e0e8efda`); a loose file's time past 2262 is found without overflow, and
one past the file clock's range held at its end (`560e0a0e`)
([packs](../../../files-and-mods.md#packs))
