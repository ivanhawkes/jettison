---
title: 'Lip sync replayed with the voice'
description: 'From Unreal''s audio-driven animation first'
date: '2026-12-01'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies: null
    references:
        - p0-ep-j52-blend-shapes-in-four-steps
---

A line of dialogue's lip sync, made in Unreal first and in Blender second, and replayed in step with
the voice: the last of [J52](../../00-epics/characters/p0-ep-j52-blend-shapes-in-four-steps.md)'s four
steps (J57 folded in).

<!--more-->

Placed by the user. **Unreal first** (the user's, 2026-12-24): MetaHuman Animator turns a line's audio
into a MetaHuman's face controls, and an animator corrects them there; Blender is the second route
([decided](../../../decisions.md#animation-and-cinematics)).

## What exists

- The cook takes a MetaHuman's clips as controls keyed over time (`clips` in its source,
  [a MetaHuman from its DNA](../../../characters.md#a-metahuman-from-its-dna)), and the engine's
  RigLogic poses the face from them.
- `source/tools/unreal/dump-rig-evaluation.py` reads the same controls (`CTRL_expressions_*`) from a baked
  Animation Sequence, for J81d's check.

## What remains

1. **An export from Unreal:** a script that writes a baked sequence's controls as a clip the cook takes,
   each renamed from Unreal's `CTRL_expressions_jawOpen` to the DNA's `CTRL_expressions.jawOpen`.
2. **The replay:** a line's clip found beside its audio and played on the speech layer, its time the
   voice's ([J52c](../../../characters.md#j52c-lip-sync-replayed-with-the-voice), with its exit criterion).
3. **Blender, second:** the same clip from a face keyed there, through the `ctrl.<control>` channels a
   MetaHuman's cooked model already has, or Poly Hammer's Character DNA add-on, whose base edition is free
   since July 2026 and trades face-board animation with Unreal.

## Waiting on the user

**A test line from Unreal 5.8:** a few seconds of dialogue run through MetaHuman Animator's
[audio-driven animation](https://dev.epicgames.com/documentation/metahuman/audio-driven-animation) on Betty,
baked to an Animation Sequence, with its audio file. It checks the export on a real performance; the replay
can be built and tested without it, on generated clips.
