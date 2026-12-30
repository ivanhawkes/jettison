---
title: 'Cloth: layers, wind and two levels'
description: 'An outfit, the wind, and what breaks cloth'
date: '2026-12-30'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies:
        - p0-ft-j204b-garments-brought-in-by-blender
    references:
        - p0-ep-j204-cloth-on-characters
---

The rest of cloth on characters: two layers of an outfit, the wind, a level for those far off, and what breaks cloth.

<!--more-->

## What remains

- **Two layers of one outfit** do not pass through one another where it shows.
- **Wind** from the scene's [fields](../../../rendering-effects.md#fields), as plants and particles have it. With it, the air's hold on a light cloth: on a run ours of silk trails 27 cm
  from the skin's place, where Blender's own silk, on the same coat and motion, does 9.
- **Two levels:** full for whoever is close, and skinned as before for the rest, with no step on going from one to the other. Off by a setting.
- **What breaks cloth:** a teleport, a camera's cut, a long frame, a pause and a clip that starts elsewhere each leave it hanging right, and none makes it burst. A cut to someone sitting settles for less than 8 ms.

**Done when** each of those is seen and tested, a teleport leaves the coat still, and a run with no garment is the same to the byte.
