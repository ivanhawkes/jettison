---
title: 'Subtitles'
description: 'What is said and heard, shown in words'
date: '2026-12-27'
author: Ivan Hawkes
params:
    completionDate: '2026-12-27'
    due: null
    dependencies:
        - p2-ft-j157-tags-and-cues-anything-answers
    references:
        - p3-ft-j147-music-lowered-under-speech
---

Speech in words on the screen, and sounds that matter named, for whoever cannot hear them or plays without sound.

<!--more-->

Built on 2026-12-27 on [cues](../audio-and-animation/p2-ft-j157-tags-and-cues-anything-answers.md).

## What was built

- **`Ui::Subtitles`**: which lines are up this frame, each with who speaks, one or two rows, whether it is a sound's caption, and
  the direction it is said from while that is off the screen. It fixes no look. `Shell::Subtitles` gives it to a
  game, and the shell's data model `subtitles` to a document, `ui/subtitles.rml`, which the test content ships and the engine
  does not.
- **A line's text by its voice**: `audio/voice/hail.wav` says `voice.hail`, whoever plays it, since the mixer lists what plays
  once on the voice bus (`AudioSystem::Worded`). A missing one is logged once and listed in the dev tools' Cues panel.
- **Cutting** (`Ui::CutSubtitle`): parts of two rows of 42 columns, at sentences, clauses and words, and in Japanese between
  letters by its rules for what may begin and end a row. RmlUi has no such rules, and no dependency was added.
- **Timing** by the voice: by the cue points of a WAV, which the engine now reads, else by the share of the text, and never
  quicker than it can be read.
- **Captions**: `caption` and `speaker` on an event sound, a sequence's line among them.
- **Films**: a SubRip file beside the film for each language, by the film's own time.
- **Settings**: subtitles, captions, size and backing, in the list a game's settings screen already draws, in four languages.

How it works is in [subtitles](../../../ui.md#subtitles).

## What was decided

That the engine cuts the rows and does it by columns, the text's key, the defaults and SubRip:
[decisions](../../../decisions.md#ui-input-and-localisation). The reading speeds, the row and the defaults are best guesses.

- **What is too far off to be heard is not shown**, 40 dB under itself, so a station's crowd does not fill the screen. What the
  player has muted is shown.
- **The settings are listed only where the content has the document**, so a game with none gets no switches that do
  nothing. The ground sample has none.

Nothing in the simulation changed: no component, snapshot, save or hash. No Linux-only code was added.

## Exit criterion, as met

- **Spoken in one language and read in another, in step**: the `app` suite plays the test line and reads its German in the
  test content's document while the voice plays; the `ui` suite holds a long line's parts to the voice's time within a
  quarter of a second, by its share and by its marks. The `lines` reference view shows one.
- **A long one is split where it should be, and Japanese breaks where it may**: the `ui` suite, down to the marks that begin no row.
- **Off changes nothing**: the `lines` view with subtitles off is the reference from before them, to the pixel, and a
  sound with a caption mixes to the same samples as one without.

Not seen: Japanese drawn, since the engine ships no font for it.

**Feature doc:** [UI, input and localisation](../../../ui.md#subtitles).
