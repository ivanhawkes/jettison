---
title: 'Tags and cues that anything answers'
description: 'One way to say what is so and what happens'
date: '2026-12-27'
author: Ivan Hawkes
params:
    completionDate: '2026-12-27'
    due: null
    dependencies: null
    references:
        - p2-ft-j52d-tag-based-control
        - p4-ft-j142-footsteps-by-surface
---

One small way to say what is so and what has just happened, which sounds, rumble, subtitles, particles and a game's
own code all answer.

<!--more-->

The user's (2026-12-27). CRYENGINE had three editors and ways to trigger a sound, which did not work together and
could not be extended. Ours had the start of that: an event sound named a simulation's event, a clip's or a sequence's, each
by a field and a function of its own, and nobody could add a fourth. Built on 2026-12-27 with
[footsteps](p4-ft-j142-footsteps-by-surface.md), its first new user.

## What was built

- **The module `cues`**, which depends on `core` alone. Tags moved there out of `animation`, whose control files read them
  as before, and may be held on the world as well as on an entity. A cue has a dotted name, perhaps an entity or a place,
  and up to 12 named values, inline. `CueQueue` sends, listens and delivers; what asks for a name hears all beneath it. A
  tag taken or let go is a cue, `tag.held.<tag>` and `tag.released.<tag>`.
- **Event sounds** answer a cue by one field, `cue`, in place of `event`, `clip` and `sequence`, and one function takes the
  place of three. They ask for tags by `all`, `any` and `none` and for a cue's values by `match`; they have several files,
  a volume by a value, and may loop while a tag is held. Both repositories' files were rewritten in place.
- **The shell** sends the simulation's events a game hears as `event.<type>`, from the reflected type and fields
  (`Scene::SendEvent`), and the clips' and sequences' by their names; it answers them all in one frame system,
  `cues.deliver`. `App::Shell::Cues` gives a game the queue. The dev tools' Cues panel lists what is sent and
  not answered, and listened for and not sent.
- **The ground sample** sends `lander.landed` and lights a lamp for it, both in its own code (`src/PadLamp.cpp`).

## What was decided

When cues are delivered, the names, the bound on answers that send, and why scripts send none:
[decisions](../../../decisions.md#the-app-shell-and-tools). A script needed more than a small addition, a grant of a
presentation's kind, so it was left out; a command it is granted may raise an event, which is a cue.

A clip's sound with `occlusion` now passes through the body of the entity whose clip it is, as an event's did; it was asked
about as if in open air. No sound file in either repository sets it.

Nothing in the simulation changed: no component, snapshot, save or hash. No Linux-only code was added.

## Exit criterion, as met

- **The three old ways are gone, and the sounds there were play as they did.** Five sounds, an event's placed and flat, a clip's
  likewise and a sequence's, mixed for 1.2 s by the old code and the new, were the same samples to the bit. The
  `audio` suite holds an answered cue to the mixer's own `Play` and `PlayFlat`, to the bit.
- **The walker's steps answer to a surface**: [footsteps](p4-ft-j142-footsteps-by-surface.md).
- **A sender and an answer the engine has never heard of**: the `sample-ground` suite flies the lander up and down and
  finds one cue and the lamp, which goes out.
- **A frame with no cue**: the delivery is a look at an empty list. Not timed on a quiet machine; the `cues` suite has
  the bench, skipped unless asked for.

**Feature doc:** [tags and cues](../../../cues.md).
