---
title: 'Sparks that bounce'
description: 'They skip, scatter and die on what they hit'
date: '2026-12-27'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies: null
    references:
        - p4-ft-j145c-particles-pushed-and-stopped
        - p4-ep-j145-richer-particles
---

Sparks that hit a floor or a wall, skip off it, scatter and go out (asked for by the user, 2026-12-27, for the dying
lamp of J166's dark hall).

<!--more-->

The first part of [particles pushed and stopped](p4-ft-j145c-particles-pushed-and-stopped.md), taken before its winds and
fields. It needs the downward pull and the bursts on a cue that J166 adds.

## What remains

- **Finding the surface** by the frame's own depth and normals: nearly free, and it knows only what is on the screen.
  A spark that leaves the screen, or passes behind something, falls on as if nothing were there. A ray each, for the few that matter,
  is judged against it.
- **No false floors:** one passing behind a pillar must not bounce off the pillar's front. A depth further in front of the spark than
  it moves in a frame is not what it hit.
- **The bounce:** along the surface's normal by a share of the speed, and along the surface by another; some scatter by the
  spark's own seed, so a shower breaks up as it lands.
- **The end:** a spark cools faster once it has landed; slow enough, it lies, glows and goes out. It does not
  jitter where it lies.
- **What a landing does is a setting of the emitter:** pass through, as now and by default, die, or bounce. One
  that passes costs what it did.
- **The same each time:** a recording made twice, or in stretches, has the same sparks. Where a depth from one frame ago would
  make a stretch's first frames differ, the lead before them is to cover it, and a test holds it.
- **For the picture only,** as every particle is: nothing in the simulation reads one, and a landing sends no cue.

**Done when** the hall's sparks skip across its deck, scatter and die there, seen in a recording; none bounces off what it only passes
behind; two recordings are the same to the byte; an emitter that does not bounce costs what it did; and ten
thousand that do are timed.
