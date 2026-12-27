---
title: 'Bridges, kerbs and rings'
description: 'Roads in rings, over bridges and lined'
date: '2026-12-27'
author: Ivan Hawkes
params:
    completionDate: '2026-12-28'
    due: null
    dependencies:
        - p6-ft-j136m-roads-along-a-curve
    references:
        - p6-ep-j136-ground-plants-and-water
        - p4-ft-j133d-decals
---

Roads that close into a ring, cross a dip on a bridge, and have kerbs, posts and barriers along them, laid in Blender as the road itself is (asked for by the user, 2026-12-28).

<!--more-->

What was left of [roads](p6-ft-j136m-roads-along-a-curve.md) when they were first built: [as built](../../../terrain.md#bridges-tunnels-and-what-stands-beside-a-road), and
[how an artist does each](../../../painting-ground.md#laying-a-road).

- **Rings:** `closed: true` in a road's file, a tick in the panel or Alt C. The strip's repeat is fitted to whole ones round it.
- **Bridges:** a node names one for the stretch after it, a tick between the chosen nodes. The ground there is its own. The cook (`source/tools/cook/Roadside.cpp`) builds the deck and its
  parapets along the curve from an outline in `defs/bridges`, with levels of detail and collision, or places a game's own model.
- **Kerbs, posts and barriers:** models in rows on either side, by `defs/roadside`.
- **Both are in their clusters:** a group the cook makes, so the index now has a list of groups a cluster, and parts in the cluster's collision file. No renderer, game or scene code is new but for that list.
- **The sample's second road** leaves the first over the dip, crosses it on a bridge and has a barrier, a kerb and posts ([the road](../../../sample-game.md#the-road)).
  `scripts/make-road-models.py` makes the three models.

**Decided** ([rendering](../../../decisions.md#rendering)): a road ends for the ground where a bridge begins; a bridge from an outline; all of it in the cluster's group and collision; a node's marks in
the turns of its tilt.

**Met:**

- The rover turns off the first road, goes over the bridge and out to the grid, its wheels down and on tarmac, 7 m over ground that is as it was (`sample-ground`).
- The cook and the add-on make the same of 354 places on and round a ring with a bridge over its first node, to a millimetre (`cook`, `blender_ground`).
- A deck is closed and faces outward whatever its heading and bank. A second cook from nothing has the same bytes. Posts set closer cook their group and collision again, and nothing else.
- The sample's content of before, cooked by this cook, was the same in every file but the index, whose `group` is a list, and the cook's record.
- In Blender a bridge ticked and unticked leaves the file as it was, and a node put in or taken out keeps the marks right.

**What it costs:** the sample's bridge, 52 m, is 0.08 MB of model and 0.12 of meshlets, and it and 25 things beside the road put 0.1 MB on their cluster's collision.

**A pinned hash moved:** the rover's 600 steps over the rolling ground, by 1e-8 m. The cluster's collision has more parts, so its centre, from which Jolt reckons, is elsewhere. With the same road and
nothing built on it the hash is the old one.

**Five reference views are retaken,** `ground-hill`, `-track`, `-road`, `-steps` and `-ramp`, 2 to 7 pixels each past the fuzz: the new road's shoulder reaches 1.5 m over the join of two tiles, so both
are simplified afresh, and the far images know the sky it hides. Without the road they are the old ones. `ground-bridge` is new.

**Left out:**

- **Tunnels** need a hole in the ground: [J136i](../../01-to-do/rendering/p6-ft-j136i-cliffs-holes-and-caves.md).
- **A crossing's own lines** are decals: [J133d](../../01-to-do/rendering/p4-ft-j133d-decals.md).
- **Piers** under a long bridge: a game's own model may have them.
- **From beyond a kilometre** a bridge is not seen, for a cluster's far model is of the ground alone.

**Not seen:** the panel and the bridge's preview in Blender's window, by hand. Blender without one ran the same operators. What a bridge costs a frame is [measured](../../../terrain.md#measured) since.
