---
title: 'Frames and places added while running'
description: 'For Manifest''s L11 and L12'
date: '2026-12-12'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies: null
    references:
        - p2-ft-j114-links-joined-while-the-world-runs
---

A frame defined while the world runs, and places added to a frame already defined, saved, restored
and published within one step, for Manifest's
[L11](../../../../../manifest/docs/kanban/01-to-do/space/p2-ft-l11-rival-connections.md) and
[L12](../../../../../manifest/docs/kanban/01-to-do/space/p2-ft-l12-a-generated-frontier.md).

<!--more-->

## What remains

- A frame's model made from the world's state while it runs, as well as given at start-up
  (`PhysicsWorld::DefineFrame`, which refuses a frame twice and is not saved), its bodies placed in
  it in the step that publishes it, deterministically.
- A place added to a frame already defined, the start-up's included, saved and restored.
- Publication within one step: a frame and its places appear together or not at all, so recovery
  from a save and the journal's commands finds the world before or after it, never half.
- Recovery: a world with such frames, places and J114's links loads and replays to the same hash.

## Why

L09 authored its new places in data, since `DefineFrame` refuses a frame twice and a definition is
not saved ([L09](../../../../../manifest/docs/kanban/03-done/space/p2-ft-l09-stargate-expedition-rules.md)). L11 adds places to
frames in play, and L12 adds frames, while the world runs. Feature documents:
[physics](../../../physics.md), [transit](../../../transit.md#links).
