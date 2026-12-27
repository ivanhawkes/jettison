---
title: 'The render suite takes twenty minutes'
description: 'Its slowest cases made quick again'
date: '2026-12-27'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies: null
    references: null
---

The render suite was 46 seconds of the gate on 2026-12-23 and is twenty minutes of it now.

<!--more-->

## What is known

- On 2026-12-27, at `20c8a6bb`, it took about 20 minutes and 14 cores of a machine with nothing else to do; beside another
  run of itself, 40.
- It draws on lavapipe, and the cases that came with [soft shadows](../../../rendering.md#soft-shadows), [glossy
  reflections](../../../rendering.md#glossy-reflections) and [temporal
  anti-aliasing](../../../rendering-effects.md#temporal-anti-aliasing) draw many frames for a history to settle. Run by
  name on a busy machine, single cases took 25 to 80 seconds; one of soft shadows is 525 seconds of processor time, before
  J133b as after it.
- No case has been found that hangs, and none that is slower than it was made.

## What remains

- Time every case by itself on a quiet machine (doctest's `-d`), and list the dozen that take the most.
- Make those smaller without testing less: a smaller frame, fewer frames where the history has settled sooner, one renderer
  for the cases that make the same one, rays only where the case is about them.
- Then see whether the suite is better as a few that CTest runs side by side.
- What is still long goes to the weekly run by a label, if it is no more than a finer measure of what a short case holds.

**Done when** the suite takes under two minutes of the gate, each fault its cases were made to catch still fails one, and
the gate says how long it took.
