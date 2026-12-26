---
title: 'Music lowered under speech'
description: 'One bus gives way while another is heard'
date: '2026-12-27'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies: null
    references: null
---

While someone speaks, the music and the effects step back, and come up again after.

<!--more-->

## What exists

Five [buses](../../../audio.md#buses), voice among them, each with a volume that eases over 50 ms, and a filter node
of the engine's own between each and master.

## What remains

- **A rule, as data:** which bus is listened to, which give way, by how much, how fast they go down, how long they
  wait and how slowly they come back.
- **By what is heard**, the level on the bus and not whether a sound is on it: a film's stream is silent for long
  stretches and never ends.
- **Over the player's volumes** and never into them, so a setting shows what the player chose.
- **More than one rule** at once: the deepest wins, they do not add.

**Done when** a voice lowers the music by what the rule says within its time, with no click and no pumping between
words, the render of it in the audio suite the same every run; and with no rule the mix is the same to the bit.
