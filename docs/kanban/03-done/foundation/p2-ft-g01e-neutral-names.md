---
title: 'Neutral names'
description: 'G01''s fourth sub-phase'
date: '2026-11-18'
author: Ivan Hawkes
params:
    completionDate: '2026-11-18'
    due: null
    dependencies: null
    references:
        - p2-ep-g01-the-generic-shell
---

Neutral names, a sub-phase of Manifest's G01, the generic shell.

<!--more-->

## Work and exit criterion as met

**Done** 2026-11-18. Physics' and the AI's `ship` fields, on flight controls, the helm's and the
destination's commands and events, are `vehicle`, and `Physics::Thrusters` is `Physics::Handling`.
Their saved names are kept (`"ship"`, `Physics.Thrusters`), so a save, a recording, a script and a
sound definition read them as before, with no migration.
