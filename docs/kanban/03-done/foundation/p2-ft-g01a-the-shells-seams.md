---
title: 'The shell''s seams'
description: 'G01''s first sub-phase'
date: '2026-11-18'
author: Ivan Hawkes
params:
    completionDate: '2026-11-18'
    due: null
    dependencies: null
    references:
        - p2-ep-g01-the-generic-shell
---

The shell's seams, a sub-phase of Manifest's G01, the generic shell.

<!--more-->

## Work and exit criterion as met

**Done** 2026-11-18. `App::Game` takes what the moving code needs, with the shell's own space code
still where it is: its frame systems in the shell's phases, ordered by the shell's systems' names
(`RegisterFrame`, on the `Ecs::Scheduler` the shell validates); the scene loaded and about to
unload; its own save sections and save details, and a load's refusal of a save not its own; its
dev-tools panels; the render test's stages it drives. `App::Shell` gives the scene, the snapshots
and the time shown between them, the debug lines, the screen's fade, the asset tree and resources,
the console and input, the active camera, and the entity followed in place of the ship.
