---
title: 'Steering among a structure'
description: 'Courses among a platform''s decks and piers'
date: '2026-11-26'
author: Ivan Hawkes
params:
    completionDate: '2026-11-26'
    due: null
    dependencies: null
    references: null
---

Steering among a structure, J08: courses round boxes, a covered berth flown to among a platform's
decks and piers, and steering measured for 256 ships in one lane (neutral SDK)

<!--more-->

## As provisioned for Manifest

Steering among a structure, the roadmap's J08: a course in among a platform's decks, and steering
measured past one platform's traffic. No Manifest task consumes it yet:

**Manifest task (stage):** None yet; Manifest's platforms and NPC traffic are the first

**Exit criterion:** A course went round spheres alone, so a vehicle reached a berth only straight
down from outside the platform's sphere and a layout had to leave that column clear; and steering
had been measured for sixteen vehicles. **Done** 2026-11-26: `Ai::Waypoints` goes round `Ai::Box`es
too, their corners pushed out 1.5 clearances, a leg from an end near one keeping as far as the end
is, and an end near one given a waypoint out from each face; `Ai::Destination::waypointsOnEntity`
keeps a course in the entity's axes, so it turns with a platform; a covered berth (`Dock::Headroom`,
allowed with twice its largest vehicle's height and `kCoverMargin` over it) is flown to midway up
its headroom among the decks and piers at 20 m/s, and out by the shortest of its four ways out from
under the cover, and a lift gives it up at that height; and `Steering benchmark`, skipped in the
gate, measured two streams down a 2 km lane in Release: 0.02 ms of steering a step for 16, 0.23 ms
for 64, 4.1 ms for 256. The saved destination's new field moved the steering suite's pin, bytes
alone: unsaved, it hashes as before ([AI](../../../ai.md#courses),
[docks](../../../docks.md#a-covered-berth)).

**Met:** the `ai` suite goes round a turned box by its corners and keeps a leg 2 m past it, plots
the same course twice, and from 3 m over a deck under a pier comes out no nearer either than it
began; the `dock` suite refuses a covered berth 15 m under a block where a frigate needs 34 m and
takes one 185 m under, and lands a shuttle on a corvette berth under a pier from 500 m off, touching
nothing but its berth, and flies it out from under the pier past the sphere, touching nothing once
let go.
