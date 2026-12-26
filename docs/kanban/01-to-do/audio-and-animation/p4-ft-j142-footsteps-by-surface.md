---
title: 'Footsteps by surface'
description: 'A step sounds of what the foot lands on'
date: '2026-12-27'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies:
        - p2-ft-j157-tags-and-cues-anything-answers
    references:
        - p2-ft-j54-clip-events-sync-markers-and-speed
        - p3-dl-j141-what-scope-leaves-out-revisited
---

A foot on a deck plate, a carpet or gravel sounds of what it lands on.

<!--more-->

The user's (2026-12-27), the first taken of the rows [J141](../process/p3-dl-j141-what-scope-leaves-out-revisited.md)
judges again.

## What exists

- **When a foot lands:** the cook marks each clip's foot contacts, `foot.left` and `foot.right`, and a blend gives one
  a step, not one a clip ([J54](../../03-done/characters/p2-ft-j54-clip-events-sync-markers-and-speed.md)).
- **A sound for it:** an [event sound](../../../audio.md#event-sounds) may name a clip's event, and is placed at the
  entity whose clip it is.
- **What is stood on:** `Physics::CharacterState` holds the entity ([characters](../../../physics.md)).

What is missing is the surface: the same event always plays the same files.

## What remains

- **A surface's name**, the game's own word, on a body. A floor of one body and several surfaces needs it by part of
  the shape, and terrain by its masks; the first is to be judged when this is built, the second is
  [J136a](../rendering/p6-ft-j136a-terrain.md)'s.
- **The surface goes with the step's [cue](p2-ft-j157-tags-and-cues-anything-answers.md)**, and a sound may ask for one; a sound that asks for none is for all the
  rest, so a surface nobody recorded is still heard.
- **A few files to a sound**, one taken each time and never the last again, or a walk sounds like a machine.
- **Softer or louder** by how fast the walker goes.
- **For more than feet:** a dropped crate or a wheel may ask by the same name. Built for feet; the name is the shared
  part.

Which surfaces there are, and their recordings, are a game's.

**Done when** the ground sample's walker sounds different on two surfaces and on its steps, a surface with no sound of
its own plays the common one, and a walk of a minute never plays one file twice running.
