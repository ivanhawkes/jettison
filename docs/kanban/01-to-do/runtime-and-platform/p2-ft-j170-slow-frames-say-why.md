---
title: 'Slow frames say why'
description: 'What a frame waited for, named in the log'
date: '2026-12-28'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies: []
    references:
        - p1-ft-j171-pipelines-made-off-the-frame
        - p6-ft-j136g-ground-in-many-tiles
---

A frame that took too long says what it waited for, so that a freeze need not be hunted with a trace made for the day. Asked for by the user on 2026-12-28.

<!--more-->

## What remains

- **A scoped event** in `profile`, always compiled and cheap: a kind, a name and how long, kept for the frame it ends in. It opens the
  [Tracy](../../../runtime.md#profiling) zone too, so a place is instrumented once. A worker's is told apart, since it does not hold the frame up.
- **Events where a frame can stall:** a pipeline made, a resource finished, a texture's levels or a model placed, ray structures built, a wait for the
  device, a scene, group or document loaded.
- **One line at debug** in a category of its own, `frames`, for a frame over a limit the console sets: how long, when, and what took it, longest first. What no
  event covers is said as other.
- **The benchmark** names its slowest frames by the same text.

**Done when** a run with a pipeline first made after its scene is shown names that pipeline in the line, a frame under the limit says nothing, and the frame's mean
time is what it was.
