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

## What is built

**The coat no longer goes through its wearer** (2026-12-31, the user's finding). It is kept out by its triangles, by rods of the body's own shape, and hands go over it; its levels of detail are judged
bent. How, and how much of the body was outside it at each step, is in [Clothes](../../../characters.md#clothes). What is left of it:

- In a turn right round within a third of a second a hand is up to 2.6 cm in the skirt for a few frames, 3.7 at 30 a second, and a round thigh 0.6 cm out just after.
- The fine coat went from 0.75 to 1.3 ms a frame of one core, measured beside other work. The clean time of each step is owed.
- A sleeve that is not sewn on, as the test content's are not, gapes at the shoulder of someone seated.

## What remains

- **Two layers of one outfit** do not pass through one another where it shows.
- **Wind** from the scene's [fields](../../../rendering-effects.md#fields), as plants and particles have it. With it, the air's hold on a light cloth: on a run ours of silk trails 27 cm
  from the skin's place, where Blender's own silk, on the same coat and motion, does 9.
- **Two levels:** full for whoever is close, and skinned as before for the rest, with no step on going from one to the other. Off by a setting.
- **What breaks cloth:** a teleport, a camera's cut, a long frame, a pause and a clip that starts elsewhere each leave it hanging right, and none makes it burst. A cut to someone sitting settles for less than 8 ms.
- **Two cloths in one garment,** as a stiff collar on a soft cloak, cannot be said yet: a mesh's mark names one cloth. Two meshes can, the collar held by the bones where it meets the cloak. A cloak
  of that kind, with wide sleeves and a red lining, is to be a test garment later.

**Done when** each of those is seen and tested, a teleport leaves the coat still, and a run with no garment is the same to the byte.
