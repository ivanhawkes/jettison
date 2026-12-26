---
title: 'Tags and cues that anything answers'
description: 'One way to say what is so and what happens'
date: '2026-12-27'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies: null
    references:
        - p2-ft-j52d-tag-based-control
        - p4-ft-j142-footsteps-by-surface
---

One small way to say what is so and what has just happened, which sounds, rumble, subtitles, particles and a game's
own code all answer.

<!--more-->

## Why

The user's (2026-12-27). CRYENGINE had three editors and ways to trigger a sound, which did not work together and
could not be extended. Ours has the start of that: an [event sound](../../../audio.md#event-sounds) names a
simulation's event, a clip's or a sequence's, each by a field and a function of its own, and nobody can add a fourth.
Rumble, subtitles, footsteps and landing particles would each bring another way to say "when this, do that".

## What exists

[Tag-based control](../../../characters.md#tag-based-control): an entity holds tags, dotted names, counted so that two
holders do not undo each other, and asking for `face.mood` finds every tag under it. Code, the console, sequences and
clip events set them. Animation alone reads them.

## The shape

- **A tag** is what is so, for as long as it is held: `body.seated`, `room.hangar`, `ship.power.low`. On an entity, or
  on the world.
- **A cue** is a moment: `foot.left`, `dock.landed`. It has a name of the same kind, perhaps an entity or a place, and
  a few named values: the surface, how hard. It is not kept.
- **A tag taken or let go is a cue too**, so whoever answers moments can answer "began to" and "stopped".
- **Whoever answers** says what it listens for: a cue by its name or by any name above it, and tags that must or must
  not be held, by the conditions control files have now (`all`, `any`, `none`). So one landing sounds one way with
  `room.hangar` held and another without. While a tag is held, a sound may loop.
- **Anything sends, anything answers.** A game adds senders and answers by the calls the engine's own use. A script
  does by what the game grants it.
- **Only a way in.** A game may leave all of this alone and call the audio, or anything else, itself.

## What remains

- **The tags move** out of `animation` to where any module can read them, animation's control unchanged on top. No
  second system.
- **Event sounds** listen for a cue by one field in place of three, and one function takes the place of three. Both
  repositories' sound files are rewritten in place.
- **The shell** turns the simulation's events, clips' and sequences' into cues, a game still saying which events the
  player hears (`Game::Hears`).
- **Presentation only**, as tags are now: nothing here is saved or changes the simulation, which has events of its
  own.
- **Names are checked** where they can be: a cue sent that nothing answers, or listened for and never sent, is listed
  in the dev tools, or a wrong letter is silence.
- **Built with [footsteps](p4-ft-j142-footsteps-by-surface.md)**, its first new user, and no larger than those two
  need. Rumble, subtitles and particles then add an answer each.

**Done when** the three old ways are gone and the sounds there were play as they did; the walker's steps answer to a
surface; the ground sample adds, in its own code, a sender and an answer the engine has never heard of; and a frame
with no cue costs nothing that can be measured.
