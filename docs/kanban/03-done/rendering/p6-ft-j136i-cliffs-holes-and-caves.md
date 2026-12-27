---
title: 'Cliffs, holes and caves'
description: 'What a height field cannot hold'
date: '2026-12-27'
author: Ivan Hawkes
params:
    completionDate: '2026-12-28'
    due: null
    dependencies:
        - p6-ft-j136f-ground-painted-and-blended
    references:
        - p6-ep-j136-ground-plants-and-water
---

Rock that overhangs and ground that opens, as models set into the field.

<!--more-->

[As built](../../../terrain.md#holes-and-what-is-set-into-the-ground), [tunnels](../../../terrain.md#bridges-tunnels-and-what-stands-beside-a-road), and
[how an artist does each](../../../painting-ground.md#holes-caves-and-cliffs).

- **A hole** is a mask a cluster, a texel a square, painted in Blender. One rule, Jolt's own, cuts the same squares from the tiles at every level, the far model, the collision, and what rays and pickers hit.
- **A landform** is a model set into the ground by a file: a cave, a cliff, a boulder. It comes and goes with its cluster, and what is solid of it is in the cluster's collision file.
- **The ground's materials on a model,** by its materials' names. The cook makes it again in its tile's axes, and the ground's own program draws it.
- **A tunnel** is a stretch of a road marked with a kind in `defs/tunnels`. The cook sweeps its lining along the road, builds the walls at its mouths and cuts the ground there. The hill over it is as it was.
- **Dark inside, light at the mouth:** the cook works out the share of the sky that each corner of a landform or a lining sees.
- **In Blender:** a brush for holes, seen through at once; a tunnel ticked between two nodes as a bridge is, and drawn; landforms shown where they stand.
- **The sample** has a cave with a bend in it, two boulders, a cliff that overhangs and a tunnel ([the hills](../../../sample-game.md#the-hills)). `scripts/make-landforms.py` makes the models.

**Decided** ([rendering](../../../decisions.md#rendering)): the rule of what is cut; a landform a file, and not an entity of the scene; its shape a part of its cluster's compound, since a game makes one body a
cluster from the one file the index names, and a second would be work for every game and in every save; the ground's materials by name; a tunnel's mouths made by the cook; light sent on four times at 0.4.

**Met:**

- The rover drives into the cave through its hole, round the bend and out again; under the cliff; and through the tunnel, on tarmac all the way (`sample-ground`, each to a pinned hash).
- The cliff shows no line at its foot, by eye in `sequence cliff-foot`. Its materials are the tile's own, and its rules by slope are the ground's (`cook`).
- The cook and the add-on make the same of 429 places on and round a road with a tunnel, to a millimetre, and cut the same of them (`cook`, `blender_ground`).
- In Blender a picture straight down shows the ground gone from the very squares the rule cuts (`blender_ground`).
- A terrain with no marks is cooked to the bytes it was.

**Pinned hashes that moved,** all of the sample's own ground: the saved world's, and in the vehicle's suite the towing and the drive up the hill. The clusters' collision has more parts, so their centres, from which
Jolt reckons, are elsewhere, and the tunnel's road cuts the heights of two clusters. With the hole, the landforms and that road left out, the same build gives the three old hashes.

**Seven reference views change:** `ground`, `-course`, `-hill`, `-track`, `-bridge`, `-cover` and `-grass`. The cliff or a mouth of the tunnel is in some, and the tiles that were cut are simplified afresh.

**Left out:**

- **Light by place,** for a rover in a cave: [J135a](../../01-to-do/rendering/p4-ft-j135a-rooms-lit-by-probes.md).
- **A lamp's fitting in a tunnel:** a kind of tunnel names no model, and rows beside a road stop at one, so the sample's lamps are lights alone.
- **A portal that follows a slope:** the wall at a mouth is level, as high as the highest ground over it, so on a hill that leans across the road it stands out of the lower side.
- **Moving a landform in Blender:** its place is in its file.

**Not seen:** the brush, the panel and the previews in Blender's window, by hand. Blender without one ran the same operators. What a cave or a tunnel costs a frame is not measured.
