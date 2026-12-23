---
title: 'Lip sync replayed with the voice'
description: 'From Unreal''s audio-driven animation first'
date: '2026-12-01'
author: Ivan Hawkes
params:
    completionDate: '2026-12-24'
    due: null
    dependencies: null
    references:
        - p0-ep-j52-blend-shapes-in-four-steps
---

A line of dialogue's lip sync, made in Unreal first and in Blender second, and replayed in step with
the voice: the last of [J52](../../00-epics/characters/p0-ep-j52-blend-shapes-in-four-steps.md)'s four
steps (J57 folded in).

<!--more-->

**The user's, 2026-12-24:** Unreal first, where MetaHuman Animator turns a line's audio into a MetaHuman's face
controls and an animator corrects them; Blender second ([decided](../../../decisions.md#animation-and-cinematics)).

## What was built

- **The export**, `source/tools/unreal/export-face-clip.py`: a baked Animation Sequence's `CTRL_expressions_*` curves
  written as a clip of the DNA's controls, without those that stay at rest or the keys a straight line gives to within a
  thousandth of a control's range. It shares `find_sequence` and `float_curves` with `dump-rig-evaluation.py` through
  `jettison_unreal.py`.
- **The cook** adds every `<name>.clips/<clip>.yaml` beside a MetaHuman's source to her clips.
- **The replay:** a sound component that does not loop is played once; on the voice bus it is a line, whose entity has a
  `SpeechComponent` (its name, and `AudioSystem::PlayPosition`) while it plays; a control file's `voice` rule shows the
  model's clip of that name at that time. The console's `say` says one.

The design, the artist's steps and the costs are in [lip sync](../../../characters.md#lip-sync).

## Decided

- **A clip is found by its audio's name among the model's clips**, not as a file beside the audio: a control moves only
  through a `ctrl.` channel, which exists only in the model's own clips, and the cook already took them there. So no
  line names a clip, and none can name one that is missing.
- **A folder of clip files**, not the `clips` of her source: an import writes that source again.
- **The clip is held at the voice's time**, not advanced and corrected, so nothing drifts and its events do not fire.
- **A layer's shape may end in `*`**: a MetaHuman's mouth is some 170 controls.
- **An unheard `--frame-step` run mixes its own frames' time**, so a view mid-line is the same every run.
- **[J81f's lip sync](p6-ft-j81f-riglogics-lip-sync.md) needed no code of its own.**

## The exit criterion, as met

- **Within a frame through a late start and a stall:** the audio suite says a line on a face with a generated control
  rig, the mixer silent for ten frames, playing for twenty, stalled for fifteen, then playing on; each frame the
  clip's time is within a frame of the seconds mixed, and the rig's jaw is where the control puts it.
- **A reference view mid-line:** `lines` (`source/test/frames/lines.png`), the generated face 0.6 s into `hail`, with
  the brow and blink the clip keys left out by the mask, beside a face whose line has no clip.
- **A line with no clip:** the audio suite plays it with the face at rest and nothing logged.

## Not checked

The script has run only against a stand-in for Unreal's module:
[J125](../../01-to-do/characters/p4-ft-j125-lip-sync-checked-on-a-line-from-unreal.md) checks it on a real line. The
second route, a MetaHuman's controls keyed in Blender, uses the same clips and was not tried. Voices do not set tags
yet ([J52d](../../01-to-do/characters/p6-ft-j52d-tags-set-by-scripts-and-by-a-voice.md)).
