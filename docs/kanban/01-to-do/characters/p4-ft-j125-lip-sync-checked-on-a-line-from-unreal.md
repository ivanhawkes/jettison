---
title: 'Lip sync checked on a line from Unreal'
description: 'A real performance through the export'
date: '2026-12-24'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies: null
    references:
        - p0-ep-j52-blend-shapes-in-four-steps
---

One line of dialogue, made in Unreal 5.8 by MetaHuman Animator, taken through the export and the cook and said by a
MetaHuman in the engine: the check [J52c](../../03-done/characters/p0-ft-j52c-lip-sync-replayed-with-the-voice.md)
could not make, being built on generated clips.

<!--more-->

## What to check

1. `source/tools/unreal/export-face-clip.py` runs in Unreal 5.8.4, and its clip cooks: every control it names is one
   the head's DNA has.
2. The menu names in [a line from Unreal](../../../characters.md#a-line-from-unreal), read from Unreal's source, are what
   its editor shows.
3. The mouth reads as the words, with sound: the mask covers what speech moves (Unreal's own mouth mask also has some
   nose and neck controls), and the voice rule's fade of 0.1 s suits.
4. The clip's keys, size in the GLB and memory, against the estimate in [lip sync](../../../characters.md#lip-sync).

## Waiting on the user

**A test line from Unreal 5.8:** a few seconds of dialogue run through MetaHuman Animator's
[audio-driven animation](https://dev.epicgames.com/documentation/metahuman/audio-driven-animation) on Betty, as an
Animation Sequence, exported by the script, with its audio file. The steps are in [a line from
Unreal](../../../characters.md#a-line-from-unreal).
