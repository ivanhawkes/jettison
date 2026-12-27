---
title: 'Footsteps by surface'
description: 'A step sounds of what the foot lands on'
date: '2026-12-27'
author: Ivan Hawkes
params:
    completionDate: '2026-12-27'
    due: null
    dependencies:
        - p2-ft-j157-tags-and-cues-anything-answers
    references:
        - p2-ft-j54-clip-events-sync-markers-and-speed
        - p3-dl-j141-what-scope-leaves-out-revisited
---

A foot on a deck plate, a carpet or gravel sounds of what it lands on.

<!--more-->

The user's (2026-12-27), the first taken of the rows [J141](../../01-to-do/process/p3-dl-j141-what-scope-leaves-out-revisited.md)
judges again. Built on 2026-12-27 with [tags and cues](p2-ft-j157-tags-and-cues-anything-answers.md).

## What was built

- **A surface's name on a shape**, the game's own word (`Physics::ShapeDefinition::surface`), and on each part of a compound.
- **A step's cue says what it lands on and how fast.** The shell sends a clip's `foot.left` and `foot.right` with
  `surface`, found by a ray down through what the frame draws (`App::Footing`), and `speed`.
- **Sounds by it.** An event sound's `match` asks for a surface, and one that asks for none is for all the rest;
  `sounds` is several files, one taken each time and never the last again; `swell` makes it louder by the speed.
- **The ground sample's walker** sounds on earth, on its metal steps, and on a rubber ramp nobody recorded, by three files in
  `assets/defs/sounds`, their recordings synthesised by `scripts/make-sample-sounds.py`.

## What was decided

The name is on the shape and not on the body, and a sound that asks takes the place of those that do not:
[decisions](../../../decisions.md#audio). By part of a shape was judged worth having, since a pick already says which
part it hit. Terrain's surfaces, by its masks, are [J136a](../../01-to-do/rendering/p0-ft-j136a-terrain.md)'s, and a baked
collision file has none yet.

## Exit criterion, as met

- The `sample-ground` suite walks the stroll over the cooked clips: earth, metal, rubber, earth; earth's and metal's sounds
  differ from each other and from the common one, which the rubber has.
- The `audio` suite walks for a minute and never hears one file twice running, and hears a faster step louder.
- The `app` suite finds the surface of a compound's part, of its whole, and none, past the walker's own body; the
  `physics` suite, that a name is written only where there is one, so files made before are unchanged.

## Left

A step is not heard where the walker's speed dips to its idle as it climbs, once in the sample's stroll: a blend space sounds
the markers of the clip that leads it, and the idle has none.

**Feature doc:** [tags and cues](../../../cues.md), [event sounds](../../../audio.md#event-sounds),
[surfaces](../../../physics.md#surfaces).
