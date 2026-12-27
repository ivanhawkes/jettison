---
title: 'Music lowered under speech'
description: 'One bus gives way while another is heard'
date: '2026-12-27'
author: Ivan Hawkes
params:
    completionDate: '2026-12-27'
    due: null
    dependencies: null
    references: null
---

While someone speaks, the music and the effects step back, and come up again after.

<!--more-->

Built on 2026-12-27.

## What was built

- **A rule, as data.** `Audio::DuckRule`, a definition under `defs/duck-rules`: the bus listened to, the buses that give
  way, by how many decibels, the level that counts as heard, and the attack, hold and release. `Audio::DuckRules` reads
  them and refuses by name one no mix could follow; the shell gives the content's to the audio system as it starts
  (`AudioOptions::duckRules`).
- **The node that follows it.** With any rule, the four buses meet before master in one node of the engine's
  (`DuckNode`), which hears each and lowers each, sample by sample, with no allocation and no lock. How it goes is in
  [audio](../../../audio.md#giving-way).
- **The test content's rule**, `defs/duck-rules/speech.yaml`: 12 dB off the music and the effects under a voice. No game
  was given one.

## What was decided

- **The level is taken after the player's volume for the bus**, and before master's: what is heard is what counts, so a
  voice the player has muted lowers nothing ([decisions](../../../decisions.md#audio)).
- **One node for all the buses**, not one on each: a rule then hears and lowers the same samples, whatever order
  miniaudio reads the buses in, and no rule hears what another has done.
- **The rules are fixed as the system starts**, so the mix thread shares nothing with the main thread.
- **A peak, held 20 ms**, is the level, and the ramps are even in decibels. The numbers are best guesses, open to change.

## Exit criterion, as met

The audio suite plays two words over music with the test content's rule: the music is down by its 12 dB within its attack
of the first word, stays there between the words and through the hold, and is back after the release; over a 50 Hz tone no
step is steeper than the tone's own; `BusVolume` reads what was set throughout; and two renders are the same to the
bit. Of two rules the deeper is what is heard, not their sum. With no rule the mix is the same to the bit: the suite's
6,485 mixes were hashed before the change and after it, and each hash is the same.
