---
title: 'Station dressing'
description: 'Phase 9d'
date: '2026-11-12'
author: Ivan Hawkes
params:
    completionDate: '2026-11-12'
    due: null
    dependencies: null
    references:
        - p2-ep-ph09-ai-and-docks
---

Phase 9d, station dressing.

<!--more-->

## Work

Done 2026-11-12. The layout drawn, in the shell (`app/src/Dressing.h`, `DressStation`), under the
station's entity as each system scene is built, and none of it the station's collision mesh, which
stays its layout's decks and piers: a tall block (the hub) in the hull's plating with its windows
and a flat one (a pier, a wing) in deck plating (`materials/deck.material.yaml`); each pad a plate
on the deck painted, in the effects layer, with its outline, a centre line with chevrons to the bow,
the keep-clear box over its class's hatch with its diagonals, and its number in bar segments, read
bow up; floodlight poles along each pad's long sides, at its corners and every 120 m between, each a
spot aimed across the pad at half its class's largest hull's height, at the intensity that puts 1.6
(half the sun's irradiance) there, and a lamp under its head in the effects layer for the pad's
state (green free, amber reserved, red holding, blue on display), turned from the snapshots, which
the docks now show their pads in; each cargo bay's door, a panel up from its sill or a hatch in the
deck, a bay now being the middle of its sill ([decided](../../../decisions.md)). Proxies for each
hull class from procedural shapes fitted to the hull's box (the shuttle, a transport of cargo pods
behind a cab, the largest transport's racked containers under a bridge, a long hull under a
superstructure for XL), and the hull's glTF model in their place where it names one
(`HullDefinition::model`). Highport's display wing, a deck in the quarter between its +X and +Z
piers: XL bays with a liner and a frigate (`defs/hulls/liner`, `frigate`), and four fighters on S
pads beside them, each named by the layout (`PadLayout::ship`, only on a display pad) and drawn, not
a body ([decided](../../../decisions.md)). The hand-built Highport of `orbit.yaml` replaced by the
layout's. The renderer leaves out a draw under a pixel across (`Render::TooSmallToSee`), and a CPU
device's material sampler takes no anisotropy ([decided](../../../decisions.md)).

## Exit criterion

Met: in the app suite, Highport dressed with every deck and pier at its place in its plating, each
pad turned to its heading with a plate of its class's size, 410 strokes of paint and 104 lamps in
the effects layer, and 104 floodlights, six an L pad, eight an XL and four an S, every one reaching
no further than 900 m from the station's centre, so within the 2 km cluster range of a camera
anywhere within 1.1 km of it; the display wing's liner, frigate and four fighters each on its own
pad and none on a pad a ship lands on; a pad's lamps green, red with its parked transport, blue on
display and amber once a snapshot carries it reserved; and every class's proxy inside its hull's box
and filling it. In the dock suite, Highport's eighteen pads and their shown hulls, and a ship shown
on a pad that is not for display refused; the approach is unchanged in its times, 111 s and 23.75 s,
and re-pinned at `0xac920de90ae724ff` for the six pads and the deck more. Measured from the orbit
camera's 1.5 km, where 103 of the 104 are listed and one is past the cluster range: on the RTX 5060
Ti 0.32 ms a frame (0.53 ms from 1.1 km, 0.66 ms from 320 m over the hub), and on lavapipe at 640 ×
480 33 ms, 9c's, after the two renderer changes took it down from 84 ms
([architecture](../../../rendering.md#measuring-the-frame)). The smoke runs' cluster check agrees in
every frame of the orbit scene, its busiest using 80,937 of the index list's 884,736 entries and 28
lights in one cluster.
