---
title: 'Levels of detail ignore normals'
description: 'Light smeared over flat faces from afar'
date: '2026-12-27'
author: Ivan Hawkes
params:
    completionDate: '2026-12-29'
    due: null
    dependencies: null
    references:
        - p0-ft-j136a-terrain
---

A model's levels of detail are simplified by its shape alone, so a level can be right in shape and wrong in its light.

<!--more-->

## What is known

- Seen on 2026-12-27 on the ground sample's hills: a fold's normal was drawn out down a flat slope in fingers of light metres
  long, at a distance whose error in height was nothing. [Terrain](../../../terrain.md#measured) weighed normals
  from then.
- Other models did not: `CookMeshlets` passed clusterlod no attributes but for a terrain's tile, and fell back on its
  sloppy simplifier, which never reads them; `BuildLevels` (`Cook.cpp`), for devices without mesh shaders, called
  `meshopt_simplify`, which takes none.
- No other model had been seen to show it. Compared with their finest triangles, the station kit's plates and the polished plates did, from close by.

## As built

What it does, the weights compared and what each costs are in [rendering](../../../rendering.md#light-on-the-levels).

- **One weight, a tenth, for every model,** in `CookMeshlets` and `BuildLevels` ([`LevelError.h`](../../../../source/engine/geometry/src/LevelError.h)). Terrain had a half of its own; by a tenth its tiles have a third fewer triangles at
  the same error, their normals 0.6 degrees off in the mean for 0.2.
- **No sloppy fallback.** The crate, the hab and the truss of the test content and the ground sample's lander needed one. It gave the hab shards and black plates from 150 m, and it alone was why a tenth looked too little for terrain. The
  permissive one takes its place, with the textures' seams kept.
- **Texture coordinates are not weighed:** they slip no further than the shape strays.
- **The cook** takes the same time to within the noise, and gives the same bytes on one core and on many, in debug and in release. Its build ID is in the record, so an old build folder cooks its models again by itself.
- **The world is where it was:** of the cooked files, models and meshlet pages alone differ. Collision and navigation are the same to the byte.
- Two tests: a fold's light stays beside it at every level and cut, which failed before; and a crate, all hard edges, still has a coarser cut.

**Two reference views show their subject by a count** that moves with the pages a scene reads, and were set again: `interior-opened` loses its bulkhead at frame 50, not 53, and `ground-course` waits for 120 quiet frames, not 150, since a page now
comes later in the drive.

**The references that moved,** 82 of 133, each looked at, with the largest difference of 255 in any pixel. The old content drawn by the same program is within 7 of every one of them, and `ground-hill` within 11 at two pixels, no nearer than the new, so the levels alone moved the rest.

- **Plates and ribs no longer shaded like pillows:** `trim` 57, `interior` 76, `interior-opened` 145, `interior-polished-rays` 138, `interior-polished-ball-rays` 73, `hall` 84, `relief` 129, `relief-indexed` 126, `relief-normals` 58, `polished-hull` 210, `polished-hull-rays` 210, `kit` 178, `kit-indexed` 175, `kit-sun-rays` 178, `kit-close-sun-rays` 248, `kit-occlusion` 239, `kit-occlusion-rays` 144, `rays-kit` 130.
- **Rocks' hollows a little crisper, or a facet's edge moved:** `asteroid-near` 74, `asteroid-mid` 66, `asteroid-far` 82, `fade-in` 70, `fade-in-indexed` 48, `level-fade` 81, `mirror` 69, `field` 101, `field-indexed` 71, `field-flight` 107, `field-flight-pool` 107, `field-budget` 111.
- **Figures' and heads' outlines a pixel or two over, or their shading by a few steps:** `figures` 86, `figures-budget` 135, `figures-sun-rays` 86, `faces` 124, `tags` 86, `lines` 45, `skin` 47, `skin-backlight` 38, `skin-backlight-sun-rays` 38, `rays` 120, `rays-budget` 102, `traced-occlusion` 232, `traced-occlusion-rays` 233, `lamps` 42, `lamps-rays` 72, `lamps-soft` 41, `lamps-all-rays` 49, `lamps-all-count` 60, `reflections` 83, `reflections-glossy` 54, `reflections-high` 54, `reflections-none` 85.
- **Balls, the eye, the wok and the pipe: a thin line at the rim or in a highlight:** `models` 18, `lobes` 133, `lobes-indexed` 81, `transmission` 97, `principled` 105, `blend` 46, `blend-wrinkles` 46, `fires` 63, `eye` 48, `eye-angle` 30, `eye-sun-rays` 56, `eye-window` 55, `eye-window-rays` 47, `eye-occlusion` 101, `eye-occlusion-rays` 98.
- **Hills and the road's edge, far off, by specks nobody would see:** `ground` 71, `ground-hill` 9, `ground-truck` 24, `ground-track` 22, `ground-road` 18, `ground-bridge` 76, `ground-cover` 16, `ground-grass` 26, `ground-cave` 36, `ground-cliff` 59, `ground-tunnel` 8, `ground-steps` 31, `ground-ramp` 21.
- **The beech overhead: twigs and leaves at other levels:** `ground-wood` 247.
- **The rover's drive, half a second sooner; at one moment, old and new stand alike:** `ground-course` 216.

**Met:** a terrain tile's normals are weighed as every model's are, and its own simplifier settings are gone. Only its edges are still its own, locked so that it meets the tiles beside it.
