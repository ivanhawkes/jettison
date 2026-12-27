---
title: 'Ground materials'
description: 'Grass, dirt, gravel, rock, concrete and tarmac'
date: '2026-12-27'
author: Ivan Hawkes
params:
    completionDate: '2026-12-27'
    due: null
    dependencies: null
    references:
        - p6-ep-j136-ground-plants-and-water
        - p6-ft-j136f-ground-painted-and-blended
        - p6-ft-j136m-roads-along-a-curve
        - p4-ft-j133d-decals
---

A handful of materials and their textures, shipped with the engine so that its test areas show every part of the
ground (asked for by the user, 2026-12-27).

<!--more-->

`scripts/make-ground-materials.py` makes them in Blender, headless, with nothing from anyone else: the textures,
encoded, and the slabs they are seen on. It takes ten minutes, and wrote the same bytes twice on this machine.

| | A repeat | Depth of its height | Mean albedo |
| --- | --- | --- | --- |
| Grass | 2 m | 6 cm | 0.12 |
| Dirt | 2 m | 3 cm | 0.15 |
| Gravel | 2 m | 5 cm | 0.23 |
| Rock | 4 m | 16 cm | 0.24 |
| Concrete | 4 m | 12 mm | 0.33 |
| Tarmac | 2 m | 8 mm | 0.07 |
| Road strip | 8 m across, 16 m along | 4 cm | 0.08 |

- **Real shapes, seen from above.** The grass is some 140,000 blades that Cycles looks straight down on. The gravel, the
  tarmac's chips and the dirt's clods are stones cut from planes and dropped one by one onto what lies there. Rock and
  concrete are heights. Each wraps, and holds no light or shadow in its colour.
- **The script checks each:** its albedo in the measured range, its heights using theirs, no lean and no seam.
- **One home,** the test content (`materials/ground`, `textures/ground`); the ground sample's build stages them from
  there. Its hills keep their grid.
- **To see them:** `scene/ground-materials.yaml`, slabs 8 m square each side of a road, in the sample's daylight.

**Decided** ([rendering](../../../decisions.md#rendering)):

- The road strip's one image is both its height and where there is road: at its broken edge the height falls to the
  ground the tarmac was laid on, and a cut-out at a quarter takes that away.
- Depths are in the materials' comments, since no program has a parameter for one yet.
- 38.7 MB in all, under the 40 set. The normal maps are 26 of it: Basis Universal's small mode puts them 20 to 28
  degrees out, in squares, so they have the large one. The orm maps, and the strip's normals, are at half the size.
- They draw with `mesh`. `mesh_triplanar` takes their colour and orm maps, and has no normal map; the ground's own
  program ([J136f](../../01-to-do/rendering/p6-ft-j136f-ground-painted-and-blended.md)) reads them all.

**Met:** each was looked at from standing height over 24 m and from 45 cm, on a graphics card, and reads as what it is
with no seam and no repeat that catches the eye. The first grass was one even green and the first dirt showed its repeat; both were made again. The frames
are the references `ground-materials` and `ground-materials-low`.

**Left:** the concrete's joints, 2 m apart, are part of its texture, so they turn with it. The colours' small mode tints
dark greys a little, which shows on the road from under a metre or so.
