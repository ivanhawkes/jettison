---
title: 'A non-space game'
description: 'G01''s last sub-phase: the ground sample'
date: '2026-11-18'
author: Ivan Hawkes
params:
    completionDate: '2026-11-18'
    due: null
    dependencies: null
    references:
        - p2-ep-g01-the-generic-shell
---

A non-space game, a sub-phase of Manifest's G01, the generic shell.

<!--more-->

## Work and exit criterion as met

**Done** 2026-11-18. The ground sample (`Sample::GroundGame`, `source/samples/ground`, [sample
game](../../../sample-game.md#the-ground-sample)), run by its own `ground` executable: a rover on a
slab under its own frame's gravity (`Physics::FrameModel`), at the player's helm and driven through
the flight model by the game's input context, its proxy the scene's, a chase rig of the game's
behind it, and its content's `scene/main.yaml` loaded as the game's default scene
(`Game::DefaultScene`, which the space sample gives as `scene/orbit.yaml`). The smoke sequence's
jump is a game's to drive, with no jump stage for a game that drives none. `jettison_check_optional`
lost its users: `app` and `dock` are held to no space module.
