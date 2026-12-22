---
title: 'Flown in under a low cover'
description: 'Landing from any side touching nothing'
date: '2026-11-27'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies: null
    references: null
---

A vehicle flown in under a low cover lands from any start touching nothing but its berth.

<!--more-->

## What remains

The user flies the approaches in the GUI; it is done when they have. The causes were found and fixed
headless (below).

No shipped berth is covered: Highport's and the dry dock's lie on top of their piers with nothing over
them. Manifest's client flies one with a mod that puts a roof over Highport's first skiff pad, 7.6 m up,
the least its class allows, its neighbours moved off to leave a way in (Manifest's lane C,
`build/low-cover`, not in the repository):

```bash
build/clang-release/source/apps/client/manifest_client --scenario trading --user-dir build/low-cover
```

A roof over a skiff pad where Highport has them would leave no way in: the light poles of the destroyer
pads beside it, which Manifest gives the docks as structure, stand 12 m from the way out, and the
course needs 26 m. A shipped covered berth needs that room.

Headless, each start a subcase:

```bash
build/clang-debug/source/engine/dock/jettison_dock_tests -tc='*low roof*' -s
```

Moving Manifest's pin past this work re-pins five of its fixture hashes (`source/test/FixtureTests.cpp`:
the trading loop's two, the NPC alone's, governance's and development's), since its ships turn to their
berths level now.

## Why

The J02 to J09 cross-review (2026-11-27) flew the `dock` suite's long, low vehicle under a low roof
(`source/engine/dock/tests/ApproachTests.cpp`) from other starts, in the platform's axes. From 400 m
up over the +X, +Z corner, the test's start, it lands touching nothing. From 400 m up over the two
−Z corners, and 150 m out along +X, it touches the deck beside its berth. From over the middle it
meets the cover's underside, and from 20 m up 300 m out along −Z it holds until its reservation
lapses. Highport's 48 landings touch nothing, so no Manifest task meets it yet.

## What exists

The course among the decks and piers, and the shape sweep that slows a vehicle short of what it
meets and holds it between a deck and a roof (`source/engine/ai/src/Steering.cpp`,
[steering](../../../ai.md#steering)).

**Feature doc:** [docks](../../../docks.md#a-covered-berth).

## Found and fixed headless (2026-12-22)

The `dock` suite's low roof test now flies the long, low vehicle (20 m long, 2 m high, a berth 8 m
under the pier) in from eight starts, in the platform's axes. Before the fix, from 400 m over the
+X, +Z and −X, +Z corners it landed touching nothing; from 400 m over the two −Z corners and 150 m
out along +X it touched the deck beside its berth; from over the middle it met the roof's underside;
from 20 m up 300 m out along −Z it held until its reservation lapsed; and from beside the cover,
150 m out along +X 10 m over the deck, it held against the deck's side face until its reservation
lapsed. Three causes, all in steering (`source/engine/ai/src/Steering.cpp`):

- **The turn to the berth's heading went the short way round.** Every start but the held one came to
  the point over the berth level, its nose along the last leg, but rolled by the way in (pitch and
  yaw in the vehicle's own axes roll it). The short way round from there to the berth's heading, a
  quarter turn off, tilted its nose 12° and swung its ends into the deck or the roof, 4 m off each.
  From −Z, flown in along +Z after it pitched over at the first waypoint, it arrived upside down: the
  short way round was a half turn in pitch, which a vehicle 20 m long cannot make under 8 m, so it
  wedged nose up between the deck and the roof. **Fix:** a facing is turned to level: about the
  facing's up to its heading, about the nose to its up, and the nose's pitch only brought back to
  level, all at once, so its ends never swing further than they began.
- **The shape sweep stopped the whole velocity at a face met aslant.** Beside the cover the vehicle
  overshot the corner where the course turns from straight down to in along the deck, 6 m below
  the deck's top, outside its side face. Flown straight at the point over the berth from there, its
  way ran into the deck's side; the sweep slowed the whole velocity to nothing short of it, the part
  that would have lifted it clear too. **Fix:** only the speed towards the face met is slowed, as
  much as the whole would be (head on, the same as before), and along the face it goes on; within
  the clearance it backs away from the face, not straight back along its way.
- **Past its waypoints a course among the decks flew straight at its target**, across a deck's edge
  from below the last leg. **Fix:** past its waypoints, a destination kept clear by its shape is
  flown down the line from the last waypoint (`ArriveAlong`), as a corridor is, so it goes back
  onto the last leg first.

The turn and the sweep are steering's for every flight with a facing or kept clear by shape, so
Highport's way in was checked again: the 48 landings of the `Docks benchmark` (2 and 4 km out, all
round, still or going across at 150 m/s) touch nothing, each within 1.2 s of its time before; the
suite's Highport approach takes 86.7 s to the corridor and 29.9 s down (29.8 before), and its pinned
hash was pinned again. No thrust was softened: the fix is in the course and the turn.

## Found flying Manifest's client (2026-12-23)

Flown headless in Manifest's client under a roof 7.6 m over a skiff pad, the 9.8 x 6.4 x 1.8 m starter
hull docked from ahead, from either side and from below, and from 900 m straight above met the roof's
edge and wedged there, 138,063 credits of repairs. The steering before the fix above landed it. The
`dock` suite flew only the 20 x 4 x 2 m vehicle, and with the starter's hull touched from five starts
of ten: the way in left it on its side or upside down, and it was turned level only once over the
berth. **Fix:** the docks face it to its berth from its last waypoint, outside the cover
(`Docks::FlyInbound`); all ten land touching nothing, four of them the suite's "small, wide ship" test.
